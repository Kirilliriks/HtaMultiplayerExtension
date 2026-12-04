// GunReloadListener.h
//
// The guns reloaded (GunReloadEvent: the player's reload key, a CompoundGun's for each of its
// guns), each told to the reload handler as it starts: a client's reload of its truck's guns goes
// to the server (ClientGunReloadsManager, ServerGunReloadsManager) - the guns are never read on a timer.

#pragma once

#include "listeners/EngineListener.h"

#include <functional>
#include <utility>

class GunReloadListener : public EngineListener
{
public:
    // Registers the event. False when it is not available (logged by EngineProtocol).
    bool Start();

    // handler gets each gun (object id) a reload makes recharge (or fills), as it starts.
    void SetReloadHandler(std::function<void(int gunId)> handler) { reloadHandler = std::move(handler); }

private:
    void OnGunReload(const GunReloadEvent& event);

    std::function<void(int)> reloadHandler;
};
