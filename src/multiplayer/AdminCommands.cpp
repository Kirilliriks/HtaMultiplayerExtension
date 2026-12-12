// AdminCommands.cpp

#include "multiplayer/AdminCommands.h"

#include "logging/Log.h"
#include "multiplayer/TriggerZones.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"
#include "lua/LuaGame.h"

#include <algorithm>
#include <cmath>
#include <numbers>
#include <format>
#include <limits>
#include <string>

namespace
{
    constexpr float PlaceBehindDistance = 12.0f;  // m
    constexpr float PlaceHeightAbove = 1.0f;      // m: it is put on the ground from there
    constexpr float TruckPlaceRadius = TriggerZones::TruckRadius;  // m: FindFreeTruckPlace's probe
    // where FindFreeTruckPlace looks when the game's free place is in a trigger's location: rings of probes around
    // the point, metres from it (the game's check moves each probe off what stands there)
    constexpr float SearchDistances[] = {10.0f, 20.0f, 35.0f, 50.0f};
    constexpr int SearchDirections = 8;

    const char* DescribeAction(NetworkProtocol::AdminAction action)
    {
        switch (action)
        {
        case NetworkProtocol::AdminAction::Teleport: return "teleport";
        case NetworkProtocol::AdminAction::Repair: return "repair";
        case NetworkProtocol::AdminAction::SetMoney: return "set money";
        case NetworkProtocol::AdminAction::SpawnBot: return "spawn bot";
        case NetworkProtocol::AdminAction::RemoveAllBots: return "remove all bots";
        case NetworkProtocol::AdminAction::RemoveBot: return "remove bot";
        case NetworkProtocol::AdminAction::SetBotBehaviour: return "set bot behaviour";
        case NetworkProtocol::AdminAction::SetHealth: return "set health";
        case NetworkProtocol::AdminAction::SetFuel: return "set fuel";
        case NetworkProtocol::AdminAction::Refuel: return "refuel";
        case NetworkProtocol::AdminAction::RestockAmmo: return "restock ammo";
        case NetworkProtocol::AdminAction::SetSide: return "set side";
        case NetworkProtocol::AdminAction::ResetInfectionZones: return "clear the infection zones' timers";
        case NetworkProtocol::AdminAction::SetInvincible: return "set invincible";
        case NetworkProtocol::AdminAction::SetNoCollision: return "set no collision";
        case NetworkProtocol::AdminAction::CaravanTeleport: return "caravan teleport";
        case NetworkProtocol::AdminAction::Kick: return "kick";
        case NetworkProtocol::AdminAction::Ban: return "ban";
        }
        return "?";
    }

    std::string DescribeAdmin(const NetworkProtocol::AdminCommand& command, const Session& session)
    {
        return std::format("admin {} ('{}')", command.adminPlayerId, session.GetPlayerName(command.adminPlayerId));
    }

    void ResetInfectionZones(const std::string& from)
    {
        int zones = 0;
        for (const int objectId : EngineObject::GetAllIds())
        {
            EngineInfectionZone* const zone = EngineInfectionZone::Find(objectId);
            if (zone == nullptr)
            {
                continue;
            }
            const std::optional<float> wait = zone->GetSpawnWait();
            const std::optional<float> timer = zone->GetSpawnTimer();
            if (!wait || !timer || !zone->SetSpawnTimer(*wait))
            {
                Log::Write("{}: infection zone {} '{}': its timer is not known in this game build", from, objectId,
                           zone->GetName());
                continue;
            }
            Log::Write("{}: infection zone {} '{}': timer {:.1f} s set to its wait {:.1f} s", from, objectId, zone->GetName(),
                       *timer, *wait);
            ++zones;
        }
        Log::Write("{}: clear the infection zones' timers: {} zone(s); each sends its gang when a truck is inside, its gang "
                   "has no vehicles and the hostile strength near the truck is low",
                   from, zones);
    }

