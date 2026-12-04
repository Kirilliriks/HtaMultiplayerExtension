// ServerWorldVehiclesManager.cpp

#include "server/ServerWorldVehiclesManager.h"

#include "listeners/WorldVehiclesListener.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "lua/LuaGame.h"
#include "objects/EngineClass.h"
#include "objects/EngineGame.h"

#include <cmath>
#include <format>
#include <limits>
#include <utility>
#include <string>
#include <vector>

namespace
{
    bool IsFinite(const Vector3& vector)
    {
        return std::isfinite(vector.x) && std::isfinite(vector.y) && std::isfinite(vector.z);
    }

    // What a receiving game's decoder refuses in a world vehicle's state (NetworkProtocol ReadWorldVehicle): it drops
    // the whole datagram, and every vehicle sent in it with this one. Speeds the game reads as no finite number go as
    // 0, as speeds the game cannot tell (WrappedVehicle::ReadSnapshot); a place or rotation that is no finite number,
    // or a death kind out of range, leaves the vehicle out of this send.
    struct SendCheck
    {
        std::string zeroed;   // the speeds sent as 0
        std::string refused;  // why it is not sent
    };

    SendCheck MakeSendable(WorldVehicleSnapshot& snapshot)
    {
        SendCheck check;
        VehicleSnapshot& vehicle = snapshot.vehicle;
        if (!IsFinite(vehicle.linearVelocity) || !IsFinite(vehicle.angularVelocity))
        {
            check.zeroed = std::format("velocity ({}, {}, {}), turning ({}, {}, {})", vehicle.linearVelocity.x,
                                       vehicle.linearVelocity.y, vehicle.linearVelocity.z, vehicle.angularVelocity.x,
                                       vehicle.angularVelocity.y, vehicle.angularVelocity.z);
            vehicle.linearVelocity = Vector3();
            vehicle.angularVelocity = Vector3();
        }
        if (!IsFinite(vehicle.position) || !std::isfinite(vehicle.rotation.x) || !std::isfinite(vehicle.rotation.y) ||
            !std::isfinite(vehicle.rotation.z) || !std::isfinite(vehicle.rotation.w))
        {
            check.refused = std::format("position ({}, {}, {}), rotation ({}, {}, {}, {})", vehicle.position.x,
                                        vehicle.position.y, vehicle.position.z, vehicle.rotation.x, vehicle.rotation.y,
                                        vehicle.rotation.z, vehicle.rotation.w);
        }
        else if (snapshot.deathKind > NetworkProtocol::MaximumDeathKind)
        {
            check.refused = std::format("death kind {}, at most {}", snapshot.deathKind, NetworkProtocol::MaximumDeathKind);
        }
        return check;
    }

    // The game's vehicle generator makes candidates for a gang, reads their strength and removes the ones
    // it rejects at once, never placed: they stand at the one place a new object has until the deletion
    // pass at the frame's end, and no physics step of this game meets them. A client's copies of them
    // would be real trucks inside each other. One a client knows goes on: its last state tells of its death.
    bool IsRemovedUnsent(const WrappedWorldVehicle& vehicle, bool sent)
    {
        const EngineVehicle* const engineVehicle = sent ? nullptr : vehicle.GetEngineVehicle();
        return engineVehicle != nullptr && engineVehicle->IsRemoved();
    }

    constexpr double SendIntervalSeconds = 0.1;        // world vehicle states 10 times a second
    // world vehicle states 10 times a second
    constexpr double GunTargetMaximumAgeSeconds = 0.5; // older: the AI stopped aiming that gun
    constexpr std::size_t MaximumAppearancesPerTick = 4;  // vehicles whose appearance is read a tick

    // Its team's name and prototype; empty when it has none (or it cannot be read).
    VehicleTeam ReadTeam(const WrappedVehicle& vehicle)
    {
        VehicleTeam description;
        const WrappedTeam team = vehicle.GetTeam();
        if (!team.IsValid() || !team.ReadDescription(description))
        {
            return VehicleTeam();
        }
        return description;
    }
}

void ServerWorldVehiclesManager::ForgetAll()
{
    WorldVehiclesManager::ForgetAll();
    gunTargets.clear();
}

