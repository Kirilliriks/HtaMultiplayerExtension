// DebrisManager.h
//
// The vehicles' debris in co-op: a dying vehicle loses its parts by chance (a wheel flies off, a
// cabin, basket or gun breaks into splinters, a wreck's chassis is blown off), so every game
// would have its own, lying elsewhere - and pushing the loot chests elsewhere. The server's are the
// debris of the game: it sends them (ServerDebrisManager); a client loses no part of its own and takes the server's
// (ClientDebrisManager).
// A breakable object's pieces are debris too (WorldObjectsManager tells them): a not destroyable one knocked loose
// (the object itself falls), a destroyable one's broken model (its members, in the model's order; every game makes the
// same ones as it applies the change).
// Only the server's game removes pieces, by its own dead timers (60 s, [physic-obj] dead-timer): a client's copies
// have none (StopDeadTimer) and go when the server's go (Debris::debrisRemoved). A broken model has a timer of its own
// (EngineCompositeObject, 60 s): a client's is stopped, and the server's removal of a member removes a client's whole
// model, as the model's removal takes every member.

#pragma once

#include "listeners/DebrisListener.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

#include <functional>
#include <memory>
#include <string>
#include <utility>

class SyncInspector;

class DebrisManager
{
public:
    // A vehicle of this game as every game knows it (None: one the clients do not know).
    using ShareVehicleFunction = std::function<SharedVehicleReference(int objectId)>;
    // This game's vehicle a reference names (-1: none).
    using FindVehicleFunction = std::function<int(const SharedVehicleReference& reference)>;

    explicit DebrisManager(Session& session) : session(session) {}
    virtual ~DebrisManager() = default;

    // Listens to the losses. False when it cannot: then every game has its own debris.
    bool Start();
    void SetVehicles(ShareVehicleFunction share, FindVehicleFunction find);
    // Once a tick, before the server's scene events are applied.
    void Update(double now);
    // A level is being loaded, or another session starts.
    virtual void ForgetAll();
    // Told of what this system catches differing from the server's (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }

protected:
    virtual void UpdateRole(double now) = 0;
    static std::string DescribeLoss(const ScenePartLoss& loss);

    Session& session;
    std::shared_ptr<SyncInspector> syncInspector;
    bool started = false;
    DebrisListener listener;
    ShareVehicleFunction shareVehicle;
    FindVehicleFunction findVehicle;
};
