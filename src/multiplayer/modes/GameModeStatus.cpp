// GameModeStatus.cpp - GameMode: spectating, the lobby's and lives' windows, the ImGui window, notices and the log's status lines.

#include "multiplayer/modes/GameMode.h"

#include "EngineProtocol.h"
#include "data/VehiclePrototypes.h"
#include "debug/DesyncReport.h"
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
#include <initializer_list>
#include <iterator>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    constexpr std::uint32_t LeftMouseButton = 1u;  // MouseInputEvent::buttons
    constexpr float BotSpawnDistance = 25.0f;  // m in front of the own truck (a new bot, a vehicle brought here)

    using TruckCategory = MultiplayerExtensionOverlay::Status::TruckOptions::Category;

    // The node of that path in a category tree, made when missing (an empty part: none).
    TruckCategory& FindCategory(TruckCategory& root, std::initializer_list<std::string_view> path)
    {
        TruckCategory* node = &root;
        for (const std::string_view part : path)
        {
            if (part.empty())
            {
                continue;
            }
            auto child = std::ranges::find(node->categories, part, &TruckCategory::name);
            if (child == node->categories.end())
            {
                node->categories.push_back({std::string(part)});
                child = std::prev(node->categories.end());
            }
            node = &*child;
        }
        return *node;
    }

    void SortCategory(TruckCategory& category)
    {
        std::ranges::sort(category.categories, {}, &TruckCategory::name);
        std::ranges::sort(category.names);
        for (TruckCategory& child : category.categories)
        {
            SortCategory(child);
        }
    }

    // The ImGui window's view of this game's vehicle with that object id (none: -1 or gone).
    MultiplayerExtensionOverlay::Status::Vehicle ReadOverlayVehicle(int objectId, int ownBelong)
    {
        MultiplayerExtensionOverlay::Status::Vehicle info;
        if (objectId < 0)
        {
            return info;
        }
        const WrappedVehicle vehicle(LuaGame::GetVehicleById(objectId));
        const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
        if (engineVehicle == nullptr || !vehicle.GetHealth(info.health))
        {
            return info;
        }
        info.exists = true;
        info.objectId = objectId;
        info.maximumHealth = engineVehicle->GetMaxHealth().value_or(0.0f);
        info.fuel = engineVehicle->GetFuel().value_or(-1.0f);
        info.maximumFuel = engineVehicle->GetMaxFuel().value_or(-1.0f);
        vehicle.GetPrototypeName(info.prototypeName);
        vehicle.GetPosition(info.position);
        if (vehicle.GetBelong(info.belong))
        {
            info.relationship = static_cast<int>(EngineGame::GetRelationship(ownBelong, info.belong));
        }
        for (const EngineGun* const gun : vehicle.GetWeapons())
        {
            info.guns.push_back({std::string(EnginePrototype::GetName(gun->GetPrototypeId())), gun->GetShellsInCharge(),
                                 gun->GetChargeSize(), gun->GetShellsInPool(), gun->GetFullShellsInPool()});
        }
        return info;
    }
}