    std::string DescribeTarget(const SharedVehicleReference& target)
    {
        switch (target.kind)
        {
        case SharedVehicleReference::Kind::Player: return std::format("player {}'s truck", target.id);
        case SharedVehicleReference::Kind::World: return std::format("world vehicle {}", target.id);
        case SharedVehicleReference::Kind::None: break;
        }
        return "nothing";
    }
}

void AdminCommands::ResetInfectionZones(const NetworkProtocol::AdminCommand& command, const Session& session)
{
    ::ResetInfectionZones(DescribeAdmin(command, session));
}

void AdminCommands::Run(const NetworkProtocol::AdminCommand& command, const Session& session,
                        const VehiclesManager& players, WorldVehiclesManager& worldVehicles)
{
    if (command.action == NetworkProtocol::AdminAction::ResetInfectionZones)
    {
        return;  // the zones are the server's: ResetInfectionZones
    }
    const std::string from = DescribeAdmin(command, session);
    const PlayerId targetPlayerId = command.GetTargetPlayerId();
    bool done = false;
    if (command.action == NetworkProtocol::AdminAction::SetMoney)
    {
        done = targetPlayerId == session.GetLocalPlayerId() &&
               LuaGame::SetPlayerMoney(command.GetMoney());
    }
    else if (targetPlayerId != NetworkProtocol::UnassignedPlayerId && session.IsPlayerDestroyed(targetPlayerId) &&
             command.action != NetworkProtocol::AdminAction::SetSide)
    {
        // a wreck stays one
    }
    else if (const int objectId = worldVehicles.FindSharedVehicle(command.target, session.GetLocalPlayerId(), players);
             objectId >= 0)
    {
        done = RunOnVehicle(command, WrappedVehicle(LuaGame::GetVehicleById(objectId)));
        if (done && command.action == NetworkProtocol::AdminAction::SetSide &&
            command.target.kind == SharedVehicleReference::Kind::World)
        {
            worldVehicles.NoteBelong(command.target.id, command.belong);
        }
    }
    Log::Write("{}: {} of {} ({:.1f}, {:.1f}, {:.1f}; {:.0f}; belong {}){}", from, DescribeAction(command.action),
               DescribeTarget(command.target), command.position.x, command.position.y, command.position.z,
               command.amount, command.belong, done ? "" : " NOT done");
}

bool AdminCommands::RunOnVehicle(const NetworkProtocol::AdminCommand& command, const WrappedVehicle& vehicle)
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    float health = 0.0f;
    if (engineVehicle == nullptr || !vehicle.GetHealth(health))
    {
        return false;
    }
    const bool living = health > 0.0f;
    switch (command.action)
    {
    case NetworkProtocol::AdminAction::Teleport:
        return living && Teleport(vehicle, command.position);
    case NetworkProtocol::AdminAction::Repair:
        return living && Repair(vehicle);
    case NetworkProtocol::AdminAction::SetHealth:
        return living && SetHealth(vehicle, command.amount);
    case NetworkProtocol::AdminAction::SetFuel:
        if (!living || !engineVehicle->GetFuel())
        {
            return false;
        }
        engineVehicle->SetFuel(std::max(command.amount, 0.0f));  // not above its maximum
        return true;
    case NetworkProtocol::AdminAction::Refuel:
        if (!living || !engineVehicle->GetFuel())
        {
            return false;
        }
        engineVehicle->SetFuel(std::numeric_limits<float>::max());  // its maximum
        return true;
    case NetworkProtocol::AdminAction::RestockAmmo:
        return living && RestockAmmo(vehicle);
    case NetworkProtocol::AdminAction::SetSide:
        return vehicle.SetBelong(command.belong);
    default:
        return false;  // not a vehicle's
    }
}

std::optional<Vector3> AdminCommands::FindPlaceNear(const WrappedVehicle& vehicle)
{
    return FindPlaceAhead(vehicle, -PlaceBehindDistance);
}

