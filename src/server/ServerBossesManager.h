// ServerBossesManager.h
//
// The server's bosses (BossesManager): its game runs them, each boss object aiming at the living, present player's
// truck nearest to it; its boss objects, their moves and the damage they take go to the clients.

#pragma once

#include "multiplayer/BossesManager.h"
#include "network/PhysicsMove.h"
#include "network/packets/SceneEventPackets.h"

#include <map>
#include <optional>
#include <set>
#include <vector>

class ServerSession;
class VehiclesManager;

class ServerBossesManager final : public BossesManager
{
public:
    ServerBossesManager(ServerSession& session, const VehiclesManager& players);

    // Every boss object of its game, for a client entering the level.
    std::vector<SceneBossObject> CollectAll() const;
    // Every boss's progress, for a client entering the level.
    std::vector<SceneBossProgress> CollectProgress() const;
    void ForgetAll() override;

private:
    EventResult OnBossUpdate(BossUpdateEvent& event) override;
    EventResult OnBossDamage(const BossDamageEvent& event) override;
    void OnBossAction(const BossActionEvent& event) override;
    void OnBossExplosion(const BossExplosionEvent& event) override;
    void OnBossArmTurn(const BossArmTurnEvent& event) override;
    void OnBossProgress(const BossProgressEvent& event) override;
    void OnBossArmHold(const BossArmHoldEvent& event) override;
    void UpdateRole(double now) override;

    // The object as the clients take it; nothing when it is gone or has no body.
    static std::optional<SceneBossObject> Describe(int objectId);
    // The living player's truck nearest to the object (an AFK player's is no target); -1: none.
    int FindNearestTruck(int objectId) const;

    ServerSession& serverSession;
    const VehiclesManager& players;
    // the boss objects the clients have, with the place each was last sent at (none yet: not sent since it was made)
    std::map<int, std::optional<PhysicsMove>> objects;
    std::vector<SceneBossDamage> damages;  // this tick's
    std::vector<SceneBossAction> actions;  // this tick's
    std::vector<SceneBossProgress> progress;  // this tick's
    std::vector<SceneEvents::BossArmHold> holds;  // this tick's
    std::set<int> exploded;                // the loads that exploded, until their removal goes
    // each boss's arm: the way it faces now, and its last move sent (none yet: not sent since it turned first)
    struct ArmTurn
    {
        Vector3 direction;
        std::optional<PhysicsMove> lastMove;
    };
    std::map<int, ArmTurn> arms;
};
