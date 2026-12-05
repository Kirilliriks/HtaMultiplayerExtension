// ClientWorldVehiclesManager.cpp

#include "client/ClientWorldVehiclesManager.h"

#include "listeners/WorldVehiclesListener.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "lua/LuaGame.h"
#include "objects/EngineClass.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <utility>
#include <string>
#include <vector>

namespace
{
    constexpr double AppearanceRemovalWaitSeconds = 0.5;  // the news of a death comes within this
    constexpr double StaleStateSeconds = 3.0;          // no news for this long: the copy is not driven
    // its last state read this long ago on the host (no news, or this game reading states held up
    // while it did not update): the copy stops in place, the first current state takes it to its
    // place, not through the old ones (VehiclesManager's players' trucks the same)
    constexpr double SilentStateSeconds = 0.3;
    constexpr double ClientOnlyGraceSeconds = 5.0;     // then a vehicle the host does not have is removed
    constexpr double DeletedHereWaitSeconds = 5.0;     // a copy this game deleted: no new one meanwhile
    constexpr double DyingRemovalSeconds = 3.0;        // a destroyed copy's losses get this long before its removal
    constexpr int MaximumFailedUpdates = 20;           // updates in a row a copy fails: it is taken over again
}

void ClientWorldVehiclesManager::ForgetAll()
{
    WorldVehiclesManager::ForgetAll();
    dyingRemovals.clear();
    // this game's own vehicles follow the engine's removed events; only the copies (deleted by the game without an
    // event for them) are dropped
    copies.clear();
    copyObjectIds.clear();
    copyTeams.clear();
    deletedHere.clear();
}

std::set<int> ClientWorldVehiclesManager::GetBelongs() const
{
    std::set<int> belongs;
    for (const auto& [serverObjectId, worldVehicle] : clientSession.GetWorldVehicles())
    {
        belongs.insert(worldVehicle.snapshot.belong);
    }
    return belongs;
}

int ClientWorldVehiclesManager::FindWorldObjectId(int serverObjectId) const
{
    const auto copy = copies.find(serverObjectId);
    return copy != copies.end() ? copy->second.vehicle.GetObjectId() : -1;
}