std::optional<Vector3> AdminCommands::FindPlaceAhead(const WrappedVehicle& vehicle, float distance)
{
    Vector3 position;
    Vector3 forward;
    if (!vehicle.GetPosition(position) || !vehicle.GetDirection(forward))
    {
        return std::nullopt;
    }
    forward.y = 0.0f;  // y is up
    const float length = forward.Length();
    forward = length > 0.01f ? forward * (1.0f / length) : Vector3(0.0f, 0.0f, 1.0f);
    return position + forward * distance + Vector3(0.0f, PlaceHeightAbove, 0.0f);
}

bool AdminCommands::IsTruckPlaceTakenBy(const Vector3& truckPosition, int objectId)
{
    return EnginePhysicObject::IsInModelBox(objectId, truckPosition, TruckPlaceRadius);
}

std::optional<Vector3> AdminCommands::FindFreeTruckPlace(const Vector3& near, int truckObjectId)
{
    const TriggerZones zones = TriggerZones::FindReadyToFire(truckObjectId);
    // the probe's centre a radius above the place: it does not count the ground
    const auto findAt = [&zones, &near](const Vector3& probe) -> std::optional<Vector3>
    {
        Vector3 free;
        if (!EnginePhysicObject::FindFreePlace(probe + Vector3(0.0f, PlaceHeightAbove + TruckPlaceRadius, 0.0f),
                                               TruckPlaceRadius, free))
        {
            return std::nullopt;
        }
        free.y = near.y + PlaceHeightAbove;
        return zones.Contains(free) ? std::nullopt : std::optional<Vector3>(free);
    };
    if (const std::optional<Vector3> free = findAt(near))
    {
        return free;
    }
    for (const float distance : SearchDistances)
    {
        for (int direction = 0; direction < SearchDirections; ++direction)
        {
            const float angle = 2.0f * std::numbers::pi_v<float> * static_cast<float>(direction) / SearchDirections;
            if (const std::optional<Vector3> free = findAt(near + Vector3(std::cos(angle) * distance, 0.0f, std::sin(angle) * distance)))
            {
                Log::Write("free place: the nearest one to ({:.1f}, {:.1f}, {:.1f}) is taken or in a trigger's location; "
                           "({:.1f}, {:.1f}, {:.1f}) is used", near.x, near.y, near.z, free->x, free->y, free->z);
                return free;
            }
        }
    }
    Log::Write("free place: none near ({:.1f}, {:.1f}, {:.1f}) outside the triggers' locations", near.x, near.y, near.z);
    return std::nullopt;
}

bool AdminCommands::Teleport(const WrappedVehicle& vehicle, const Vector3& position)
{
    vehicle.SetLinearVelocity(Vector3());
    vehicle.SetAngularVelocity(Vector3());
    return vehicle.SetPositionOnGround(position);
}

// Repaired as a town's shop repairs a truck it takes: its health to the maximum, then every part's.
bool AdminCommands::Repair(const WrappedVehicle& vehicle)
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    return engineVehicle != nullptr && engineVehicle->RestoreAsSold();
}

// 0 or below destroys it (as a hit would); otherwise not above its maximum.
bool AdminCommands::SetHealth(const WrappedVehicle& vehicle, float health)
{
    if (health <= 0.0f)
    {
        Log::Write("admin: vehicle {} destroyed (damage source {})", vehicle.GetObjectId(), vehicle.Destroy(-1));
        return true;
    }
    const std::optional<float> maximumHealth = vehicle.GetEngineVehicle()->GetMaxHealth();
    return vehicle.SetHealth(maximumHealth ? std::min(health, *maximumHealth) : health);
}

// Every gun loaded as a town's shop loads a gun it takes: a full charge, a full gun's pool.
bool AdminCommands::RestockAmmo(const WrappedVehicle& vehicle)
{
    bool restocked = true;
    for (EngineGun* const gun : vehicle.GetWeapons())
    {
        restocked = gun->RestoreAsSold() && restocked;
    }
    return restocked;
}
