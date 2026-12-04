// ServerStaticAutoGunsManager.cpp

#include "server/ServerStaticAutoGunsManager.h"

#include "multiplayer/VehiclesManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGun.h"
#include "objects/EngineStaticAutoGun.h"

#include <utility>

void ServerStaticAutoGunsManager::ForgetAll()
{
    StaticAutoGunsManager::ForgetAll();
    turrets.clear();
}

void ServerStaticAutoGunsManager::TakeCreated(int objectId, EngineStaticAutoGun& turret, const std::string& key)
{
    const EngineGun* const gun = turret.GetGun();
    turrets[objectId] = {key, gun != nullptr ? gun->GetId() : -1};
}

StaticAutoGunState ServerStaticAutoGunsManager::Read(int objectId, const std::string& key,
                                                     const WorldVehiclesManager& worldVehicles,
                                                     const VehiclesManager& players) const
{
    StaticAutoGunState state;
    state.key = key;
    if (const EngineStaticAutoGun* const turret = EngineStaticAutoGun::Find(objectId))
    {
        state.health = turret->GetHealth();
        state.destroyed = turret->IsDestroyed();
        state.damageSource = worldVehicles.ShareVehicle(turret->GetLastDamageSource(), players);
    }
    return state;
}

std::vector<StaticAutoGunState> ServerStaticAutoGunsManager::CollectAll(const WorldVehiclesManager& worldVehicles,
                                                                        const VehiclesManager& players) const
{
    std::vector<StaticAutoGunState> states;
    for (const auto& [objectId, turret] : turrets)
    {
        states.push_back(Read(objectId, turret.key, worldVehicles, players));
    }
    return states;
}

void ServerStaticAutoGunsManager::UpdateRole(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players,
                                             [[maybe_unused]] float step, [[maybe_unused]] double now)
{
    std::vector<StaticAutoGunAim> aims;
    for (const auto& [objectId, turret] : turrets)
    {
        if (const auto aim = gunAims.find(turret.gunObjectId); aim != gunAims.end())
        {
            aims.push_back({turret.key, aim->second});
        }
    }
    if (!aims.empty())
    {
        serverSession.SendStaticAutoGunAims(aims);
    }

    std::vector<StaticAutoGunState> states;
    for (const int objectId : listener.TakeChanged())
    {
        const auto turret = turrets.find(objectId);
        if (turret == turrets.end())
        {
            continue;
        }
        StaticAutoGunState state = Read(objectId, turret->second.key, worldVehicles, players);
        // the engine goes on damaging a dead turret (every frame, no source): its death is sent once
        if (state.destroyed && std::exchange(turret->second.destroyedSent, true))
        {
            continue;
        }
        if (state.destroyed)
        {
            Log::Write("turrets: '{}' destroyed (damage source {} {})", turret->second.key,
                       static_cast<int>(state.damageSource.kind), state.damageSource.id);
        }
        states.push_back(std::move(state));
    }
    for (const SceneEvent& part : NetworkProtocol::SplitStaticAutoGuns(states))
    {
        serverSession.SendSceneEvent(part);
    }
}
