// UserJoinQueue.cpp

#include "server/UserJoinQueue.h"
#include "server/ServerSession.h"

#include "multiplayer/InventoryManager.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineRepository.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"
#include "lua/LuaGame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <format>
#include <format>
#include <vector>

namespace
{
    // a free place is this far from every other player's truck and every place given lately
    constexpr float MinimumDistance = 8.0f;
    constexpr double RecentPlaceSeconds = 10.0;
    constexpr float PlaceHeightAbove = 1.0f;  // the client puts it on the ground
    // the game's own free place check (EnginePhysicObject::FindFreePlace, as it places a box by a
    // truck): a probe of a truck's size, its centre this high above the place, and how far from
    // the teammate's truck the place it finds may be
    constexpr float TruckPlaceRadius = 3.0f;
    constexpr float MaximumPlaceDistance = 45.0f;
    // That check does not see a standing breakable object (a lamppost, a tree, a fence): one this near
    // a new place, in metres, would stand in the truck (the corners of a long truck, a guess?).
    constexpr float BreakableClearance = 6.0f;
    constexpr float SiteTolerance = 0.5f;  // m: the free place check moved the saved place less: it is free

    // Places around the teammate's truck, the best first: metres behind it (negative: ahead) and
    // to its side. Behind first: the teammate drives on and does not hit the new truck.
    struct PlaceOffset
    {
        float behind;
        float side;
    };
    constexpr std::array<PlaceOffset, 10> PlaceOffsets = {{
        {15.0f, 0.0f}, {15.0f, 8.0f}, {15.0f, -8.0f}, {25.0f, 0.0f}, {0.0f, 12.0f},
        {0.0f, -12.0f}, {25.0f, 10.0f}, {25.0f, -10.0f}, {35.0f, 0.0f}, {-20.0f, 10.0f},
    }};

    // As a level starts: ahead first. The arrivals lie close to their exits, which most of them face
    // away from, so behind is where the zone begins; and nobody has driven on yet.
    constexpr std::array<PlaceOffset, 10> ArrivalPlaceOffsets = {{
        {-20.0f, 0.0f}, {-20.0f, 10.0f}, {-20.0f, -10.0f}, {-30.0f, 0.0f}, {-30.0f, 12.0f},
        {-30.0f, -12.0f}, {0.0f, 12.0f}, {0.0f, -12.0f}, {-40.0f, 0.0f}, {15.0f, 0.0f},
    }};

    const char* DescribeState(UserJoinQueue::State state)
    {
        switch (state)
        {
        case UserJoinQueue::State::Empty: return "nobody waits";
        case UserJoinQueue::State::Cinematic: return "a cinematic plays";
        case UserJoinQueue::State::InTown: return "the story teller passes a town's gate";
        case UserJoinQueue::State::NoLivingTruck: return "the story teller has no living truck";
        case UserJoinQueue::State::NoPlace: return "no free place near the story teller";
        case UserJoinQueue::State::Placing: return "placing";
        }
        return "";
    }
}

void UserJoinQueue::Reset()
{
    recentPlaces.clear();
    lastTrucks.clear();
    ownCopy.reset();
    arriving = true;
    placedSinceReset = false;
    SetState(State::Empty, 0);
}

