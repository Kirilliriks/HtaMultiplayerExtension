// ServerDebrisManager.h
//
// The server's debris (DebrisManager): every part its vehicles lose (one the clients know: a world vehicle, a player's
// truck) goes to the clients as a scene event (SceneManager's stream: in order, acknowledged) with the objects that fly
// from it; while a piece moves, its every move goes to the clients at once (PhysicsMoves: after each update of its game
// in which it moved, nothing while it lies still), and its rest place as a scene event. A breakable object's pieces
// (AddBreakable) go with the tick's debris event, after the change itself (Breakables). With a keep function ([server]
// debris-removal "when-not-visible") it sets a piece's timer back while a player's truck is near it, and holds a
// broken model's the same way.

#pragma once

#include "math/MathTypes.h"
#include "multiplayer/DebrisManager.h"
#include "multiplayer/WorldObjectsManager.h"
#include "server/ServerSession.h"

#include <set>
#include <vector>

class ServerDebrisManager final : public DebrisManager
{
public:
    explicit ServerDebrisManager(ServerSession& session) : DebrisManager(session), serverSession(session) {}

    // Whether a piece at that place stays past its time (a player's truck near it); none: the game's time alone.
    using KeepFunction = std::function<bool(const Vector3& place)>;
    void SetKeepFunction(KeepFunction keep) { keepNear = std::move(keep); }
    // A named breakable object's change made these pieces: they are followed and sent with this tick's debris.
    void AddBreakable(const std::string& objectName, const BreakablePieces& pieces);

    void ForgetAll() override;

private:
    void UpdateRole(double now) override;
    void UpdateServer(double now);
    void KeepNearPlayers();

    ServerSession& serverSession;
    std::set<int> sent;  // the pieces whose moves go to the clients
    KeepFunction keepNear;
    double nextKeepTime = 0.0;
    std::vector<SceneBreakableDebris> breakables;  // this tick's
    std::set<int> composites;  // the broken models whose timers the keep function holds
};