void ClientWorldVehiclesManager::UpdateRole(const WorldVehiclesListener::Events& events,
                                            [[maybe_unused]] const std::set<int>& changedAppearances,
                                            const VehiclesManager& players, double now)
{
    awaitedScriptVehicles = awaitedScriptVehiclesFunction ? awaitedScriptVehiclesFunction() : std::set<std::string>();
    WorldVehiclesListener::TakeGunTargets();  // only the host sends its vehicles' aim
    // this game's own world vehicles (the copies are created as the mod's own: not reported)
    for (const int objectId : events.removed)
    {
        clientOnlyVehicles.erase(objectId);
    }
    for (const int createdObjectId : events.created)
    {
        clientOnlyVehicles.emplace(createdObjectId, now);
    }

    for (const WorldVehiclesListener::BlockedVehicle& blocked : events.blocked)
    {
        Log::Write("vehicle '{}' (prototype {}, side {}) not created: world vehicles come from the host",
                   blocked.objectName, blocked.prototypeId, blocked.belong);
    }
    if (events.skippedWandererSpawns > 0)
    {
        Log::Write("{} caravan / vagabond spawn(s) skipped: world vehicles come from the host", events.skippedWandererSpawns);
    }
    if (events.skippedSettlementSpawns > 0)
    {
        Log::Write("{} settlement truck spawn(s) skipped: world vehicles come from the host", events.skippedSettlementSpawns);
    }

    // while connected, this game creates no world vehicles of its own
    WorldVehiclesListener::BlockVehicleCreation(session.IsConnected(), EngineGame::PlayerBelong);
    if (!session.IsConnected())
    {
        connectedSince = -1.0;
        WorldVehiclesListener::SetExistingScriptVehicles({});
        return;
    }
    if (connectedSince < 0.0)
    {
        connectedSince = now;
    }

    for (const RemovedWorldVehicle& removed : clientSession.TakeRemovedWorldVehicles())
    {
        deletedHere.erase(removed.objectId);
        const auto copy = copies.find(removed.objectId);
        // its death and its removal came together (a death that deleted the host's vehicle): the copy dies first
        if (removed.death && copy != copies.end() && !copy->second.destroyed && copy->second.vehicle.Exists())
        {
            DestroyCopy(removed.objectId, copy->second, *removed.death, players, now);
        }
        // a destroyed copy goes once the host's losses are on it (its chassis, the wreck's hull, waits for the game's
        // update that killed it)
        if (copy != copies.end() && copy->second.destroyed && lossesWait && lossesWait(copy->second.vehicle.GetObjectId()))
        {
            dyingRemovals.emplace(removed.objectId, now);
            continue;
        }
        RemoveCopy(removed.objectId, "removed by the host");
    }
    for (auto dying = dyingRemovals.begin(); dying != dyingRemovals.end();)
    {
        const auto copy = copies.find(dying->first);
        if (copy != copies.end() && copy->second.vehicle.Exists() && now - dying->second < DyingRemovalSeconds &&
            lossesWait && lossesWait(copy->second.vehicle.GetObjectId()))
        {
            ++dying;
            continue;
        }
        RemoveCopy(dying->first, "removed by the host, after its losses");
        dying = dyingRemovals.erase(dying);
    }
    std::erase_if(deletedHere, [now](const auto& deleted) { return now - deleted.second > DeletedHereWaitSeconds; });
    VehiclePuppetController::Settings driveSettings = settings;
    driveSettings.leadSeconds = session.GetStateLeadSeconds(session.GetLocalPlayerId());
    for (const auto& [serverObjectId, remote] : clientSession.GetWorldVehicles())
    {
        const double stateAge = now - remote.stateTime;
        if (now - remote.lastStateTime > StaleStateSeconds)
        {
            continue;
        }
        auto copy = copies.find(serverObjectId);
        if (copy != copies.end() && !copy->second.vehicle.Exists())
        {
            // this game deleted it (the host's scene script run here removed it): the host
            // removes its own in a moment
            ForgetCopy(copy, "deleted by this game (a scene script removed it)");
            deletedHere[serverObjectId] = now;
            continue;
        }
        if (copy == copies.end() && deletedHere.contains(serverObjectId))
        {
            continue;
        }
        if (copy == copies.end() && !remote.spawned)
        {
            continue;  // its spawn (reliable) is on its way: states alone make no copy
        }
        if (copy == copies.end() && remote.snapshot.vehicle.health <= 0.0f)
        {
            continue;  // a wreck: no copy
        }
        if (copy == copies.end() &&
            awaitedScriptVehicles.contains(remote.snapshot.objectName))
        {
            continue;  // this game's run of the host's script creates it in a moment
        }
        if (copy != copies.end() && copy->second.destroyed)
        {
            FollowWreck(copy->second, remote, now);  // removed when the host removes its own
            continue;
        }
        if (copy != copies.end() &&
            copy->second.GetController().GetRequestedPrototypeName() != remote.snapshot.vehicle.prototypeName)
        {
            RemoveCopy(serverObjectId, "the host's vehicle changed");
            copy = copies.end();
        }
        if (copy == copies.end())
        {
            bool adopted = false;
            const WrappedTeam team = ObtainCopyTeam(remote.snapshot);
            std::optional<WrappedWorldVehicle> vehicle =
                WrappedWorldVehicle::ObtainPuppet(remote.snapshot, copyObjectIds, team, adopted);
            const bool inCopyTeam = vehicle && !adopted && team.IsValid();
            if (inCopyTeam)
            {
                copyTeams[remote.snapshot.team.objectId].members.insert(serverObjectId);
            }
            else
            {
                ReleaseCopyTeam(remote.snapshot.team.objectId, serverObjectId);  // not used after all
            }
            if (!vehicle)
            {
                continue;
            }
            copyObjectIds.insert(vehicle->GetObjectId());
            clientOnlyVehicles.erase(vehicle->GetObjectId());
            const std::int32_t teamId = inCopyTeam ? remote.snapshot.team.objectId : -1;
            copy = copies.emplace(serverObjectId, Copy{std::move(*vehicle), 0, 0, false, adopted, teamId,
                                                     remote.snapshot.objectName}).first;
        }

        Copy& current = copy->second;
        VehiclePuppetController& controller = current.GetController();
        // a dying one's parts come off by the host's losses (DebrisManager): its appearance then
        // lacks them already, and a part taken off by it could not come off by the loss. The news
        // of its death can come after that appearance: one that takes a part off an existing
        // copy waits a moment for it (the copy's first appearance does not: it has no losses)
        if (remote.appearanceVersion != current.appliedAppearanceVersion && remote.snapshot.vehicle.health > 0.0f)
        {
            bool wait = false;
            if (current.appliedAppearanceVersion != 0 && controller.RemovesPart(remote.appearance))
            {
                if (current.removalVersion != remote.appearanceVersion)
                {
                    current.removalVersion = remote.appearanceVersion;
                    current.removalTime = now;
                }
                wait = now - current.removalTime < AppearanceRemovalWaitSeconds;
            }
            if (!wait)
            {
                controller.ApplyAppearance(remote.appearance);
                current.appliedAppearanceVersion = remote.appearanceVersion;
            }
        }
        if (remote.snapshot.vehicle.health <= 0.0f)
        {
            DestroyCopy(serverObjectId, current, remote.snapshot, players, now);
            current.wreck.emplace(current.vehicle.GetObjectId(), std::format("wreck of '{}'", current.objectName));
            FollowWreck(current, remote, now);
            continue;
        }
        // the host's own health rose since its last state: shown at once
        float healed = 0.0f;
        if (current.serverHealth < 0.0f || remote.serverStateTime != current.serverStateTime)
        {
            if (current.serverHealth >= 0.0f && remote.snapshot.vehicle.health > current.serverHealth)
            {
                healed = remote.snapshot.vehicle.health - current.serverHealth;
            }
            current.serverHealth = remote.snapshot.vehicle.health;
            current.serverStateTime = remote.serverStateTime;
        }
        controller.FollowHealth(adjustHealth ? adjustHealth(serverObjectId, remote.snapshot.vehicle.health, remote.serverStateTime)
                                             : remote.snapshot.vehicle.health,
                                healed);
        if (stateAge > SilentStateSeconds)
        {
            if (!current.silent)
            {
                controller.StopInPlace();
                current.silent = true;
            }
            continue;
        }
        current.silent = false;
        if (controller.Drive(remote.snapshot.vehicle, stateAge, driveSettings, now) != VehiclePuppetController::DriveResult::Failed)
        {
            current.failedUpdates = 0;
        }
        else if (++current.failedUpdates > MaximumFailedUpdates)
        {
            ForgetCopy(copy, std::format("no longer responds: {}; will take it over again", LuaScript::GetLastError()));
        }
    }

    ShareCopiesWithScripts();
    RemoveClientOnlyVehicles(now);
}

