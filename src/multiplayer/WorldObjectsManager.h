// WorldObjectsManager.h
//
// The level's scene objects in co-op: every breakable object (trees, fences, barrels, posts,
// lampposts, walls: about 4300 in r1m1, each with a name) and the buildings and effects the
// scripts create, kept from their creation on (WorldObjectsListener). The server's game decides
// what breaks (ServerWorldObjectsManager); a client's game follows it (ClientWorldObjectsManager).
// The buildings and effects follow the server's scene scripts and its scene objects (SceneObjects).

#pragma once

#include "listeners/WorldObjectsListener.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

#include <utility>
#include <vector>

// A breakable object's pieces as one change of its state made them: the members of the broken model (a CompositeObj)
// that took its place, or (compositeId -1) the object itself, knocked loose, its own body falling.
struct BreakablePieces
{
    int compositeId = -1;
    std::vector<int> pieceIds;
};

class WorldObjectsManager
{
public:
    explicit WorldObjectsManager(Session& session) : session(session) {}
    virtual ~WorldObjectsManager() = default;

    // Listens to the scene objects. False when it cannot: then every game breaks its own.
    bool Start();
    // Once a tick, before the server's scene events are applied.
    void Update();
    // A level is being loaded, or another session starts (the objects stay known).
    virtual void ForgetAll();

    // Whether a standing breakable object is within distance of the place on the ground plane (logged
    // when one is). It walks all of them: for a truck's spawn, not for every tick.
    bool IsStandingBreakableNear(const Vector3& place, float distance) const;

    // Counted since the last call, for the status line: the server: changes sent; a client: the server's
    // changes applied, and changes of this game's own not made.
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeAppliedCount() { return std::exchange(appliedCount, 0); }
    unsigned TakeBlockedCount() { return listener.TakeBlockedCount(); }

protected:
    virtual void UpdateRole() = 0;
    static BreakablePieces ReadPieces(int objectId);

    Session& session;
    bool started = false;
    WorldObjectsListener listener;
    unsigned sentCount = 0;
    unsigned appliedCount = 0;
};