// While the own truck is destroyed (and the caravan is not), the camera follows a living
// teammate's truck: the one it followed while that lives, else the first (the host's first).
void GameMode::UpdateSpectating()
{
    int playerId = -1;
    int objectId = -1;
    if (session.IsStarted() && levelPlayed &&
        (session.IsLocalPlayerDestroyed() || IsWaitingForPlace() || IsServerViewShown()) &&
        !session.IsCaravanDestroyed())
    {
        // the destroyed players' trucks are not among them
        const std::map<PlayerId, RemotePlayer>& players = session.GetRemotePlayers();
        const PlayerId tellerId = GetCaravan().GetStoryTeller();
        if (IsWaitingForPlace() && players.contains(tellerId))
        {
            // waiting for its place next to the story teller: watching it
            playerId = tellerId;
            objectId = vehiclesManager.FindPuppetObjectId(tellerId);
        }
        else if (spectatedPlayerId >= 0 && players.contains(static_cast<PlayerId>(spectatedPlayerId)))
        {
            playerId = spectatedPlayerId;
            objectId = vehiclesManager.FindPuppetObjectId(static_cast<PlayerId>(spectatedPlayerId));
        }
        else if (IsServerViewShown() && players.contains(tellerId))
        {
            playerId = tellerId;  // the server's shown window: the story teller's
            objectId = vehiclesManager.FindPuppetObjectId(tellerId);
        }
        for (auto player = players.begin(); objectId < 0 && player != players.end(); ++player)
        {
            playerId = player->first;
            objectId = vehiclesManager.FindPuppetObjectId(player->first);
        }
        if (objectId < 0)
        {
            playerId = -1;
        }
    }
    if (objectId == spectatedObjectId)
    {
        return;
    }
    if (!EngineGame::SetCameraVehicle(objectId))
    {
        Log::Write("camera cannot follow player {}'s truck (object {})", playerId, objectId);
    }
    else if (objectId >= 0)
    {
        const EnginePhysicObject* const truck = EnginePhysicObject::Find(objectId);
        const std::optional<Vector3> at = truck != nullptr ? truck->GetPosition() : std::nullopt;
        Log::Write("camera follows player {}'s truck ('{}', object {}{})", playerId,
                   session.GetPlayerName(static_cast<PlayerId>(playerId)), objectId,
                   at ? std::format(" at {:.1f}, {:.1f}, {:.1f}", at->x, at->y, at->z) : std::string(", no position"));
    }
    else
    {
        Log::Write("camera follows the own truck again");
    }
    spectatedObjectId = objectId;
    spectatedPlayerId = playerId;
}

// The spectating camera in the player's view: each tick it looks where the watched player's camera
// looked in its last State (a client sends its own, the host relays it to the others).
void GameMode::FollowSpectatedView()
{
    if (!spectatorFollowsView || spectatedObjectId < 0)
    {
        return;
    }
    const std::map<PlayerId, RemotePlayer>& players = session.GetRemotePlayers();
    const auto player = players.find(static_cast<PlayerId>(spectatedPlayerId));
    if (player != players.end() && player->second.camera.known)
    {
        EngineGame::SetCameraAngles(player->second.camera.yaw, player->second.camera.pitch);
    }
}

// While the camera follows a teammate's truck in free view, holding the left button turns it with
// the mouse; a dedicated server's shown window turns so whatever its camera follows (its own
// hidden truck too, when no player's truck is left), as nobody drives there.
// The game still gets the mouse: its cursor moves along, a click still reaches its windows.
EventResult GameMode::OnMouseInput(const MouseInputEvent& event)
{
    if (event.deltaX != 0 || event.deltaY != 0 || event.wheel != 0 || event.buttons != 0)
    {
        OnPlayerActivity();
    }
    const bool lookedAt = spectatedObjectId >= 0 || IsServerViewShown();
    if (!lookedAt || spectatorFollowsView || (event.buttons & LeftMouseButton) == 0 ||
        (event.deltaX == 0 && event.deltaY == 0))
    {
        return EventResult::Continue;
    }
    float yaw = 0.0f;
    float pitch = 0.0f;
    if (EngineGame::GetCameraAngles(yaw, pitch))
    {
        constexpr float FullTurn = 6.2831853f;
        // the camera turns while the left button is held, as the game's own mouse look turns it
        yaw = std::remainder(yaw - static_cast<float>(event.deltaX) * EngineGame::CameraTurnPerMouseCount,
                             FullTurn);
        pitch = std::clamp(pitch - static_cast<float>(event.deltaY) * EngineGame::CameraTurnPerMouseCount,
                           -EngineGame::DrivingCameraPitchLimit, EngineGame::DrivingCameraPitchLimit);
        EngineGame::SetCameraAngles(yaw, pitch);
    }
    return EventResult::Continue;
}