// The host's vehicle's state can arrive before the scene event of the script that created it
// (or the event is lost and sent again): the copy is made first. The script run here then gets
// that copy when it creates the vehicle, instead of a second vehicle of the same name.
void ClientWorldVehiclesManager::ShareCopiesWithScripts() const
{
    std::map<std::string, int> objectIdsByName;
    for (const auto& [serverObjectId, copy] : copies)
    {
        if (!copy.destroyed && !copy.objectName.empty() && copy.vehicle.GetObjectId() >= 0)
        {
            objectIdsByName.emplace(copy.objectName, copy.vehicle.GetObjectId());
        }
    }
    WorldVehiclesListener::SetExistingScriptVehicles(std::move(objectIdsByName));
}

// Each of the host's states (10 a second) is a pose of the wreck's puppet, shown in their time: the
// wreck flies, rolls and lies as the host's, not as this game's explosion throws its own.
void ClientWorldVehiclesManager::FollowWreck(Copy& copy, const RemoteWorldVehicle& remote, double now)
{
    if (!copy.wreck)
    {
        return;
    }
    if (remote.stateTime > copy.wreckStateTime)
    {
        copy.wreck->AddPose(remote.stateTime, remote.snapshot.vehicle.position, remote.snapshot.vehicle.rotation);
        copy.wreckStateTime = remote.stateTime;
    }
    copy.wreck->Update(now);
}

