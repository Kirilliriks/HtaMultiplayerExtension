// ServerRelationsManager.h
//
// The server's relationships (RelationsManager): each pair its game changes (the scripts' SetTolerance /
// IncTolerance; a player's truck hurting another side's object, a client's puppet too: EngineVehicle::SetAngersSides)
// goes to the clients as a scene event (SceneManager's stream, after the scene scripts of the same tick); all of them
// when a client's truck spawns (CollectRelations) and when its game read them all again (a saved game's load).

#pragma once

#include "multiplayer/RelationsManager.h"
#include "network/packets/SceneEventPackets.h"
#include "server/ServerSession.h"

#include <vector>

class ServerRelationsManager final : public RelationsManager
{
public:
    explicit ServerRelationsManager(ServerSession& session) : RelationsManager(session), serverSession(session) {}

    // Every pair's tolerance as Relations parts (the most common one as their base, the others listed), for a
    // client's spawn; none without a level.
    static std::vector<SceneEvent> CollectRelations();

private:
    void UpdateRole() override;
    void UpdateServer();

    ServerSession& serverSession;
};