// The game's target info shows what the own truck aims at, which a destroyed truck does
// not: while the camera follows a teammate's truck it shows what the cursor is on instead (not
// that truck itself, as the game leaves out the own).
void GameMode::UpdateSpectatorTargetInfo()
{
    if (spectatedObjectId < 0)
    {
        if (targetInfoShown)
        {
            EngineGame::ClearTargetInfoObject();
            targetInfoShown = false;
        }
        return;
    }
    const int objectId = EngineGame::GetCursorObjectId();
    targetInfoShown = EngineGame::SetTargetInfoObject(objectId != spectatedObjectId ? objectId : -1);
}

// An admin's command for this game, as it comes (Session::SendAdminCommand).
void GameMode::RunAdminCommand(const NetworkProtocol::AdminCommand& command)
{
    if (RunRoleAdminCommand(command))
    {
        return;
    }
    if (command.action == NetworkProtocol::AdminAction::ServerView)
    {
        if (MayShowServerView(command.adminPlayerId))
        {
            SetServerViewShown(command.amount > 0.0f);
        }
        else
        {
            Log::Write("the server's window stays as it is: player {} may not show it (coop-mode.toml's "
                       "server-view-expose, the host-role player only)", command.adminPlayerId);
        }
        return;
    }
    if (command.action >= NetworkProtocol::AdminAction::ChangeTruck &&
        command.action <= NetworkProtocol::AdminAction::RemoveItems)
    {
        EditPlayerTruck(command);
        return;
    }
    AdminCommands::Run(command, session, vehiclesManager, worldVehiclesManager);
}

// The spectating window's < / > ("Your truck got destroyed", a dedicated server's shown window): the
// player before / after the followed one (by id), of the players whose trucks are here.
void GameMode::StepSpectated(int step)
{
    std::vector<PlayerId> playerIds;
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        if (vehiclesManager.FindPuppetObjectId(playerId) >= 0)
        {
            playerIds.push_back(playerId);
        }
    }
    if (playerIds.empty())
    {
        return;
    }
    const auto current = std::ranges::find(playerIds, static_cast<PlayerId>(spectatedPlayerId));
    const std::ptrdiff_t count = std::ssize(playerIds);
    const std::ptrdiff_t index = current == playerIds.end() ? 0 : ((current - playerIds.begin()) + step % count + count) % count;
    spectatedPlayerId = playerIds[static_cast<std::size_t>(index)];
    RequestRefresh();
}

