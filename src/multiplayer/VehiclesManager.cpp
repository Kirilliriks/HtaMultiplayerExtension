// VehiclesManager.cpp

#include "multiplayer/VehiclesManager.h"

#include "multiplayer/StoryWalker.h"
#include "listeners/PuppetListener.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "objects/EngineObject.h"
#include "objects/EngineTexts.h"

#include <iterator>
#include <utility>

namespace
{
    // no state for this long: a puppet is not made, an existing one waits where it is (it goes only
    // when its player leaves the session, which times a silent player out itself)
    constexpr double StaleStateSeconds = 3.0;
    // the last state read this long ago in its game (its game paused: its window in the
    // background, or a hitch; or this game paused and now reading the states held up meanwhile):
    // the puppet stops where it is instead of driving on with its last speed and throttle, or
    // through the old states one by one; the first current state takes it to its place
    // (VehiclePuppetController's extrapolation ends at the same age)
    constexpr double SilentStateSeconds = 0.3;
    constexpr int MaximumFailedUpdates = 20;   // then the puppet is considered gone
}

int VehiclesManager::FindPuppetObjectId(PlayerId playerId) const
{
    const auto puppet = puppets.find(playerId);
    return puppet != puppets.end() ? puppet->second.vehicle.GetObjectId() : -1;
}

const WrappedPlayerVehicle* VehiclesManager::FindPuppet(PlayerId playerId) const
{
    const auto puppet = puppets.find(playerId);
    return puppet != puppets.end() ? &puppet->second.vehicle : nullptr;
}

void VehiclesManager::SetExcludedFromSave(bool excluded) const
{
    for (const auto& [playerId, puppet] : puppets)
    {
        EngineVehicle* const vehicle = puppet.vehicle.GetEngineVehicle();
        if (vehicle == nullptr)
        {
            continue;  // deleted by the game: its Lua object (GetTeam) points to freed memory
        }
        vehicle->SetExcludedFromSave(excluded);
        int teamId = -1;
        if (const WrappedTeam team = puppet.vehicle.GetTeam(); team.GetId(teamId))
        {
            if (EngineObject* const teamObject = EngineObject::Find(teamId))
            {
                teamObject->SetExcludedFromSave(excluded);
            }
        }
    }
}

// The puppets of destroyed players: destroyed here too (if they still live), then left to the
// game as wrecks (it removes them in time).
void VehiclesManager::LeaveWrecks()
{
    for (auto puppet = puppets.begin(); puppet != puppets.end();)
    {
        const auto destroyed = destroyedPlayers.find(puppet->first);
        if (destroyed == destroyedPlayers.end())
        {
            ++puppet;
            continue;
        }
        float health = 0.0f;
        if (puppet->second.vehicle.GetHealth(health) && health > 0.0f)
        {
            puppet->second.GetController().Destroy(destroyed->second.damageSourceObjectId, destroyed->second.deathKind);
            if (puppetDestroyed)
            {
                puppetDestroyed(puppet->second.vehicle.GetObjectId());
            }
        }
        puppet->second.GetController().Release();
        Log::Write("player {}: puppet left as a wreck (object {})", puppet->first, puppet->second.vehicle.GetObjectId());
        const PlayerId playerId = puppet->first;
        puppet = puppets.erase(puppet);
        OnPuppetGone(playerId);
        ReportPuppetsChanged();
    }
}

std::optional<PlayerId> VehiclesManager::FindPlayerOfPuppet(int objectId) const
{
    for (const auto& [playerId, puppet] : puppets)
    {
        if (puppet.vehicle.GetObjectId() == objectId)
        {
            return playerId;
        }
    }
    return std::nullopt;
}