void UserJoinQueue::Update(ServerSession& session, const CoopSave& coopSave, const VehiclesManager& players,
                           const std::string& levelName, PlayerId tellerId, bool tellerInTown, const std::string& tellerTown, bool cutscenePlaying,
                           bool lobby, double now)
{
    // the players outside load the level at once: in it they watch the story teller until placed
    for (const WaitingPlayer& player : session.GetPlayersWaitingToJoin())
    {
        session.AdmitPlayer(player.playerId);
    }
    const std::vector<WaitingPlayer> waiting = session.GetPlayersWaitingForPlace();
    if (waiting.empty() && placedSinceReset)
    {
        arriving = false;  // who comes from here on comes to a game going on
    }
    if (waiting.empty() || lobby)
    {
        SetState(State::Empty, 0);  // (the lobby's wait: SpawnWait Lobby)
        return;
    }
    if (cutscenePlaying)
    {
        SetState(State::Cinematic, waiting.size());
        return;
    }
    std::erase_if(recentPlaces, [now](const RecentPlace& place) { return now - place.time > RecentPlaceSeconds; });
    // one per tick, in the order they asked; the host-role player (the main player: the level's own
    // truck place) before the others joining
    const auto hostRole = std::ranges::find_if(waiting, [&session](const WaitingPlayer& waitingPlayer)
                                               { return !waitingPlayer.respawn && waitingPlayer.playerId == session.GetHostRolePlayerId(); });
    const WaitingPlayer& player = hostRole != waiting.end() ? *hostRole : waiting.front();
    const SavedPlayer* saved = coopSave.Find(player.name, levelName);
    // the host-role player is the main player: without a record of its own (a save made alone, or
    // its first save) it takes the level's own player truck as the save left it
    std::optional<SavedPlayer> levelRecord;
    if (saved == nullptr && !player.respawn && player.playerId == session.GetHostRolePlayerId())
    {
        levelRecord = ReadLevelTruck(player.name, levelName);
        saved = levelRecord ? &*levelRecord : nullptr;
    }
    const std::string copyName = "MultiplayerExtensionPlayer" + std::to_string(player.playerId) + "_truck";
    // the player's own truck: a respawn's its truck as it died (SetLastTruck), else the co-op save's or the level's
    // own; a respawn's as new, without its trunk (what it carried went with the wreck)
    const auto last = player.respawn ? lastTrucks.find(player.playerId) : lastTrucks.end();
    const std::string* const source = last != lastTrucks.end()                       ? &last->second
                                      : saved != nullptr && !saved->truckSave.empty() ? &saved->truckSave
                                                                                      : nullptr;
    // made once while the player waits for a place (a whole truck loaded, shown and serialized again), not every tick
    if (source != nullptr && (!ownCopy || ownCopy->playerId != player.playerId || ownCopy->respawn != player.respawn ||
                              ownCopy->source != *source))
    {
        ownCopy = OwnCopy{player.playerId, player.respawn, *source,
                          MakeSpawnCopy(*source, copyName, player.respawn, player.respawn)};
        if (!ownCopy->copy && last == lastTrucks.end())
        {
            // made again it fails again (a damaged record, a prototype this game build lacks), and the players after
            // it would wait for good: a copy of the story teller's truck, as for a player without one
            Log::Write("join queue: player {}'s own truck cannot be made again: a copy of the story teller's follows",
                       player.playerId);
        }
    }
    if (source != nullptr && !ownCopy->copy && last != lastTrucks.end())
    {
        Log::Write("join queue: player {}'s truck as it died cannot be made again; its saved one follows",
                   player.playerId);
        lastTrucks.erase(last);
        ownCopy.reset();
        return;
    }
    // a wreck's record gets a new truck (its record's money still counts)
    const bool ownTruck = source != nullptr && ownCopy->copy && ownCopy->copy->health > 0.0f;
    std::optional<SpawnOrder> spawn;
    std::string where;
    const WrappedVehicle* teller = nullptr;
    State why = State::Empty;
    // The host-role player's place in its own save is where the level's own truck was put for that save
    // (GameMode::MakeLevelTruckTheHosts), as is the level truck's record: the hidden truck stands on it,
    // so the game's free place check finds it taken by that truck.
    bool onLevelTruck = levelRecord.has_value();
    if (!onLevelTruck && ownTruck && saved != nullptr && player.playerId == session.GetHostRolePlayerId())
    {
        const std::optional<SavedPlayer> level = ReadLevelTruck(player.name, levelName);
        onLevelTruck = level && std::hypot(level->position.x - saved->position.x,
                                           level->position.z - saved->position.z) < SiteTolerance;
    }
    // The host-role player arriving from another map (a location travel's record, without a place here) is the main
    // player: its truck comes where the game put its player truck on the map's load, the level's own truck's place.
    std::optional<SavedPlayer> arrival;
    if (!player.respawn && ownTruck && saved != nullptr && !saved->placeKnown &&
        player.playerId == session.GetHostRolePlayerId())
    {
        if (const std::optional<SavedPlayer> level = ReadLevelTruck(player.name, levelName))
        {
            arrival = *saved;
            arrival->position = level->position;
            arrival->rotation = level->rotation;
            arrival->placeKnown = true;
            saved = &*arrival;
            onLevelTruck = true;
        }
    }
    // a respawn comes next to the story teller always; a join in its own truck at its saved place
    // when that is free (the level's own truck's place: of the players' trucks - that hidden truck
    // stands on it, the level keeps it free of anything else)
    if (!player.respawn && ownTruck && saved->placeKnown && !saved->townName.empty() &&
        EngineTown::FindByName(saved->townName) != nullptr)
    {
        // inside a town the trucks stand at its entry's end, hidden and passing through each other: no
        // free place is needed
        spawn = SpawnOrder{};
        spawn->townName = saved->townName;
        spawn->position = saved->position;
        spawn->rotation = saved->rotation;
        spawn->camera = saved->camera;
        where = std::format("their truck back inside '{}'", saved->townName);
    }
    else if (!player.respawn && ownTruck && saved->placeKnown &&
        (onLevelTruck ? IsPlaceFree(saved->position + Vector3(0.0f, PlaceHeightAbove, 0.0f), session, now, true)
                      : IsSiteFree(saved->position, session, now)))
    {
        spawn = SpawnOrder{};
        spawn->position = saved->position + Vector3(0.0f, PlaceHeightAbove, 0.0f);
        spawn->rotation = saved->rotation;
        spawn->camera = saved->camera;
        where = arrival ? "their truck at the map's arrival (the level's own truck's place)" : "their truck back where it was";
    }
    else
    {
        teller = FindTellerTruck(session, players, tellerId, tellerInTown, tellerTown, why);
        if (teller == nullptr)
        {
            SetState(why, waiting.size());
            return;
        }
        if (!tellerTown.empty())
        {
            // inside a town the trucks stand at its entry's end, hidden and passing through each other
            spawn = SpawnOrder{};
            spawn->townName = tellerTown;
            if (!teller->GetPosition(spawn->position) || !teller->GetRotation(spawn->rotation))
            {
                spawn.reset();
            }
        }
        else
        {
            spawn = FindPlaceNear(*teller, session, now);
        }
        if (!spawn)
        {
            SetState(State::NoPlace, waiting.size());
            return;
        }
        where = ownTruck ? "their truck back next to the story teller" : "a copy of the story teller's truck";
    }
    std::optional<SpawnCopy> copy;
    if (ownTruck)
    {
        copy = std::move(ownCopy->copy);
    }
    else
    {
        // without its own truck: a copy of the story teller's, with an empty trunk (teller is set: the
        // saved place is only for the player's own truck)
        const EngineVehicle* const tellerVehicle = teller->GetEngineVehicle();
        const std::string tellerTruck = tellerVehicle != nullptr ? tellerVehicle->SaveXml().value_or(std::string()) : std::string();
        copy = tellerTruck.empty() ? std::nullopt : MakeSpawnCopy(tellerTruck, copyName, true);
        if (!copy)
        {
            return;  // tried again next tick
        }
    }
    // the player's own money (its record's: the co-op save's, the location it came from, a wreck's too), else the
    // story teller's; a respawn keeps what it has
    std::int32_t money = saved != nullptr ? saved->money : -1;
    if (money < 0 && teller != &levelTruck)
    {
        money = session.GetPlayerMoney(tellerId).value_or(-1);
    }
    if (int levelMoney = -1; money < 0 && LuaGame::GetPlayerMoney(levelMoney))
    {
        money = levelMoney;  // the new game's or the save's: the host's record starts from a known amount
    }
    spawn->money = player.respawn ? -1 : money;
    // every spawn carries the serialized truck, so the client's truck and its puppet here are loaded
    // from the same text; the host's record of its prototype is read off that copy
    spawn->serializedTruck = std::move(copy->serialized);
    spawn->prototypeName = std::move(copy->prototypeName);
    recentPlaces.push_back({spawn->position, now});
    Log::Write("{} queue: player {} ('{}') gets {} ({}) at ({:.1f}, {:.1f}, {:.1f}), {} more waiting",
               player.respawn ? "spawn" : "join", player.playerId, player.name, where, spawn->prototypeName,
               spawn->position.x, spawn->position.y, spawn->position.z, waiting.size() - 1);
    SetState(State::Placing, waiting.size() - 1);
    session.SendSpawn(player.playerId, *spawn);
    ownCopy.reset();
    if (player.respawn)
    {
        lastTrucks.erase(player.playerId);
    }
    placedSinceReset = true;
    lastPlacedTime = now;
    if (!spawn->townName.empty() && spawnedInTownHandler)
    {
        spawnedInTownHandler(player.playerId, spawn->townName);
    }
}