// What the ImGui window shows (it draws on the game's rendering, from its own copy).
void GameMode::PublishOverlayStatus(bool hasLocalVehicle, const VehicleSnapshot& localVehicle)
{
    if (overlay == nullptr)
    {
        return;
    }
    MultiplayerExtensionOverlay::Status status;
    status.moduleVersion = moduleVersion;
    status.networkRunning = started;
    status.sessionStarted = started && session.IsStarted();
    DescribeOverlayRole(status);
    status.connected = status.sessionStarted && session.IsConnected();
    status.admin = session.IsLocalAdmin() || status.host;  // the server's own window too (no player of its own)
    status.localPlayerId = session.GetLocalPlayerId();
    status.localPlayerName = session.GetPlayerName(session.GetLocalPlayerId());
    if (status.localPlayerName.empty())
    {
        status.localPlayerName = configuration.playerName;
    }
    status.serverPing = session.GetPing(NetworkProtocol::ServerPlayerId).value_or(-1.0);
    if (syncInspector)
    {
        status.syncInspector = syncInspector->GetLines();
    }
    status.hasLocalVehicle = hasLocalVehicle;
    status.localPosition = localVehicle.position;
    status.localVehicleFailure = lastLocalVehicleFailure;
    if (!LuaGame::GetPlayerMoney(status.localMoney))
    {
        status.localMoney = -1;
    }
    int ownBelong = EngineGame::PlayerBelong;
    if (hasLocalVehicle)
    {
        WrappedPlayerVehicle::Find().GetBelong(ownBelong);
    }
    // this game's vehicle of a player's truck or a host's world vehicle
    const auto readVehicle = [&](SharedVehicleReference::Kind kind, int id) {
        return ReadOverlayVehicle(
            worldVehiclesManager.FindSharedVehicle({kind, id}, session.GetLocalPlayerId(), vehiclesManager), ownBelong);
    };
    const double now = GetSecondsSinceStart();
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        MultiplayerExtensionOverlay::Status::Player player;
        player.playerId = playerId;
        player.name = session.GetPlayerName(playerId);
        player.hostRole = IsHostRolePlayer(playerId);
        player.leader = GetCaravan().Exists() && playerId == GetCaravan().GetLeader();
        player.storyTeller = GetCaravan().Exists() && playerId == GetCaravan().GetStoryTeller();
        player.local = playerId == session.GetLocalPlayerId();
        player.ping = session.GetPing(playerId).value_or(-1.0);
        player.destroyed = session.IsPlayerDestroyed(playerId);
        player.invincible = session.IsPlayerInvincible(playerId);
        player.noCollision = session.HasPlayerNoCollision(playerId);
        player.vehicle = readVehicle(SharedVehicleReference::Kind::Player, playerId);
        if (player.local)
        {
            player.money = status.localMoney;
        }
        else
        {
            if (const auto remote = session.GetRemotePlayers().find(playerId); remote != session.GetRemotePlayers().end())
            {
                player.secondsSinceState = now - remote->second.lastStateTime;
            }
            player.money = GetPlayerMoneyRecord(playerId);
        }
        // the own player first
        status.players.insert(player.local ? status.players.begin() : status.players.end(), std::move(player));
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    AddOverlayBots(status, [&](int objectId) { return readVehicle(SharedVehicleReference::Kind::World, objectId); });
#endif
    // the team list: the players' side, the sides of the world vehicles and of the listed vehicles
    std::set<int> belongs = worldVehiclesManager.GetBelongs();
    belongs.insert(EngineGame::PlayerBelong);
    for (const MultiplayerExtensionOverlay::Status::Player& player : status.players)
    {
        if (player.vehicle.exists)
        {
            belongs.insert(player.vehicle.belong);
        }
    }
    for (const int belong : belongs)
    {
        status.sides.push_back({belong, static_cast<int>(EngineGame::GetRelationship(ownBelong, belong))});
    }
    status.puppetCount = vehiclesManager.GetCount();
    status.snapCount = vehiclesManager.GetSnapCount();
    status.worldVehicleCount = worldVehiclesManager.GetCount();
    status.tickCount = tickCount;
    if (truckOptionsPlayerId >= 0 && status.admin)
    {
        UpdateTruckOptions();
    }
    status.truckOptions = truckOptions;
    overlay->Publish(status);
}

