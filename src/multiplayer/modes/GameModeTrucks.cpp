// GameModeTrucks.cpp - GameMode: the own truck, the players' records, guns, damage, wrecks and the towns' ghosts.

#include "multiplayer/modes/GameMode.h"

#include "debug/DesyncReport.h"
#include "EngineProtocol.h"
#include "data/VehiclePrototypes.h"
#include "multiplayer/AdminCommands.h"
#include "multiplayer/SceneObjects.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRadar.h"

#include "debug/MultiplayerExtensionOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#ifdef MULTIPLAYER_EXTENSION_DEBUG
// A gun of this game's own truck or of a puppet starts firing: who made it fire (the engine code's
// address: the player's fire handler, a vehicle's fire of a gun, Lua FireFromWeaponCustom, the AI).
void GameMode::OnGunFiringStarted(const GunFiringStartedEvent& event)
{
    int vehicleId = -1;
    constexpr int MaximumDepth = 4;  // gun -> its part (cabin, basket) -> the vehicle
    const EngineObject* object = EngineObject::Find(event.gunObjectId);
    for (int depth = 0; object != nullptr && depth < MaximumDepth; ++depth)
    {
        if (object->IsKindOf(EngineClasses::Vehicle))
        {
            vehicleId = object->GetId();
            break;
        }
        object = EngineObject::Find(object->GetParentId());
    }
    const std::optional<PlayerId> puppetOf = vehiclesManager.FindPlayerOfPuppet(vehicleId);
    const bool own = vehicleId >= 0 && vehicleId == EngineGame::GetOwnPlayerVehicleId();
    if (own || puppetOf)
    {
        Log::Write("diagnostic: gun {} of {} starts firing, from hta.exe+0x{:X}", event.gunObjectId,
                   own ? std::string("the own truck") : std::format("player {}'s puppet", *puppetOf), event.caller);
    }
}
#endif

void GameMode::OnVehicleAimStarted(const VehicleAimStartedEvent& event)
{
    aimedObjectId = event.targetObjectId;
}

void GameMode::OnVehicleAimStopped(const VehicleAimStoppedEvent& event)
{
    if (aimedObjectId == event.targetObjectId)
    {
        aimedObjectId = -1;
    }
}

// client: the host decides every vehicle's health, and the client takes it from the host's
// packets. A hit here would show at once and jump back when the host's value came, so only the
// own truck's shots' hits on world vehicles count here (ShotsManager: its hidden health takes them first);
// on another player's truck
// they leave only their bullet hole (that truck's health is its player's game's, through the
// host). Nothing else hurts anything, the own truck included. A blocked hit leaves nothing here:
// the host's game repeats its own hits here with their bullet holes, sparks, sound and fire
// (PartDamageManager).
EventResult GameMode::OnVehicleDamage(VehicleDamageEvent& event)
{
    if (configuration.detailedLogs)
    {
        LogPlayerTruckDamage(event);
    }
    return FilterDamage(event);
}

void GameMode::OnVehicleModifierDropped(const VehicleModifierDroppedEvent& event)
{
    const DesyncReport::VehicleWithoutChassis report(event.objectId,
                                                     worldVehiclesManager.ShareVehicle(event.objectId, vehiclesManager),
                                                     event.modifierName != nullptr ? event.modifierName : "");
    if (syncInspector)
    {
        syncInspector->ReportDesync(report);
    }
    else if (event.objectId != lastModifierDropLogged)
    {
        lastModifierDropLogged = event.objectId;
        Log::Write("invalid action: {}", report.Describe());
    }
}