std::set<int> ServerWorldVehiclesManager::GetBelongs() const
{
    std::set<int> belongs;
    for (const auto& [objectId, serverVehicle] : serverVehicles)
    {
        belongs.insert(serverVehicle.belong);
    }
    return belongs;
}

// The session sends it the appearances known (QueueAppearances); the others are read soon.
void ServerWorldVehiclesManager::OnClientJoined()
{
    std::size_t knownAppearances = 0;
    for (auto& [objectId, serverVehicle] : serverVehicles)
    {
        if (serverVehicle.hasAppearance)
        {
            ++knownAppearances;
        }
        else
        {
            serverVehicle.appearanceDue = true;
        }
    }
    nextSendTime = 0.0;
    Log::Write("a client joined: sending {} world vehicle(s) ({} appearance(s) known)", serverVehicles.size(),
               knownAppearances);
}

void ServerWorldVehiclesManager::UpdateRole(const WorldVehiclesListener::Events& events,
                                      const std::set<int>& changedAppearances, const VehiclesManager& players, double now)
{
    for (const int objectId : events.removed)
    {
        const auto serverVehicle = serverVehicles.find(objectId);
        if (serverVehicle == serverVehicles.end())
        {
            continue;
        }
        if (serverVehicle->second.sent)
        {
            // a death that deletes the vehicle at once: no state of it dead was sent, its death goes first
            if (const auto death = events.deaths.find(objectId); death != events.deaths.end() && !serverVehicle->second.deathSent)
            {
                serverSession.SendWorldVehicleDestroyed(objectId, ShareVehicle(death->second.damageSourceObjectId, players),
                                                  death->second.kind);
                Log::Write("world vehicle {}: died here and was deleted with it (death kind {})", objectId, death->second.kind);
            }
            serverSession.SendWorldVehicleRemoved(objectId);
        }
        serverVehicles.erase(serverVehicle);
    }
    for (const auto& [gunObjectId, point] : WorldVehiclesListener::TakeGunTargets())
    {
        gunTargets[gunObjectId] = {point, now};
    }
    std::erase_if(gunTargets, [now](const auto& gunTarget)
                  { return now - gunTarget.second.time > GunTargetMaximumAgeSeconds; });

    // The game's own player truck is no world vehicle: the host is no player and hides it (CoopMode::HideLevelTruck),
    // the clients never get it, so nothing of it (its damage, its hits, a hit by it) is named to them. What a saved
    // game left on it (the host-role player's truck as a save writes it) stays the save's.
    const int levelTruckId = EngineGame::GetOwnPlayerVehicleId();
    for (const int createdObjectId : events.created)
    {
        if (createdObjectId == levelTruckId)
        {
            continue;
        }
        ServerVehicle serverVehicle;
        serverVehicle.vehicle = WrappedWorldVehicle(LuaGame::GetVehicleById(createdObjectId));
        serverVehicle.vehicle.GetName(serverVehicle.objectName);
        serverVehicle.vehicle.GetBelong(serverVehicle.belong);
        serverVehicle.team = ReadTeam(serverVehicle.vehicle);
        std::string prototypeName;
        Vector3 position;
        const bool placed = serverVehicle.vehicle.GetPosition(position);
        Log::Write("world vehicle {} '{}': spawned here ({}, side {}, team '{}'){}", createdObjectId, serverVehicle.objectName,
                   serverVehicle.vehicle.GetPrototypeName(prototypeName) ? prototypeName : std::string("prototype unknown"),
                   serverVehicle.belong, serverVehicle.team.name,
                   placed ? std::format(" at ({:.1f}, {:.1f}, {:.1f})", position.x, position.y, position.z) : std::string());
        serverVehicles.emplace(createdObjectId, std::move(serverVehicle));
    }

    if (!session.IsConnected())
    {
        return;
    }
    // a script moved it to another team (its state carries the team)
    for (const int objectId : events.reparented)
    {
        if (const auto serverVehicle = serverVehicles.find(objectId); serverVehicle != serverVehicles.end())
        {
            serverVehicle->second.team = ReadTeam(serverVehicle->second.vehicle);
        }
    }
    SendAppearances(changedAppearances);
    if (now < nextSendTime)
    {
        return;
    }
    nextSendTime = now + SendIntervalSeconds;

    const int ownTruckId = GetOwnTruckId();
    std::vector<WorldVehicleSnapshot> snapshots;
    snapshots.reserve(serverVehicles.size());
    for (auto& [objectId, serverVehicle] : serverVehicles)
    {
        if (IsPlayersTruck(serverVehicle.vehicle, ownTruckId))
        {
            continue;
        }
        if (IsRemovedUnsent(serverVehicle.vehicle, serverVehicle.sent))
        {
            if (!std::exchange(serverVehicle.notReadyLogged, true))
            {
                Log::Write("world vehicle {}: not sent: this game removed it first", objectId);
            }
            continue;
        }
        WorldVehicleSnapshot snapshot;
        std::string failure;
        if (!serverVehicle.vehicle.ReadSnapshot(snapshot.vehicle, failure))
        {
            if (!std::exchange(serverVehicle.notReadyLogged, true))
            {
                Log::Write("world vehicle {}: not sent: {}", objectId, failure);
            }
            continue;
        }
        // A vehicle read before it has its chassis reads as health 0. A client takes a vehicle first heard of as
        // dead for a wreck and keeps it dead whatever comes later: no copy, though it fights on here. A wreck (its
        // death came; a saved game's wreck loads with its dead flag) is one: its state goes, and a client knows it is
        // dead (it makes no copy of it, as of any vehicle first heard of dead).
        const EngineVehicle* const engineVehicle = serverVehicle.vehicle.GetEngineVehicle();
        if (!serverVehicle.sent && snapshot.vehicle.health <= 0.0f && (engineVehicle == nullptr || !engineVehicle->IsDead()))
        {
            if (!std::exchange(serverVehicle.notReadyLogged, true))
            {
                Log::Write("world vehicle {}: not sent yet: it reads as health 0 before its first state", objectId);
            }
            continue;
        }
        snapshot.objectId = objectId;
        snapshot.objectName = serverVehicle.objectName;
        snapshot.belong = serverVehicle.belong;
        snapshot.team = serverVehicle.team;
        if (engineVehicle != nullptr)
        {
            snapshot.lastDamageSource = ShareVehicle(engineVehicle->GetLastDamageSource(), players);
            snapshot.deathKind = static_cast<std::uint8_t>(engineVehicle->GetDeathKind());
            ReadAimPoint(*engineVehicle, snapshot.vehicle);
        }
        const SendCheck check = MakeSendable(snapshot);
        if (detailedLogs && (!check.zeroed.empty() || !check.refused.empty()) && !std::exchange(serverVehicle.unsendableLogged, true))
        {
            Log::Write("world vehicle {}: its state as read would be refused by the players' games: {}{}{}", objectId,
                       check.zeroed.empty() ? "" : check.zeroed + " sent as 0",
                       !check.zeroed.empty() && !check.refused.empty() ? "; " : "",
                       check.refused.empty() ? "" : "not sent: " + check.refused);
        }
        if (!check.refused.empty())
        {
            continue;
        }
        // The clients make their copy from its spawn (reliable), with its look read now (a live vehicle's always reads;
        // later changes go as Appearances).
        if (!serverVehicle.sent)
        {
            if (!serverVehicle.vehicle.ReadAppearance(serverVehicle.appearance))
            {
                if (!std::exchange(serverVehicle.notReadyLogged, true))
                {
                    Log::Write("world vehicle {}: not spawned: its look cannot be read (the vehicle is gone?)", objectId);
                }
                continue;
            }
            serverVehicle.hasAppearance = true;
            serverVehicle.appearanceDue = false;
            serverSession.SendWorldVehicleSpawn(snapshot, serverVehicle.appearance);
            Log::Write("world vehicle {} '{}': spawn sent to the players ({}, skin {}, {} part(s), health {:.0f}, at ({:.1f}, "
                       "{:.1f}, {:.1f}))",
                       objectId, snapshot.objectName, snapshot.vehicle.prototypeName, serverVehicle.appearance.skin,
                       serverVehicle.appearance.parts.size(), snapshot.vehicle.health, snapshot.vehicle.position.x,
                       snapshot.vehicle.position.y, snapshot.vehicle.position.z);
            serverVehicle.sent = true;
        }
        if (snapshot.vehicle.health <= 0.0f && !serverVehicle.deathSent)
        {
            serverSession.SendWorldVehicleDestroyed(objectId, snapshot.lastDamageSource, snapshot.deathKind);
            Log::Write("world vehicle {}: died here (death kind {})", objectId, snapshot.deathKind);
            serverVehicle.deathSent = true;
        }
        // a wreck near a player's truck as the game's lifetime ends stays a few seconds more, checked again then (the
        // game removes it once its time after death is above the lifetime)
        if (EngineVehicle* const wreck = serverVehicle.deathSent && wreckKeep ? serverVehicle.vehicle.GetEngineVehicle() : nullptr;
            wreck != nullptr && wreckKeep(snapshot.vehicle.position))
        {
            constexpr float KeepSeconds = 3.0f;
            const float lifetime = EngineGame::GetWreckLifetime();
            if (lifetime > KeepSeconds && wreck->GetTimeAfterDeath() > lifetime - KeepSeconds + 1.0f)
            {
                wreck->SetTimeAfterDeath(lifetime - KeepSeconds);
            }
        }
        snapshots.push_back(std::move(snapshot));
    }
    serverSession.SendWorldVehicles(snapshots);
}

