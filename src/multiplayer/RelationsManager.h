// RelationsManager.h
//
// The sides' relationships - what each side thinks of each other, a tolerance per pair of sides
// (EngineGame::GetTolerance; enemy, neutral or ally by it: the vehicles' highlight, the radar's
// colours, who attacks whom) - are the server's: it sends each pair its game changes (ServerRelationsManager); a
// client's game changes none of its own and writes the server's (ClientRelationsManager).

#pragma once

#include "listeners/RelationsListener.h"
#include "multiplayer/Session.h"

class RelationsManager
{
public:
    explicit RelationsManager(Session& session) : session(session) {}
    virtual ~RelationsManager() = default;

    // Listens to the tolerances. False when it cannot: then every game keeps its own.
    bool Start();
    // Once a tick, after the scene scripts were sent.
    void Update();

protected:
    virtual void UpdateRole() = 0;

    Session& session;
    bool started = false;
    RelationsListener listener;
};