// The ImGui window's Truck Change: what it offers for its player's truck as this game has it (the own truck
// or a puppet), read again when that truck or its parts change (its trunk alone when only that does): the
// trucks' kinds (the abstract
// vehicle prototypes that others name their ParentPrototype) and those others by kind, what a trunk takes
// (weapons by class and resource type, gadgets, wares, quest items), and for each slot of the truck the
// parts the game itself lets on it (EngineVehicle::PartFitsSlot).
void GameMode::UpdateTruckOptions()
{
    using TruckOptions = MultiplayerExtensionOverlay::Status::TruckOptions;
    const int objectId = worldVehiclesManager.FindSharedVehicle(
        {SharedVehicleReference::Kind::Player, truckOptionsPlayerId}, session.GetLocalPlayerId(), vehiclesManager);
    const WrappedVehicle truck = objectId >= 0 ? WrappedVehicle(LuaGame::GetVehicleById(objectId)) : WrappedVehicle();
    const EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    std::vector<std::pair<std::string, int>> trunk;
    for (const NetworkProtocol::InventoryItem& item :
         InventoryManager::Read(vehicle).value_or(std::vector<NetworkProtocol::InventoryItem>{}))
    {
        trunk.emplace_back(std::string(EnginePrototype::GetName(item.prototypeId)), item.amount);
    }
    std::string key = std::format("{}/{}", truckOptionsPlayerId, vehicle != nullptr ? objectId : -1);
    if (VehicleAppearance appearance; vehicle != nullptr && truck.ReadAppearance(appearance))
    {
        for (const VehicleAppearance::Part& part : appearance.parts)
        {
            key += std::format(" {}={}", part.slotName, part.prototypeName);
        }
    }
    if (truckOptions != nullptr && key == truckOptionsKey)
    {
        if (truckOptions->trunk != trunk)
        {
            auto options = std::make_shared<TruckOptions>(*truckOptions);
            options->trunk = std::move(trunk);
            truckOptions = std::move(options);
        }
        return;
    }
    truckOptionsKey = key;
    auto options = std::make_shared<TruckOptions>();
    options->playerId = truckOptionsPlayerId;
    options->truckFound = vehicle != nullptr;
    if (vehicle != nullptr)
    {
        std::vector<int> partIds;  // what a slot may take: the parts but the chassis (the truck's own)
        std::set<std::string> abstractVehicles;
        std::set<std::string> kinds;
        for (int prototypeId = 0, count = EnginePrototype::GetCount(); prototypeId < count; ++prototypeId)
        {
            const std::string_view name = EnginePrototype::GetName(prototypeId);
            const EngineClass prototypeClass = EnginePrototype::GetClass(prototypeId);
            if (EnginePrototype::IsAbstract(prototypeId))
            {
                if (prototypeClass.IsKindOf(EngineClasses::Vehicle))
                {
                    abstractVehicles.emplace(name);
                }
                continue;
            }
            if (prototypeClass.IsKindOf(EngineClasses::Vehicle))
            {
                const std::string kind = EnginePrototype::GetParentName(prototypeId);
                FindCategory(options->prefabs, {kind.empty() ? std::string_view("(no kind)") : std::string_view(kind)})
                    .names.emplace_back(name);
                kinds.insert(kind);
            }
            const std::string size = EnginePrototype::GetResourceTypeName(prototypeId);
            if (prototypeClass.IsKindOf(EngineClasses::Gun) || prototypeClass.IsKindOf(EngineClasses::CompoundGun))
            {
                FindCategory(options->items, {"Weapons", prototypeClass.GetName(), size}).names.emplace_back(name);
            }
            else if (prototypeClass.IsKindOf(EngineClasses::Gadget))
            {
                FindCategory(options->items, {"Gadgets", size}).names.emplace_back(name);
            }
            else if (prototypeClass.IsKindOf(EngineClasses::QuestItem))
            {
                FindCategory(options->items, {"Quest items"}).names.emplace_back(name);
            }
            else if (prototypeClass.IsKindOf(EngineClasses::Ware))
            {
                FindCategory(options->items, {"Wares"}).names.emplace_back(name);
            }
            if (prototypeClass.IsKindOf(EngineClasses::VehiclePart) && !prototypeClass.IsKindOf(EngineClasses::Chassis))
            {
                partIds.push_back(prototypeId);
            }
        }
        // a kind: an abstract vehicle prototype a truck's prototype derives from (it makes no object itself)
        std::ranges::set_intersection(kinds, abstractVehicles, std::back_inserter(options->kinds));
        SortCategory(options->prefabs);
        SortCategory(options->items);
        for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
        {
            if (slotName == VehiclePrototypes::ChassisSlot)
            {
                continue;
            }
            TruckOptions::Slot slot;
            slot.name = slotName;
            slot.body = std::ranges::find(VehiclePrototypes::BodySlotNames, slotName) != VehiclePrototypes::BodySlotNames.end();
            slot.part = EnginePrototype::GetName(vehicle->GetPartPrototypeId(slotName));
            for (const int partId : partIds)
            {
                if (vehicle->PartFitsSlot(slotName, partId))
                {
                    slot.fitting.emplace_back(EnginePrototype::GetName(partId));
                }
            }
            std::ranges::sort(slot.fitting);
            if (!slot.part.empty() || !slot.fitting.empty())
            {
                options->slots.push_back(std::move(slot));
            }
        }
        options->trunk = std::move(trunk);
    }
    truckOptions = std::move(options);
}