// Where the AI aimed the vehicle's guns last (the most recent gun), unless that is too long ago.
void ServerWorldVehiclesManager::ReadAimPoint(const EngineVehicle& engineVehicle, VehicleSnapshot& snapshot) const
{
    double latestTime = -1.0;
    for (const EngineGun* gun : engineVehicle.GetGuns())
    {
        const auto gunTarget = gunTargets.find(gun->GetId());
        if (gunTarget != gunTargets.end() && gunTarget->second.time > latestTime)
        {
            latestTime = gunTarget->second.time;
            snapshot.aimPoint = gunTarget->second.point;
            snapshot.hasAimPoint = true;
        }
    }
}

// A few vehicles a tick: a vehicle's appearance soon after it appeared and when it changed
// (VehicleAppearanceEvent: a part on or off, the skin), not on a timer; the session sends one only
// when it changed (and to a client that joins), again until acknowledged.
void ServerWorldVehiclesManager::SendAppearances(const std::set<int>& changedAppearances)
{
    for (const int objectId : changedAppearances)
    {
        if (const auto serverVehicle = serverVehicles.find(objectId); serverVehicle != serverVehicles.end())
        {
            serverVehicle->second.appearanceDue = true;
        }
    }
    const int ownTruckId = GetOwnTruckId();
    std::size_t read = 0;
    for (auto& [objectId, serverVehicle] : serverVehicles)
    {
        if (read == MaximumAppearancesPerTick)
        {
            break;
        }
        if (IsPlayersTruck(serverVehicle.vehicle, ownTruckId) || IsRemovedUnsent(serverVehicle.vehicle, serverVehicle.sent))
        {
            continue;
        }
        if (!serverVehicle.appearanceDue)
        {
            continue;
        }
        if (serverVehicle.vehicle.ReadAppearance(serverVehicle.appearance))  // (not yet readable: next tick)
        {
            serverVehicle.appearanceDue = false;
            serverVehicle.hasAppearance = true;
            if (serverVehicle.sent)
            {
                serverSession.SendWorldVehicleAppearance(objectId, serverVehicle.appearance);  // (before: its spawn carries it)
            }
        }
        ++read;
    }
}

std::vector<int> ServerWorldVehiclesManager::GetServerVehicleIds() const
{
    std::vector<int> ids;
    ids.reserve(serverVehicles.size());
    for (const auto& [objectId, vehicle] : serverVehicles)
    {
        ids.push_back(objectId);
    }
    return ids;
}

void ServerWorldVehiclesManager::NoteBelong(int objectId, int belong)
{
    if (const auto serverVehicle = serverVehicles.find(objectId); serverVehicle != serverVehicles.end())
    {
        serverVehicle->second.belong = belong;
    }
}