void UserJoinQueue::ForgetPlayer(PlayerId playerId)
{
    lastTrucks.erase(playerId);
    if (ownCopy && ownCopy->playerId == playerId)
    {
        ownCopy.reset();
    }
}

// The level's own player truck (hidden in the host's game) as a player's record: its place, the
// level's money and the truck serialized as it is (hidden too: the spawn's copy is made playable,
// MakeSpawnCopy). Nothing when it is not there.
std::optional<SavedPlayer> UserJoinQueue::ReadLevelTruck(const std::string& name, const std::string& levelName)
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    const EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    SavedPlayer record;
    if (vehicle == nullptr || !truck.GetPosition(record.position) || !truck.GetRotation(record.rotation))
    {
        return std::nullopt;
    }
    record.name = name;
    record.levelName = levelName;
    record.placeKnown = true;
    int money = -1;
    record.money = LuaGame::GetPlayerMoney(money) ? money : -1;
    record.truckSave = vehicle->SaveXml().value_or(std::string());
    return record;
}

std::optional<UserJoinQueue::SpawnCopy> UserJoinQueue::MakeSpawnCopy(const std::string& serializedTruck,
                                                                     const std::string& name, bool emptyTrunk,
                                                                     bool restore)
{
    int objectId = -1;
    {
        // the mod's own object: no world vehicle
        const WorldVehiclesListener::OwnCreationScope own;
        // made again as the game loads a saved truck: its guns' own fields carry its gadgets' changes already, which a
        // plain load would put on them again
        objectId = serializedTruck.empty() ? -1 : EngineObject::LoadSavedXml(serializedTruck, name);
    }
    EngineVehicle* const vehicle = objectId >= 0 ? EngineVehicle::Find(objectId) : nullptr;
    const WrappedVehicle truck(LuaGame::GetVehicleById(objectId));
    // shown as the game's Lua SetVisible shows a vehicle: the server's own truck is serialized hidden
    // (it is no player's), and so is a puppet a cutscene or a town hid
    bool ready = vehicle != nullptr && vehicle->Show();
    if (ready && emptyTrunk)
    {
        ready = InventoryManager::EmptyTrunk(*vehicle);
    }
    // as new: a truck as it died has no health left
    if (ready && restore)
    {
        ready = vehicle->RestoreAsSold();
        for (EngineGun* const gun : vehicle->GetGuns())
        {
            ready = gun->RestoreAsSold() && ready;
        }
        if (const std::optional<float> maximum = vehicle->GetMaxFuel())
        {
            vehicle->SetFuel(*maximum);
        }
    }
    SpawnCopy copy;
    if (ready && truck.GetPrototypeName(copy.prototypeName) && truck.GetHealth(copy.health))
    {
        copy.serialized = vehicle->SaveXml().value_or(std::string());
    }
    if (objectId >= 0)
    {
        LuaGame::GetObjectById(objectId).Remove();
    }
    if (copy.serialized.empty())
    {
        Log::Write("join queue: the spawn's copy of the truck cannot be made");
        return std::nullopt;
    }
    return copy;
}

