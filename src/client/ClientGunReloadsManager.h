// ClientGunReloadsManager.h
//
// A client's reloads. The server counts a client's shells (its puppet fires them), so a client's
// reload is the server's to make too: the client's guns start recharging at once (the game's own
// reload), the reloaded ones go to the server (GunReloadRequest), which reloads the same guns of the
// client's puppet (ServerGunReloadsManager) and answers which it could not (its charge full, no shells
// left in its pool: the two games differ); the client stops their recharging. A gun that empties its
// charge recharges by itself in both games (the puppet fires as the client's truck does).

#pragma once

#include "client/ClientSession.h"
#include "listeners/GunReloadListener.h"
#include "tools/EngineProtocolScheduler.h"

#include <set>

class ClientGunReloadsManager
{
public:
    explicit ClientGunReloadsManager(ClientSession& session) : session(session) {}

    // Listens to this game's reloads and the server's answers. False when it cannot: then its reloads stay in its
    // own game.
    bool Start(EngineProtocolScheduler& scheduler);

    // A level is being loaded, or another session starts.
    void ForgetAll() { reloaded.clear(); }

private:
    // one press reloads every gun at once (a CompoundGun's each): they go to the server together, at the start of
    // the next frame
    void OnReload(int gunId);
    void SendReloads();
    void OnAnswer(const GunReloadAnswer& answer);

    ClientSession& session;
    EngineProtocolScheduler* scheduler = nullptr;
    GunReloadListener listener;
    std::set<int> reloaded;  // this frame's (SendReloads)
    EngineProtocolScheduler::Handle sendTask = 0;
};
