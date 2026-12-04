// ClientStaticAutoGunsManager.cpp

#include "client/ClientStaticAutoGunsManager.h"

#include "multiplayer/VehiclesManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineStaticAutoGun.h"

#include <format>

void ClientStaticAutoGunsManager::ForgetAll()
{
    StaticAutoGunsManager::ForgetAll();
    puppets.clear();
    serverStates.clear();
    aimSequences.clear();
    pending.clear();
}

void ClientStaticAutoGunsManager::ApplyServer(const std::vector<StaticAutoGunState>& states)
{
    for (const StaticAutoGunState& state : states)
    {
        serverStates[state.key] = state;
        pending.insert(state.key);
    }
}

// The newest update's aim of each turret: an older one that came late is dropped.
void ClientStaticAutoGunsManager::ApplyServerAims(const NetworkProtocol::StaticAutoGunAimsPacket& aims, double now)
{
    for (const StaticAutoGunAim& aim : aims.aims)
    {
        const auto puppet = puppets.find(aim.key);
        if (puppet == puppets.end())
        {
            continue;  // not in this game (yet)
        }
        std::uint32_t& sequence = aimSequences[aim.key];
        if (sequence == 0 || static_cast<std::int32_t>(aims.sequence - sequence) > 0)
        {
            sequence = aims.sequence;
            puppet->second.SetAim(aim.point, now);
        }
    }
}

void ClientStaticAutoGunsManager::TakeCreated(int objectId, EngineStaticAutoGun& turret, const std::string& key)
{
    if (!IsControlling())
    {
        return;  // alone: the game's own
    }
    // The server's barricades come serialized, a dead turret's flags with them: it was added to the radar's marks
    // as made, and its death, which takes the mark away, never runs here.
    if (turret.SendDeadNotice())
    {
        Log::Write("turrets: '{}' came dead: its radar mark removed", key);
    }
    puppets.insert_or_assign(key, StaticAutoGunPuppetController(objectId, std::format("turret '{}'", key)));
    if (serverStates.contains(key))
    {
        pending.insert(key);
    }
}

void ClientStaticAutoGunsManager::TakeRemoved(int objectId)
{
    // the object is gone: nothing to give back
    std::erase_if(puppets, [objectId](const auto& puppet) { return puppet.second.GetObjectId() == objectId; });
}

void ClientStaticAutoGunsManager::UpdateRole(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players,
                                             float step, double now)
{
    listener.TakeChanged();  // this game's own changes: the server's states decide
    const PlayerId localPlayerId = session.GetLocalPlayerId();
    for (auto key = pending.begin(); key != pending.end();)
    {
        const auto state = serverStates.find(*key);
        const auto puppet = puppets.find(*key);
        if (state == serverStates.end() || puppet == puppets.end())
        {
            key = state == serverStates.end() ? pending.erase(key) : std::next(key);
            continue;
        }
        puppet->second.FollowHealth(state->second,
                                    worldVehicles.FindSharedVehicle(state->second.damageSource, localPlayerId, players));
        key = pending.erase(key);
    }
    for (auto& [key, puppet] : puppets)
    {
        puppet.Update(step, now);
    }
}