// A line for the first hit, then at most one every 0.2 s per damaged, source and damage type (a
// contact damages in every physics step while the bodies touch, a machine gun many times a second):
// who damaged whom, how, the sum and the hits, both vehicles' positions here and their distance -
// the logs of the games side by side tell whether a ram or a shot happened in each. A client logs
// its own truck's, the host its players' puppets' (the host's game decides their health).
void GameMode::LogPlayerTruckDamage(const VehicleDamageEvent& event)
{
    if (!session.IsStarted() || !levelPlayed)
    {
        return;
    }
    const auto describe = [&](int objectId) -> std::string
    {
        if (objectId < 0)
        {
            return "nothing";
        }
        if (IsOwnTruck(objectId))
        {
            return std::format("this truck ({})", objectId);
        }
        if (const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(objectId))
        {
            return std::format("player {}'s truck ({})", *playerId, objectId);
        }
        const EngineObject* const object = EngineObject::Find(objectId);
        return object != nullptr ? std::format("{} '{}' ({})", object->GetClass().GetName(), object->GetName(), objectId)
                                 : std::format("object {}", objectId);
    };
    const auto isPlayerTruck = [&](int objectId) { return objectId >= 0 && IsDamageLogged(objectId); };
    if (!isPlayerTruck(event.objectId) && !isPlayerTruck(event.damageSourceObjectId))
    {
        return;
    }
    const double now = GetSecondsSinceStart();
    DamageLine& line = damageLines[{event.objectId, event.damageSourceObjectId, event.damageType}];
    line.amount += event.amount;
    ++line.steps;
    // shortcut: the hits after a line's last write stay unwritten until its next hit
    if (line.written >= 0.0 && now - line.written < 0.2)
    {
        return;
    }
    const auto position = [](int objectId) -> std::optional<Vector3>
    {
        const EnginePhysicObject* const object = EnginePhysicObject::Find(objectId);
        return object != nullptr ? object->GetPosition() : std::nullopt;
    };
    const std::optional<Vector3> damaged = position(event.objectId);
    const std::optional<Vector3> source = position(event.damageSourceObjectId);
    const auto text = [](const std::optional<Vector3>& at)
    { return at ? std::format("({:.1f}, {:.1f}, {:.1f})", at->x, at->y, at->z) : std::string("(unknown)"); };
    Log::Write("{}: {} took {:.1f} from {} in {} hit(s); here at {} and {}{}",
               event.damageType == EngineVehicle::CollisionDamageType ? std::string("collision")
                                                                     : std::format("damage type {}", event.damageType),
               describe(event.objectId), line.amount, describe(event.damageSourceObjectId), line.steps, text(damaged),
               text(source), damaged && source ? std::format(", {:.1f} m apart", (*damaged - *source).Length()) : std::string());
    line = DamageLine{now};
}

// The destroyed players' trucks (not the own), each with this game's vehicle that destroyed it.
std::map<PlayerId, VehiclesManager::DestroyedTruck> GameMode::FindDestroyedPlayerTrucks() const
{
    std::map<PlayerId, VehiclesManager::DestroyedTruck> trucks;
    for (const NetworkProtocol::DestroyedPlayer& destroyed : session.GetDestroyedPlayers())
    {
        if (destroyed.playerId != session.GetLocalPlayerId())
        {
            trucks[destroyed.playerId] = {
                worldVehiclesManager.FindSharedVehicle(destroyed.damageSource, session.GetLocalPlayerId(), vehiclesManager),
                static_cast<EngineVehicle::DeathKind>(destroyed.deathKind)};
        }
    }
    return trucks;
}

// The trucks the host hides inside its towns: not drawn, no collisions, no damage.
void GameMode::HideTownTrucks(const std::vector<PlayerId>& hiddenPlayerIds)
{
    std::set<int> truckIds;
    unsigned missing = 0;
    for (const PlayerId playerId : hiddenPlayerIds)
    {
        // the own truck too: its player is in the town's window, and a truck driving through would
        // hit it there
        if (const int truckId = FindPlayerTruckId(playerId); truckId >= 0)
        {
            truckIds.insert(truckId);
        }
        else
        {
            ++missing;
        }
    }
    if (truckIds != townHiddenTruckIds || hiddenPlayerIds != townHiddenPlayerIds)
    {
        Log::Write("towns: {} truck(s) hidden here inside the towns{}", truckIds.size(),
                   missing > 0 ? std::format(" ({} player(s) without a puppet here)", missing) : std::string());
    }
    townHiddenPlayerIds = hiddenPlayerIds;
    for (const int truckId : townHiddenTruckIds)
    {
        if (EngineVehicle* const truck = !truckIds.contains(truckId) ? EngineVehicle::Find(truckId) : nullptr)
        {
            truck->SetHidden(false);
        }
    }
    for (const int truckId : truckIds)
    {
        if (EngineVehicle* const truck = EngineVehicle::Find(truckId); truck == nullptr || !truck->SetHidden(true))
        {
            Log::Write("towns: truck {} not hidden", truckId);
        }
    }
    townHiddenTruckIds = std::move(truckIds);
}

// The trucks passing a town's gate or inside a town, and the AFK players' while protected: they pass
// through every other vehicle in this game (until they touch none once they stop being ghosts);
// the host's game (the damage is the host's) also makes them immortal.
void GameMode::SetTownGhosts(const std::vector<PlayerId>& ghostPlayerIds)
{
    townGhostPlayerIds = ghostPlayerIds;
    ApplyGhosts();
}

