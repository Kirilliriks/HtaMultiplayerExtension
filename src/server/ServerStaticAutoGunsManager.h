// ServerStaticAutoGunsManager.h
//
// The server's turrets (StaticAutoGunsManager): its game runs them; their guns' aims go to the clients every update,
// a hit or a death sends the turret's state, and a client entering the level gets every one (CollectAll).

#pragma once

#include "multiplayer/StaticAutoGunsManager.h"
#include "network/StaticAutoGunState.h"
#include "server/ServerSession.h"

#include <vector>

class ServerStaticAutoGunsManager final : public StaticAutoGunsManager
{
public:
    explicit ServerStaticAutoGunsManager(ServerSession& session) : StaticAutoGunsManager(session), serverSession(session) {}

    // Every turret's state, for a client entering the level.
    std::vector<StaticAutoGunState> CollectAll(const WorldVehiclesManager& worldVehicles,
                                               const VehiclesManager& players) const;

    void ForgetAll() override;

private:
    struct Turret
    {
        std::string key;
        int gunObjectId = -1;
        bool destroyedSent = false;  // its death went to the clients
    };

    void TakeCreated(int objectId, EngineStaticAutoGun& turret, const std::string& key) override;
    void TakeRemoved(int objectId) override { turrets.erase(objectId); }
    void UpdateRole(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players, float step,
                    double now) override;
    StaticAutoGunState Read(int objectId, const std::string& key, const WorldVehiclesManager& worldVehicles,
                            const VehiclesManager& players) const;

    ServerSession& serverSession;
    std::map<int, Turret> turrets;  // by object id
};
