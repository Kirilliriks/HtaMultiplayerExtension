// ServerGunReloadsManager.h
//
// The server's part of a client's reload (ClientGunReloadsManager): it reloads the same guns of the client's puppet
// and answers which it could not (their charge full, or no shells left in their pool: the two games differ).

#pragma once

#include "server/ServerSession.h"

class VehiclesManager;

class ServerGunReloadsManager
{
public:
    explicit ServerGunReloadsManager(ServerSession& session) : session(session) {}

    // Takes the clients' reloads from now on.
    void Start(const VehiclesManager& vehiclesManager);

private:
    void ReloadPuppet(const ReceivedGunReload& reload);

    ServerSession& session;
    const VehiclesManager* vehiclesManager = nullptr;
};
