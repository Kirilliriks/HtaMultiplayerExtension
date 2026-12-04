// ClientStaticAutoGunsManager.h
//
// A client's turrets (StaticAutoGunsManager): while its session runs they are the server's - controlled from their
// creation, each by a StaticAutoGunPuppetController that follows the server's aims and states. Played alone, the
// game's own.

#pragma once

#include "client/ClientSession.h"
#include "client/objects/StaticAutoGunPuppetController.h"
#include "multiplayer/StaticAutoGunsManager.h"
#include "network/StaticAutoGunState.h"

#include <cstdint>
#include <set>
#include <vector>

namespace NetworkProtocol
{
    struct StaticAutoGunAimsPacket;
}

class ClientStaticAutoGunsManager final : public StaticAutoGunsManager
{
public:
    explicit ClientStaticAutoGunsManager(ClientSession& session) : StaticAutoGunsManager(session) {}

    // The server's turrets' states (SceneEvent StaticAutoGuns), applied on the next tick.
    void ApplyServer(const std::vector<StaticAutoGunState>& states);
    // The server's turrets' aims in one of its updates (StaticAutoGunAims).
    void ApplyServerAims(const NetworkProtocol::StaticAutoGunAimsPacket& aims, double now);

    void ForgetAll() override;

private:
    bool IsControlling() const override { return session.IsStarted(); }
    void TakeCreated(int objectId, EngineStaticAutoGun& turret, const std::string& key) override;
    void TakeRemoved(int objectId) override;
    void UpdateRole(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players, float step,
                    double now) override;

    // its turrets' puppets and the server's last state of each, by key
    std::map<std::string, StaticAutoGunPuppetController> puppets;
    std::map<std::string, StaticAutoGunState> serverStates;
    std::map<std::string, std::uint32_t> aimSequences;  // the newest aim taken of each
    std::set<std::string> pending;                       // states still to be applied
};