// The ImGui window's admin buttons: each becomes an admin command (positions found here).
void GameMode::RunOverlayRequests(const VehicleSnapshot* localVehicle)
{
    if (overlay == nullptr)
    {
        return;
    }
    using Kind = MultiplayerExtensionOverlay::Request::Kind;
    using Action = NetworkProtocol::AdminAction;
    const SharedVehicleReference ownTruck{SharedVehicleReference::Kind::Player, session.GetLocalPlayerId()};
    // this game's vehicle the reference names (not valid: none)
    const auto findVehicle = [&](const SharedVehicleReference& reference) {
        const int objectId = worldVehiclesManager.FindSharedVehicle(reference, session.GetLocalPlayerId(), vehiclesManager);
        return objectId >= 0 ? WrappedVehicle(LuaGame::GetVehicleById(objectId)) : WrappedVehicle();
    };
    for (const MultiplayerExtensionOverlay::Request& request : overlay->TakeRequests())
    {
        if (request.kind == Kind::ReloadScripts)
        {
            ReloadScriptTriggers();
            continue;
        }
        if (request.kind == Kind::SetSoundVolume)
        {
            SetServerSoundVolume(request.amount);
            continue;
        }
        if (request.kind == Kind::ShowTruckOptions)
        {
            truckOptionsPlayerId =
                request.target.kind == SharedVehicleReference::Kind::Player ? static_cast<int>(request.target.id) : -1;
            truckOptions.reset();  // read for that player's truck
            continue;
        }
        if (request.kind == Kind::WatchPlayer)
        {
            spectatedPlayerId = request.target.id;  // the server's shown window follows it (UpdateSpectating)
            RequestRefresh();
            continue;
        }
        if (request.kind == Kind::StartTestVoteHalf || request.kind == Kind::StartTestVoteAll)
        {
            if (!StartTestVote(request.kind == Kind::StartTestVoteAll ? VoteThreshold::All : VoteThreshold::Half))
            {
                Log::Write("votes: no test vote (not hosting, or no caravan)");
            }
            continue;
        }
        NetworkProtocol::AdminCommand command;
        command.target = request.target;
        command.amount = request.amount;
        command.belong = request.belong;
        command.behaviour = request.behaviour;
        command.prototypeName = request.prototypeName;
        command.slotName = request.slotName;
        std::optional<Vector3> position;
        bool needsPosition = false;
        switch (request.kind)
        {
        case Kind::TeleportToPosition:
            command.action = Action::Teleport;
            needsPosition = true;
            position = request.position;
            break;
        case Kind::TeleportToAimPoint:
            command.action = Action::Teleport;
            needsPosition = true;
            if (localVehicle != nullptr && localVehicle->hasAimPoint)
            {
                position = localVehicle->aimPoint + Vector3(0.0f, 1.0f, 0.0f);
            }
            break;
        case Kind::TeleportToNavPoint:
            // the game's placing on the ground takes the ground's height at the point's x, z
            command.action = Action::Teleport;
            needsPosition = true;
            position = navPointsManager.GetPoint(levelName);
            break;
        case Kind::TeleportToVehicle:
            command.action = Action::Teleport;
            command.target = ownTruck;
            needsPosition = true;
            if (const WrappedVehicle vehicle = findVehicle(request.target); vehicle.IsValid())
            {
                position = AdminCommands::FindPlaceNear(vehicle);
            }
            break;
        case Kind::TeleportVehicleHere:
            // a player's truck behind the own one, a world vehicle (a bot) in front of it
            command.action = Action::Teleport;
            needsPosition = true;
            position = request.target.kind == SharedVehicleReference::Kind::Player
                           ? AdminCommands::FindPlaceNear(WrappedPlayerVehicle::Find())
                           : AdminCommands::FindPlaceAhead(WrappedPlayerVehicle::Find(), BotSpawnDistance);
            break;
        case Kind::Repair:
            command.action = Action::Repair;
            break;
        case Kind::SetHealth:
            command.action = Action::SetHealth;
            break;
        case Kind::SetFuel:
            command.action = Action::SetFuel;
            break;
        case Kind::Refuel:
            command.action = Action::Refuel;
            break;
        case Kind::RestockAmmo:
            command.action = Action::RestockAmmo;
            break;
        case Kind::SetSide:
            command.action = Action::SetSide;
            break;
        case Kind::SetMoney:
            command.action = Action::SetMoney;
            break;
        case Kind::SpawnBot:
            command.action = Action::SpawnBot;
            needsPosition = true;
            position = AdminCommands::FindPlaceAhead(WrappedPlayerVehicle::Find(), BotSpawnDistance);
            break;
        case Kind::RemoveAllBots:
            command.action = Action::RemoveAllBots;
            break;
        case Kind::RemoveBot:
            command.action = Action::RemoveBot;
            break;
        case Kind::SetBotBehaviour:
            command.action = Action::SetBotBehaviour;
            break;
        case Kind::ShowServerView:
            command.action = Action::ServerView;
            break;
        case Kind::ChangeTruck:
            command.action = Action::ChangeTruck;
            break;
        case Kind::SetPart:
            command.action = Action::SetPart;
            break;
        case Kind::AddItems:
            command.action = Action::AddItems;
            break;
        case Kind::RemoveItems:
            command.action = Action::RemoveItems;
            break;
        case Kind::ResetInfectionZones:
            command.action = Action::ResetInfectionZones;
            break;
        case Kind::SetInvincible:
            command.action = Action::SetInvincible;
            break;
        case Kind::SetNoCollision:
            command.action = Action::SetNoCollision;
            break;
        case Kind::CaravanTeleport:
            command.action = Action::CaravanTeleport;
            break;
        case Kind::KickPlayer:
            command.action = Action::Kick;
            break;
        case Kind::BanPlayer:
            command.action = Action::Ban;
            break;
        case Kind::StartTestVoteHalf:
        case Kind::StartTestVoteAll:
        case Kind::WatchPlayer:
        case Kind::SetSoundVolume:
        case Kind::ShowTruckOptions:
        case Kind::ReloadScripts:
            break;  // above
        }
        if (needsPosition)
        {
            if (!position)
            {
                Log::Write("admin: no place for it (no aim point, no nav point on this level's map, or the vehicle is not there)");
                continue;
            }
            command.position = *position;
        }
        if (!session.SendAdminCommand(command))
        {
            Log::Write("admin: this player is not an admin (or not in a co-op game)");
        }
    }
}