bool UserJoinQueue::MakeNewTruck(const std::string& prototypeName, const std::string& name, SpawnOrder& spawn,
                                 const std::function<void(const WrappedVehicle&)>& prepare)
{
    std::string serialized;
    {
        // the mod's own object: no world vehicle
        const WorldVehiclesListener::OwnCreationScope own;
        const LuaGameObject created = LuaGame::CreateObject(prototypeName, name + "_new", EngineGame::PlayerBelong);
        int objectId = -1;
        if (const EngineVehicle* const vehicle = created.GetId(objectId) ? EngineVehicle::Find(objectId) : nullptr)
        {
            if (prepare)
            {
                prepare(WrappedVehicle(LuaGame::GetVehicleById(objectId)));
            }
            serialized = vehicle->SaveXml().value_or(std::string());
        }
        if (created.IsValid())
        {
            created.Remove();
        }
    }
    const std::optional<SpawnCopy> copy = serialized.empty() ? std::nullopt : MakeSpawnCopy(serialized, name, true);
    if (!copy)
    {
        Log::Write("join queue: no new truck '{}' made", prototypeName);
        return false;
    }
    spawn.serializedTruck = copy->serialized;
    spawn.prototypeName = copy->prototypeName;
    return true;
}

const WrappedVehicle* UserJoinQueue::FindTellerTruck(const ServerSession& session,
                                                     const VehiclesManager& players, PlayerId tellerId,
                                                     bool tellerInTown, const std::string& tellerTown, State& why)
{
    why = State::NoLivingTruck;
    const bool anyTruck = std::ranges::any_of(session.GetRemotePlayers(), [](const auto& player)
                                              { return player.second.hasVehicle; });
    if (!anyTruck && !session.IsCaravanDestroyed())
    {
        levelTruck = WrappedPlayerVehicle::Find();
        return levelTruck.IsValid() ? &levelTruck : nullptr;
    }
    if (session.IsPlayerDestroyed(tellerId))
    {
        return nullptr;
    }
    if (tellerInTown && tellerTown.empty())
    {
        why = State::InTown;  // where a town lets its trucks out is its gate
        return nullptr;
    }
    const auto teller = session.GetRemotePlayers().find(tellerId);
    const WrappedPlayerVehicle* const puppet = players.FindPuppet(tellerId);
    return teller != session.GetRemotePlayers().end() && teller->second.hasVehicle && puppet != nullptr &&
                   puppet->IsValid()
               ? puppet
               : nullptr;
}

