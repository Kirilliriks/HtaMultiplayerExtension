// StaticAutoGunsListener.h
//
// The level's turrets (EngineStaticAutoGun), for StaticAutoGunsManager: their creation
// (ObjectCreatedEvent: the level's load, a saved game's, a barricade's) and removal
// (ObjectRemovedEvent), their hits (StaticAutoGunDamageEvent) and deaths
// (StaticAutoGunDestroyedEvent), and the points guns are aimed at (GunTargetEvent: a turret's think
// aims its gun every update while it fires). A level load (LevelLoadedEvent) ends them all.
// Controlling (a co-op client): a turret is controlled from its creation - no target search, no
// aiming, no firing of its own - and its hits are blocked: the host's game decides all of it.

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"

#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

class StaticAutoGunsListener : public EngineListener
{
public:
    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    // Whether this game is a co-op client (its turrets are the host's), asked as each turret is
    // created and hit.
    void SetControlling(std::function<bool()> isControlling) { controlling = std::move(isControlling); }

    // A level was loaded since the last call: the turrets before it are gone.
    bool TakeLevelLoaded() { return std::exchange(levelLoaded, false); }
    // The turrets created / removed since the last call, in their order.
    std::vector<int> TakeCreated() { return std::exchange(created, {}); }
    std::vector<int> TakeRemoved() { return std::exchange(removed, {}); }
    // The turrets whose health or life changed since the last call.
    std::set<int> TakeChanged() { return std::exchange(changed, {}); }
    // The guns aimed since the last call, by the gun's object id: the last point each.
    std::map<int, Vector3> TakeGunAims() { return std::exchange(gunAims, {}); }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);
    void OnObjectRemoved(const ObjectRemovedEvent& event);
    EventResult OnDamage(const StaticAutoGunDamageEvent& event);
    void OnDestroyed(const StaticAutoGunDestroyedEvent& event);
    void OnGunTarget(const GunTargetEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    std::set<int> turrets;  // this game's, by object id
    std::vector<int> created;
    std::vector<int> removed;
    std::set<int> changed;
    std::map<int, Vector3> gunAims;
    std::function<bool()> controlling;
    bool levelLoaded = false;
};