void GameMode::WriteStatus()
{
    const bool hasLocalVehicle = levelPlayed && LuaScript::IsAvailable() && WrappedPlayerVehicle::Find().IsValid();
    Log::Write("status: player id {}, {}, {} other player(s), {} puppet(s), {} snap(s), {} world vehicle(s), "
               "local truck {}, puppet teams' AI steps skipped {}, AI fire orders to puppets dropped {}, AI driving orders to puppets dropped {}, "
               "scene scripts: {} sent, {} run for the host, {} not run here, "
               "breakable objects: {} changes sent, {} of the host's made, {} of this game's not made, "
               "loot chests: {} changes sent, {} of the host's made, {} of this game's not kept, "
               "inventory: {} kinds given to puppets, "
               "{} takes by chests, {} saved trunks given, {} inventory windows, "
               "town gates: {} changes sent, {} of the host's made, {} of this game's not made, "
               "town shops: {} wares sent, {} of the host's set, {} not traded here, "
               "town deals: {} sent, {} done, {} refused",
               session.GetLocalPlayerId(), session.IsConnected() ? "connected" : "not connected",
               session.GetRemotePlayers().size(), vehiclesManager.GetCount(), vehiclesManager.GetSnapCount(),
               worldVehiclesManager.GetCount(), hasLocalVehicle ? "yes" : "no",
               PuppetListener::TakeSkippedStepCount(), PuppetListener::TakeIgnoredFireCount(),
               PuppetListener::TakeIgnoredOrderCount(),
               sceneManager.TakeSentCount(), sceneManager.TakeRunCount(), sceneManager.TakeBlockedCount(),
               sceneManager.GetWorldObjects().TakeSentCount(), sceneManager.GetWorldObjects().TakeAppliedCount(),
               sceneManager.GetWorldObjects().TakeBlockedCount(), sceneManager.GetChests().TakeSentCount(),
               sceneManager.GetChests().TakeAppliedCount(), sceneManager.GetChests().TakeBlockedCount(),
               inventoryManager.TakeAppliedCount(),
               inventoryManager.TakeTakeCount(), inventoryManager.TakeGivenCount(),
               inventoryManager.TakeWindowChangeCount(),
               sceneManager.GetTowns().TakeSentCount(), sceneManager.GetTowns().TakeAppliedCount(),
               sceneManager.GetTowns().TakeBlockedCount(), sceneManager.GetShops().TakeSentCount(),
               sceneManager.GetShops().TakeAppliedCount(), sceneManager.GetShops().TakeMissingCount(),
               townDealsManager.TakeSentCount(), townDealsManager.TakeDoneCount(), townDealsManager.TakeRefusedCount());
    WriteRoleStatus();
}