bool UserJoinQueue::IsSiteFree(const Vector3& position, const ServerSession& session, double now) const
{
    const Vector3 place = position + Vector3(0.0f, PlaceHeightAbove, 0.0f);
    if (!IsPlaceFree(place, session, now, true))
    {
        return false;
    }
    // the game's own free place check gives the place itself back when nothing is there
    Vector3 free;
    return EnginePhysicObject::FindFreePlace(place + Vector3(0.0f, TruckPlaceRadius, 0.0f), TruckPlaceRadius, free) &&
           std::hypot(free.x - place.x, free.z - place.z) < SiteTolerance;
}

// A free place around the truck, with a truck like it; nothing when every place is taken (or the
// truck cannot be read).
std::optional<SpawnOrder> UserJoinQueue::FindPlaceNear(const WrappedVehicle& truck,
                                                       const ServerSession& session, double now) const
{
    SpawnOrder spawn;
    Vector3 forward;
    if (!truck.GetPosition(spawn.position) || !truck.GetRotation(spawn.rotation) || !truck.GetDirection(forward))
    {
        return std::nullopt;
    }
    // on the ground plane (y is up)
    forward.y = 0.0f;
    const float length = forward.Length();
    forward = length > 0.01f ? forward * (1.0f / length) : Vector3(0.0f, 0.0f, 1.0f);
    const Vector3 side(forward.z, 0.0f, -forward.x);
    const Vector3 truckPosition = spawn.position;
    // each place in the co-op's order (behind the teammate first, away from the other players'
    // trucks), moved by the game's own free place check off what is there (buildings, trees,
    // wrecks, chests) and clear of the standing breakable objects; when every place has one of those
    // near, the first such place; when the game finds none, the first place free of the players' trucks
    std::optional<Vector3> unchecked;
    std::optional<Vector3> byBreakable;
    for (const PlaceOffset& offset : arriving ? ArrivalPlaceOffsets : PlaceOffsets)
    {
        const Vector3 place = truckPosition - forward * offset.behind + side * offset.side +
                              Vector3(0.0f, PlaceHeightAbove, 0.0f);
        if (!IsPlaceFree(place, session, now))
        {
            continue;
        }
        if (!unchecked)
        {
            unchecked = place;
        }
        Vector3 free;
        if (!EnginePhysicObject::FindFreePlace(place + Vector3(0.0f, TruckPlaceRadius, 0.0f), TruckPlaceRadius, free))
        {
            continue;
        }
        free.y = place.y;
        if ((free - truckPosition).Length() > MaximumPlaceDistance || !IsPlaceFree(free, session, now))
        {
            continue;
        }
        if (!breakableNear || !breakableNear(free, BreakableClearance))
        {
            spawn.position = free;
            return spawn;
        }
        if (!byBreakable)
        {
            byBreakable = free;
        }
    }
    if (byBreakable)
    {
        Log::Write("join queue: every place near the teammate's truck has a breakable object by it; the first is taken");
        spawn.position = *byBreakable;
        return spawn;
    }
    if (unchecked)
    {
        Log::Write("join queue: the game finds no free place near the teammate's truck; the first place free of the "
                   "players' trucks is taken");
        spawn.position = *unchecked;
        return spawn;
    }
    return std::nullopt;
}

bool UserJoinQueue::IsPlaceFree(const Vector3& place, const ServerSession& session, double now, bool savedPlace) const
{
    if (blockedPlace && blockedPlace(place, savedPlace))
    {
        return false;
    }
    for (const RecentPlace& recent : recentPlaces)
    {
        if (now - recent.time <= RecentPlaceSeconds && (recent.position - place).Length() < MinimumDistance)
        {
            return false;
        }
    }
    // (the level's own truck is hidden: it takes no place)
    return std::ranges::none_of(session.GetRemotePlayers(), [&](const auto& player)
                                { return player.second.hasVehicle &&
                                         (player.second.vehicle.position - place).Length() < MinimumDistance; });
}

// Logs when the reason players wait changes.
void UserJoinQueue::SetState(State newState, std::size_t waiting)
{
    if (newState != state && newState != State::Empty && newState != State::Placing)
    {
        Log::Write("join queue: {} player(s) wait: {}", waiting, DescribeState(newState));
    }
    const bool changed = newState != state || waiting != waitingCount;
    state = newState;
    waitingCount = waiting;
    if (changed && changedHandler)
    {
        changedHandler();
    }
}
