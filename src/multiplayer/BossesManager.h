// BossesManager.h
//
// The game's bosses (EngineBoss: r2m1's walking ParisBoss with its arm, which makes and throws loads, and the UFO with
// its drones and stations) are the server's, as its turrets are: a client's do nothing on their own.
//  - server (ServerBossesManager): its game runs them, each boss object aiming at the living player's truck nearest
//    to it (BossUpdateEvent's target). The boss objects that move on their own - a boss, a station, a drone, a load -
//    go to the clients as they appear and go (SceneEvent BossObjects; a client entering the level gets every one),
//    their moves every update in which they moved (PhysicsMoves, Kind::Boss), each damage its game gives them
//    (SceneEvent BossDamages), each action their parts' models play (BossActions) and the way a boss's arm faces
//    each update it turned (PhysicsMoves, Kind::BossArm), and a boss's progress as it changes (BossProgress: what its
//    health bar shows), and the load an arm takes and lets go (BossArmHold); a load that explodes goes as exploded.
//  - client (ClientBossesManager): while connected its bosses run no logic of their own (BossUpdateEvent blocked:
//    they neither move, aim, fire nor make anything) and take no damage of their own (BossDamageEvent blocked). Each
//    of the server's boss objects has a copy here - this game's object of its name (a boss the level's script made,
//    which this game's run of that script made too), else one made of its prototype (a drone, a load) - put where the
//    server's is (a PhysicsPuppetController) and given the server's damage through its own Damage
//    (EngineBoss::ReplayDamage), so it breaks and dies by this game's own logic as the server's did; its parts play the
//    server's actions (EngineBoss::PlayAction: its logic, which plays them, does not run here), its arm faces the
//    server's arm's way (EngineBoss::TurnArm, the arm's own turn), it has the server's progress (EngineBoss::SetProgress:
//    the state and exploded loads its health bar shows, kept by the logic it does not run), its arm holds the copy of
//    the load the server's holds, every update at its own hand (EngineBoss::HoldLoad: the arm's own hold, so the load
//    stays in the hand its animation shows, not where the server's moves put it a moment later), and a load the server's
//    game exploded explodes here (EngineBoss::ExplodeLoad: its effect and blast wave; this game's blast wave damages no
//    vehicle, as a client takes no damage but the server's).

#pragma once

#include "listeners/EngineListener.h"

#include <vector>

class EngineObject;
class Session;

class BossesManager : public EngineListener
{
public:
    explicit BossesManager(Session& session) : session(session) {}
    ~BossesManager() override = default;

    // Listens to the bosses' updates and damage and to the objects made and removed. False when it cannot (logged):
    // every game then runs its own bosses.
    bool Start();
    // Once a tick in a level.
    void Update(double now);
    // A level is being loaded: the game deletes its objects; forget them without touching them.
    virtual void ForgetAll();

    // One of the boss objects that go to the clients: the objects that move on their own (a boss, a station, a drone,
    // a load), not a boss's parts, which go with it.
    static bool IsSharedBossObject(const EngineObject& object);

protected:
    virtual EventResult OnBossUpdate(BossUpdateEvent& event) = 0;
    virtual EventResult OnBossDamage(const BossDamageEvent& event) = 0;
    virtual void OnBossAction([[maybe_unused]] const BossActionEvent& event) {}
    virtual void OnBossExplosion([[maybe_unused]] const BossExplosionEvent& event) {}
    virtual void OnBossArmTurn([[maybe_unused]] const BossArmTurnEvent& event) {}
    virtual void OnBossProgress([[maybe_unused]] const BossProgressEvent& event) {}
    virtual void OnBossArmHold([[maybe_unused]] const BossArmHoldEvent& event) {}
    // The role's update, every tick.
    virtual void UpdateRole(double now) = 0;

    Session& session;
    std::vector<int> created;  // this game's objects made since the last update (any kind: checked in it)
    std::vector<int> removed;  // ... removed since the last update

private:
    void OnObjectCreated(const ObjectCreatedEvent& event) { created.push_back(event.objectId); }
    void OnObjectRemoved(const ObjectRemovedEvent& event) { removed.push_back(event.objectId); }
};