void ClientWorldVehiclesManager::RemoveClientOnlyVehicles(double now)
{
    if (now - connectedSince < ClientOnlyGraceSeconds)
    {
        return;
    }
    const int ownTruckId = GetOwnTruckId();
    std::vector<int> removed;
    for (const auto& [objectId, seenTime] : clientOnlyVehicles)
    {
        if (now - seenTime < ClientOnlyGraceSeconds || copyObjectIds.contains(objectId))
        {
            continue;
        }
        const WrappedVehicle vehicle(LuaGame::GetVehicleById(objectId));
        if (!vehicle.IsValid() || IsPlayersTruck(vehicle, ownTruckId) || vehicle.IsUISupportObject())
        {
            // gone, a player's truck or one of the town's interface: never removed, just forgotten
            removed.push_back(objectId);
            continue;
        }
        std::string objectName;
        vehicle.GetName(objectName);
        vehicle.Remove();
        removed.push_back(objectId);
        Log::Write("world vehicle '{}' (id {} here) removed: the host does not have it", objectName, objectId);
    }
    for (const int objectId : removed)
    {
        clientOnlyVehicles.erase(objectId);
    }
}

// The copy explodes and leaves a wreck (or none) like the host's, destroyed by the same vehicle.
void ClientWorldVehiclesManager::DestroyCopy(std::int32_t serverObjectId, Copy& copy, const WorldVehicleSnapshot& snapshot,
                                       const VehiclesManager& players, double now)
{
    if (copyDying)
    {
        copyDying(serverObjectId);
    }
    // a death that deletes the vehicle (Removed) would delete the copy in the game's next update, before its chassis
    // can be lost (the wreck's hull): it dies as a wreck, its parts are the host's losses, and the host's removal
    // removes it
    const auto kind = static_cast<EngineVehicle::DeathKind>(snapshot.deathKind);
    copy.GetController().Destroy(FindSharedVehicle(snapshot.lastDamageSource, session.GetLocalPlayerId(), players),
                                 kind == EngineVehicle::DeathKind::Removed ? EngineVehicle::DeathKind::Wreck : kind);
    // the host removes it (WorldVehicleRemoved): the game's own removal after its wreck lifetime never comes
    if (EngineVehicle* const engineVehicle = copy.vehicle.GetEngineVehicle())
    {
        engineVehicle->SetTimeAfterDeath(std::numeric_limits<float>::lowest());
    }
    copy.destroyed = true;
    if (copyDestroyed)
    {
        copyDestroyed(copy.vehicle.GetObjectId());
    }
    // Vehicle::Die of that kind removes the vehicle right after its last loss, the chassis: the copy goes as its
    // losses are on it, not when the host's removal comes. The removal can come ticks later, and until then the
    // copy would stay in the world with no chassis (a hit's health change reads it) or no part at all (the AI's
    // sight reads the first one): states the game never has, both crash it.
    if (kind == EngineVehicle::DeathKind::Removed)
    {
        dyingRemovals.emplace(serverObjectId, now);
    }
}

void ClientWorldVehiclesManager::RemoveCopy(std::int32_t serverObjectId, std::string_view reason)
{
    const auto copy = copies.find(serverObjectId);
    if (copy == copies.end())
    {
        return;
    }
    if (!copy->second.vehicle.Exists())
    {
        ForgetCopy(copy, std::format("{}; this game had deleted it already", reason));
        return;
    }
    copy->second.vehicle.Remove();
    EraseCopy(copy, "removed", reason);
}

// The vehicle is gone already (or left to the game): only released (never a Lua call on a
// deleted object).
void ClientWorldVehiclesManager::ForgetCopy(std::map<std::int32_t, Copy>::iterator copy, std::string_view reason)
{
    copy->second.GetController().Release();
    EraseCopy(copy, "dropped", reason);
}