void VehiclesManager::Synchronize(double now)
{
    const std::map<PlayerId, RemotePlayer>& players = session.GetRemotePlayers();
    // first, a stale player's too: what follows calls the puppets' Lua methods
    for (auto puppet = puppets.begin(); puppet != puppets.end();)
    {
        const auto next = std::next(puppet);
        if (puppet->second.vehicle.GetEngineVehicle() == nullptr)
        {
            Forget(puppet, "deleted by the game");  // its Lua object points to freed memory now: not touched again
        }
        puppet = next;
    }
    BeforeSynchronize();
    VehiclePuppetController::Settings driveSettings = settings;
    driveSettings.followSupplies = FollowsSupplies();
    LeaveWrecks();
    // remove the puppets of players that left. A player whose states pause (its game froze while
    // loading a cutscene or a dialog) keeps its puppet: a new one would be another object, and the
    // scripts and the cinematic camera that hold the old one's id would lose it.
    std::vector<PlayerId> gone;
    for (const auto& [playerId, puppet] : puppets)
    {
        if (!players.contains(playerId))
        {
            gone.push_back(playerId);
        }
    }
    for (PlayerId playerId : gone)
    {
        Remove(playerId, "player left");
    }

    for (const auto& [playerId, player] : players)
    {
        if (!player.hasVehicle)
        {
            continue;
        }
        auto existing = puppets.find(playerId);
        if (now - player.lastStateTime > StaleStateSeconds)
        {
            // its game sends no states (it froze while loading a cutscene or a talk, or hangs): its puppet stands, not
            // driven, and the hits here still decide whether it is destroyed; else the game's own death takes a
            // puppet shot to nothing while the session counts the player alive
            if (existing != puppets.end() && existing->second.vehicle.GetEngineVehicle() != nullptr)
            {
                IsDestroyedHere(playerId, existing->second, player);
            }
            continue;
        }
        if (existing != puppets.end() &&
            existing->second.GetController().GetRequestedPrototypeName() != player.vehicle.prototypeName)
        {
            Remove(playerId, "player changed vehicle");
            existing = puppets.end();
        }
        if (existing != puppets.end())
        {
            const EngineVehicle* const engineVehicle = existing->second.vehicle.GetEngineVehicle();
            if (engineVehicle == nullptr)
            {
                // its Lua object points to freed memory now: not touched again
                Forget(existing, "deleted by the game");
                existing = puppets.end();
            }
            else if (IsDestroyedHere(playerId, existing->second, player))
            {
                continue;  // a wreck from now on (LeaveWrecks)
            }
            else if (engineVehicle->GetChassis() == nullptr)
            {
                // nothing to drive (and the game's own health getters crash on it)
                Remove(playerId, "it lost its chassis");
                existing = puppets.end();
            }
        }
        if (existing == puppets.end())
        {
            const int side = storySideFunction ? storySideFunction(playerId) : StoryWalker::PlayerSide;
            std::optional<WrappedPlayerVehicle> vehicle;
            if (const std::string serializedTruck = TakeSerializedTruck(playerId); !serializedTruck.empty())
            {
                // the serialized truck its spawn was given: every part, gun and trunk item as they were
                vehicle = WrappedPlayerVehicle::SpawnSerializedPuppet(playerId, serializedTruck, player.vehicle,
                                                                      ++spawnCount, side);
            }
            if (!vehicle)
            {
                vehicle = WrappedPlayerVehicle::SpawnPuppet(playerId, player.vehicle, ++spawnCount, side);
            }
            if (!vehicle)
            {
                continue;
            }
            OnPuppetSpawned(*vehicle);
            OnPuppetGone(playerId);  // the role's record of the one before
            existing = puppets.emplace(playerId, Puppet{std::move(*vehicle)}).first;
            PuppetListener::AddPlayerTruck(existing->second.vehicle.GetObjectId());
            if (puppetCreated)
            {
                puppetCreated(playerId);
            }
            ReportPuppetsChanged();
        }

        Puppet& puppet = existing->second;
        // the name, marked while the player is AFK
        if (const std::string name = session.IsPlayerAfk(playerId)
                                         ? EngineTexts::Format("ep_mp_AfkName", {session.GetPlayerName(playerId)})
                                         : session.GetPlayerName(playerId);
            !session.GetPlayerName(playerId).empty() && name != puppet.shownName)
        {
            if (const EngineVehicle* const engineVehicle = puppet.vehicle.GetEngineVehicle();
                engineVehicle != nullptr && engineVehicle->SetFullName(name))
            {
                puppet.shownName = name;
                Log::Write("player {}: puppet shows '{}'", playerId, name);
            }
        }
        UpdatePuppet(playerId, puppet, player, now);
        if (IsHeld(playerId, puppet))
        {
            continue;
        }
        if (const auto held = heldUntilNewState.find(playerId); held != heldUntilNewState.end())
        {
            if (player.stateTime <= held->second)
            {
                continue;  // where the script put it
            }
            heldUntilNewState.erase(held);
        }
        if (now - player.stateTime > SilentStateSeconds)
        {
            if (silentPuppets.insert(playerId).second)
            {
                puppet.GetController().StopInPlace();
            }
            continue;
        }
        silentPuppets.erase(playerId);
        VehiclePuppetController::Settings puppetSettings = driveSettings;
        // the server: the way from that client; a client: its own way from the server (another player's way to the
        // server is not known here)
        puppetSettings.leadSeconds = session.GetStateLeadSeconds(GetLeadPlayer(playerId));
        if (AreGunsOff(playerId))
        {
            puppetSettings.gunsEnabled = false;
        }
        switch (puppet.GetController().Drive(player.vehicle, now - player.stateTime, puppetSettings, now))
        {
        case VehiclePuppetController::DriveResult::Snapped:
            ++snapCount;
            [[fallthrough]];
        case VehiclePuppetController::DriveResult::Driven:
        case VehiclePuppetController::DriveResult::Placed:
            puppet.failedUpdates = 0;
            break;
        case VehiclePuppetController::DriveResult::Failed:
            if (++puppet.failedUpdates > MaximumFailedUpdates)
            {
                // e.g. the level was reloaded and the game deleted the object
                Forget(existing, "no longer responds: " + LuaScript::GetLastError());
            }
            break;
        }
    }
}

void VehiclesManager::ForgetAll()
{
    if (!puppets.empty())
    {
        Log::Write("level loading: forgetting {} puppet(s)", puppets.size());
    }
    for (const auto& [playerId, puppet] : puppets)
    {
        OnPuppetGone(playerId);
    }
    puppets.clear();
    ReportPuppetsChanged();
    silentPuppets.clear();
    heldUntilNewState.clear();
    OnForgetAll();
}

void VehiclesManager::HoldUntilNewState(PlayerId playerId, double now)
{
    heldUntilNewState[playerId] = now;
    if (const auto puppet = puppets.find(playerId); puppet != puppets.end())
    {
        puppet->second.GetController().StopInPlace();
    }
}

void VehiclesManager::Forget(std::map<PlayerId, Puppet>::iterator puppet, std::string_view reason)
{
    puppet->second.GetController().Release();
    Log::Write("player {}: puppet dropped ({}); will create a new one", puppet->first, reason);
    const PlayerId playerId = puppet->first;
    silentPuppets.erase(playerId);
    puppets.erase(puppet);
    OnPuppetGone(playerId);
    ReportPuppetsChanged();
}

void VehiclesManager::Remove(PlayerId playerId, std::string_view reason)
{
    const auto puppet = puppets.find(playerId);
    if (puppet == puppets.end())
    {
        return;
    }
    puppet->second.vehicle.Remove();
    silentPuppets.erase(playerId);
    puppets.erase(puppet);
    OnPuppetGone(playerId);
    ReportPuppetsChanged();
    Log::Write("player {}: puppet removed ({})", playerId, reason);
}
