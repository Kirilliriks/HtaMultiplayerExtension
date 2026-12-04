// StaticAutoGunsManager.h
//
// The level's turrets (EngineStaticAutoGun: a gun standing on its own, a barricade's too) are the
// server's, as its world vehicles are: the clients' do nothing on their own.
//  - server (ServerStaticAutoGunsManager): its game runs them as usual - each searches its targets, aims,
//    fires, is hit and dies. Every update the aims of its turrets' guns (GunTargetEvent: a turret aims its
//    gun exactly while it fires) go to the clients (StaticAutoGunAims, unreliable); a hit or a death sends
//    the turret's state (SceneEvent StaticAutoGuns: health, death, last damage source), and a client
//    entering the level gets every one (CollectAll, the session's scene objects).
//  - client (ClientStaticAutoGunsManager): its turrets are controlled from their creation (no target
//    search, no aiming, no firing of their own) and take no hits of their own (StaticAutoGunsListener). A
//    StaticAutoGunPuppetController per turret turns its gun to the server's aim and fires while the
//    server's does, and brings its health down to the server's through the turret's own damage, so it
//    dies by the game's own death with the server's killer.
// A turret is known by a key every game gives it alike: its own name (the level's turrets all have one; a
// barricade's are "<barricade>_Child<n>" by their place in its prefab, and the scene objects make the server's
// barricades under their names), else its barricade's name. A state that comes before its turret (a barricade
// being made) is applied once the turret is there.

#pragma once

#include "listeners/StaticAutoGunsListener.h"
#include "math/MathTypes.h"

#include <map>
#include <string>

class EngineStaticAutoGun;
class Session;
class VehiclesManager;
class WorldVehiclesManager;

class StaticAutoGunsManager
{
public:
    explicit StaticAutoGunsManager(Session& session) : session(session) {}
    virtual ~StaticAutoGunsManager() = default;

    // False when the turrets' events are not available (logged; not synchronized then).
    bool Start();

    // Once a tick in a level (step: the game time of this update): the turrets made and removed, then the role's
    // work while the session runs (the server sends its turrets' aims and what changed, a client drives its turrets).
    void Update(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players, float step, double now);

    // A level is being loaded: the game deletes its objects; forget them without touching them.
    virtual void ForgetAll() { gunAims.clear(); }

protected:
    // Whether this game's turrets are another game's (a client's while its session runs): the listener then keeps
    // them from searching, aiming, firing and being hit on their own.
    virtual bool IsControlling() const { return false; }
    // A turret made in this game, with its key; one removed (the object is gone: nothing to give back).
    virtual void TakeCreated(int objectId, EngineStaticAutoGun& turret, const std::string& key) = 0;
    virtual void TakeRemoved(int objectId) = 0;
    // The role's update, while the session runs.
    virtual void UpdateRole(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players, float step,
                            double now) = 0;

    Session& session;
    StaticAutoGunsListener listener;
    std::map<int, Vector3> gunAims;  // this update's, by the gun's object id

private:
    static std::string MakeKey(const EngineStaticAutoGun& turret);
};