// The ghosts: the towns' and the protected AFK players' (immortal in the host's game) and an admin's
// SetNoCollision (mortal). The AI ignores the immortal ghosts and an admin's SetInvincible trucks: an
// invincible truck is no target.
void GameMode::ApplyGhosts()
{
    std::set<PlayerId> immortalPlayers(townGhostPlayerIds.begin(), townGhostPlayerIds.end());
    if (session.AreAfkTrucksProtected())
    {
        immortalPlayers.insert(session.GetAfkPlayers().begin(), session.GetAfkPlayers().end());
    }
    std::set<PlayerId> ghostPlayers = immortalPlayers;
    ghostPlayers.insert(session.GetNoCollisionPlayers().begin(), session.GetNoCollisionPlayers().end());
    std::set<PlayerId> ignoredPlayers = immortalPlayers;
    ignoredPlayers.insert(session.GetInvinciblePlayers().begin(), session.GetInvinciblePlayers().end());
    const auto findTrucks = [this](const std::set<PlayerId>& playerIds)
    {
        std::set<int> truckIds;
        for (const PlayerId playerId : playerIds)
        {
            if (const int truckId = FindPlayerTruckId(playerId); truckId >= 0)
            {
                truckIds.insert(truckId);
            }
        }
        return truckIds;
    };
    std::set<int> truckIds = findTrucks(ghostPlayers);
    std::set<int> immortalTruckIds = findTrucks(immortalPlayers);
    std::set<int> ignoredTruckIds = findTrucks(ignoredPlayers);
    for (const int truckId : townGhostTruckIds)
    {
        EngineVehicle* const truck = truckIds.contains(truckId) ? nullptr : EngineVehicle::Find(truckId);
        if (truck != nullptr)
        {
            // the host lists a truck until it touches no other one in its game (TownsManager): here
            // too it is solid once it touches none
            truck->RemoveGhostWhenPossible();
        }
    }
    for (const int truckId : truckIds)
    {
        EngineVehicle* const truck = townGhostTruckIds.contains(truckId) ? nullptr : EngineVehicle::Find(truckId);
        if (truck != nullptr && !truck->SetGhost(true))
        {
            Log::Write("ghosts: truck {} not made a ghost", truckId);
        }
    }
    for (const int truckId : immortalGhostTruckIds)
    {
        if (!immortalTruckIds.contains(truckId) && EngineVehicle::Find(truckId) != nullptr)
        {
            SetGhostImmortal(truckId, false);
        }
    }
    for (const int truckId : immortalTruckIds)
    {
        if (!immortalGhostTruckIds.contains(truckId) && EngineVehicle::Find(truckId) != nullptr)
        {
            SetGhostImmortal(truckId, true);
        }
    }
    for (const int truckId : aiIgnoredTruckIds)
    {
        EngineVehicle* const truck = ignoredTruckIds.contains(truckId) ? nullptr : EngineVehicle::Find(truckId);
        if (truck != nullptr)
        {
            truck->SetAiIgnored(false);
        }
    }
    for (const int truckId : ignoredTruckIds)
    {
        EngineVehicle* const truck = aiIgnoredTruckIds.contains(truckId) ? nullptr : EngineVehicle::Find(truckId);
        if (truck != nullptr && !truck->SetAiIgnored(true))
        {
            Log::Write("ghosts: truck {} not ignored by the AI", truckId);
        }
    }
    if (truckIds != townGhostTruckIds || ignoredTruckIds != aiIgnoredTruckIds)
    {
        Log::Write("{} truck(s) ghosts here (at the towns, AFK, an admin's), {} immortal; {} the AI ignores",
                   truckIds.size(), immortalTruckIds.size(), ignoredTruckIds.size());
    }
    townGhostTruckIds = std::move(truckIds);
    immortalGhostTruckIds = std::move(immortalTruckIds);
    aiIgnoredTruckIds = std::move(ignoredTruckIds);
}

void GameMode::PlaceStuckGhost(PlayerId playerId)
{
    const WrappedPlayerVehicle own = WrappedPlayerVehicle::Find();
    const WrappedPlayerVehicle* const truck =
        playerId == session.GetLocalPlayerId() ? &own : vehiclesManager.FindPuppet(playerId);
    Vector3 position;
    if (truck == nullptr || !truck->GetPosition(position))
    {
        return;
    }
    const std::optional<Vector3> place = AdminCommands::FindFreeTruckPlace(position, truck->GetObjectId());
    if (!place)
    {
        Log::Write("towns: no free place for player {}'s truck, a ghost inside another truck", playerId);
        return;
    }
    NetworkProtocol::AdminCommand command;
    command.action = NetworkProtocol::AdminAction::Teleport;
    command.target = {SharedVehicleReference::Kind::Player, playerId};
    command.position = *place;
    if (!session.SendAdminCommand(command))
    {
        Log::Write("towns: player {}'s truck, a ghost inside another truck, cannot be moved", playerId);
    }
}