// The killer named here (a player's name, else the vehicle's shown name in this game's language),
// with the text id's "By" line; without one the line names only the players.
void GameMode::ShowNotice(const SceneNotice& notice)
{
    std::vector<std::string> arguments = notice.names;
    std::string textId = notice.textId;
    std::string byName;
    if (notice.by.kind == SharedVehicleReference::Kind::Player)
    {
        byName = session.GetPlayerName(static_cast<PlayerId>(notice.by.id));
    }
    else if (notice.by.kind == SharedVehicleReference::Kind::World)
    {
        const int objectId = worldVehiclesManager.FindSharedVehicle(notice.by, session.GetLocalPlayerId(), vehiclesManager);
        if (const EngineVehicle* const vehicle = EngineVehicle::Find(objectId))
        {
            byName = vehicle->GetShownName();
        }
    }
    if (!byName.empty())
    {
        arguments.push_back(byName);
        textId += "By";
    }
    for (std::string& argument : arguments)
    {
        if (argument.empty())
        {
            argument = "?";
        }
    }
    arguments.resize(2);  // a notice names a player and, at most, what did it
    const std::string text = EngineTexts::Format(textId, {arguments[0], arguments[1]});
    Log::Write("chat notice: {}", text);
    if (levelPlayed)
    {
        ChatWindow::ShowNotice(text);
    }
}

// Its first name is the player it comes from, in the caravan's colour as that player's truck name is (caravan-color;
// none: the notice's own colour).
void GameMode::ShowPrivateNotice(const SceneNotice& notice)
{
    std::vector<std::string> arguments = notice.names;
    arguments.resize(2);
    if (configuration.caravanColor != 0 && !arguments[0].empty())
    {
        arguments[0] = ChatWindow::ColourName(arguments[0], configuration.caravanColor);
    }
    const std::string text = EngineTexts::Format(notice.textId, {arguments[0], arguments[1]});
    Log::Write("private notice: {}", text);
    if (levelPlayed)
    {
        ChatWindow::ShowNotice(text);
    }
}

void GameMode::SetSyncInspector(bool enabled)
{
    syncInspector = enabled ? MakeSyncInspector() : nullptr;
    sceneManager.GetPartDamage().SetSyncInspector(syncInspector);
    sceneManager.GetDebris().SetSyncInspector(syncInspector);
    sceneManager.GetShops().SetSyncInspector(syncInspector);
    sceneManager.GetStorages().SetSyncInspector(syncInspector);
    inventoryManager.SetSyncInspector(syncInspector);
    townDealsManager.SetSyncInspector(syncInspector);
    session.SetDroppedMessageHandler(syncInspector ? std::function<void(const std::string&, const std::string&)>(
                                                         [inspector = syncInspector](const std::string& sender, const std::string& failure)
                                                         { inspector->ReportDesync(DesyncReport::MessageDropped(sender, failure)); })
                                                   : nullptr);
    OnSyncInspectorSet();
}
