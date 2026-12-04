// ServerWorldObjectsManager.h
//
// The server's breakable objects (WorldObjectsManager): the state changes of its named breakable objects (knocked
// loose, destroyed) and their removal go to the clients as scene events, once a tick (SceneManager's stream: numbered,
// acknowledged, in order with the scene scripts); when a client's truck spawns, it gets the ones that are not standing
// and the names of all the server has (CollectBreakables). What a change makes move - a loose object's own body, a
// destroyable one's broken model - is debris: it tells DebrisManager (SetBrokenFunction).

#pragma once

#include "multiplayer/WorldObjectsManager.h"
#include "server/ServerSession.h"

#include <functional>
#include <string>

class ServerWorldObjectsManager final : public WorldObjectsManager
{
public:
    explicit ServerWorldObjectsManager(ServerSession& session) : WorldObjectsManager(session), serverSession(session) {}

    // Its breakable objects for a client whose truck spawns.
    SceneBreakables CollectBreakables();
    // Told of every named breakable object's change that made pieces (DebrisManager follows them).
    using BrokenFunction = std::function<void(const std::string& objectName, const BreakablePieces& pieces)>;
    void SetBrokenFunction(BrokenFunction told) { brokenFunction = std::move(told); }

private:
    void UpdateRole() override;

    ServerSession& serverSession;
    BrokenFunction brokenFunction;
};