void ClientWorldVehiclesManager::EraseCopy(std::map<std::int32_t, Copy>::iterator copy, std::string_view outcome,
                                     std::string_view reason)
{
    const std::int32_t serverObjectId = copy->first;
    const int objectId = copy->second.vehicle.GetObjectId();
    copyObjectIds.erase(objectId);
    if (copyGone)
    {
        copyGone(objectId);
    }
    Log::Write("{}: {} ({})", copy->second.GetController().GetLogName(), outcome, reason);
    const std::int32_t teamId = copy->second.teamId;
    copies.erase(copy);
    ReleaseCopyTeam(teamId, serverObjectId);  // after the vehicle: a team is never removed with a copy in it
}

WrappedTeam ClientWorldVehiclesManager::ObtainCopyTeam(const WorldVehicleSnapshot& snapshot)
{
    const VehicleTeam& description = snapshot.team;
    if (description.name.empty() || description.objectId < 0)
    {
        return WrappedTeam();
    }
    if (const auto known = copyTeams.find(description.objectId); known != copyTeams.end())
    {
        if (known->second.team.Exists())
        {
            return known->second.team;
        }
        // the game deleted it (its vehicles were destroyed): a new one for the next vehicles
        Log::Write("team '{}' (the host's {}): deleted by the game; a new one for its next vehicles", description.name,
                   description.objectId);
        copyTeams.erase(known);
    }
    CopyTeam copyTeam;
    copyTeam.name = description.name;
    // this game's own team of that name (the level's, or one its scripts made), unless it stands for another of the
    // host's teams already: the host may hold several of one name (a script's random number), each its own here
    copyTeam.team = WrappedTeam::FindByName(description.name);
    int foundId = -1;
    if (copyTeam.team.IsValid() && copyTeam.team.GetId(foundId) &&
        std::ranges::any_of(copyTeams, [foundId](const auto& entry)
                            {
                                int usedId = -1;
                                return entry.second.team.GetId(usedId) && usedId == foundId;
                            }))
    {
        copyTeam.team = WrappedTeam();
    }
    if (!copyTeam.team.IsValid())
    {
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        copyTeam.team = WrappedTeam::Create(description, snapshot.belong);
        copyTeam.createdHere = copyTeam.team.IsValid();
    }
    if (!copyTeam.team.IsValid())
    {
        Log::Write("team '{}' ({}): cannot be created here ({}); its vehicles get teams of their own",
                   description.name, description.prototypeName, LuaScript::GetLastError());
        return WrappedTeam();
    }
    Log::Write("team '{}' ({}, the host's {}): {}", description.name, description.prototypeName, description.objectId,
               copyTeam.createdHere ? "created for the host's vehicles" : "this game's own, used for the host's vehicles");
    const WrappedTeam team = copyTeam.team;
    copyTeams.emplace(description.objectId, std::move(copyTeam));
    return team;
}

void ClientWorldVehiclesManager::ReleaseCopyTeam(std::int32_t serverTeamId, std::int32_t serverObjectId)
{
    const auto copyTeam = copyTeams.find(serverTeamId);
    if (copyTeam == copyTeams.end())
    {
        return;
    }
    copyTeam->second.members.erase(serverObjectId);
    if (!copyTeam->second.members.empty())
    {
        return;
    }
    if (copyTeam->second.createdHere)
    {
        copyTeam->second.team.Remove();
        Log::Write("team '{}' (the host's {}): removed with its last vehicle", copyTeam->second.name, serverTeamId);
    }
    copyTeams.erase(copyTeam);
}

int ClientWorldVehiclesManager::FindServerObjectId(int copyObjectId) const
{
    if (copyObjectIds.contains(copyObjectId))
    {
        for (const auto& [serverObjectId, copy] : copies)
        {
            if (copy.vehicle.GetObjectId() == copyObjectId)
            {
                return serverObjectId;
            }
        }
    }
    return -1;
}
