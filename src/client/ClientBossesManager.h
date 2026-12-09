// ClientBossesManager.h
//
// A client's bosses (BossesManager): while connected they run no logic and take no damage of their own; each of the
// server's boss objects has a copy here, put where the server's is and given the server's damage.

#pragma once

#include "client/ClientSession.h"
#include "client/PhysicsCopies.h"
#include "multiplayer/BossesManager.h"
#include "network/packets/SceneEventPackets.h"

#include <map>
#include <set>

class ClientBossesManager final : public BossesManager
{
public:
    explicit ClientBossesManager(ClientSession& session) : BossesManager(session), clientSession(session) {}

    // The server's boss objects that appeared or went: each gets its copy here, or loses it.
    void Apply(const SceneEvents::BossObjects& sceneEvent);
    // The damage the server's game gave its boss objects: their copies take it.
    void Apply(const SceneEvents::BossDamages& sceneEvent);
    // The actions its boss objects' parts played: their copies' parts play them.
    void Apply(const SceneEvents::BossActions& sceneEvent);
    // Its bosses' progress: their copies show it (their health bar).
    void Apply(const SceneEvents::BossProgress& sceneEvent);
    // Its boss's arm took a load or let it go: the copy's arm holds the load's copy at its hand meanwhile.
    void Apply(const SceneEvents::BossArmHold& sceneEvent);
    void ForgetAll() override;

private:
    EventResult OnBossUpdate(BossUpdateEvent& event) override;
    EventResult OnBossDamage(const BossDamageEvent& event) override;
    void UpdateRole(double now) override;

    // exploded: the copy explodes (a load) instead of going quietly
    void RemoveCopy(std::int32_t serverObjectId, bool exploded);

    ClientSession& clientSession;
    PhysicsCopies physicsCopies;  // the server's boss objects' copies here
    std::set<int> madeCopies;     // the copies this game made of a prototype: removed with the server's object
    bool armTurnFailed = false;   // an arm turn failed here (logged once)
    std::map<std::int32_t, std::int32_t> heldLoads;  // the server's boss -> the server's load its arm holds
    double lastUpdate = -1.0;     // the time of the last UpdateRole: the step a hold's throw velocity is taken over
};
