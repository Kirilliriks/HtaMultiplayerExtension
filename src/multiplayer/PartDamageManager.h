// PartDamageManager.h
//
// The damage the vehicles show in co-op: each part (chassis, cabin, basket, guns) has its own
// health and, apart from it, the breakable groups of its model, each with its own health and the
// visual state that health picks (a dented door, a torn-off fender). A client blocks the hits of
// other vehicles on its own (ClientMode's damage filter), so the server's damage is the damage
// of the game, like its health, fuel and ammunition: the server sends it (ServerPartDamageManager), a client repeats
// it (ClientPartDamageManager). A part whose model has another number of groups here (another part on its slot) is
// left alone. The shot wheels (a look only: the vehicle drives and collides as before) are the server's too.

#pragma once

#include "listeners/PartDamageListener.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

#include <functional>
#include <memory>
#include <utility>
#include <vector>

class EngineVehicle;
class SyncInspector;

class PartDamageManager
{
public:
    // A vehicle of this game as every game knows it (None: one the clients do not know).
    using ShareVehicleFunction = std::function<SharedVehicleReference(int objectId)>;
    // This game's vehicle a reference names (-1: none).
    using FindVehicleFunction = std::function<int(const SharedVehicleReference& reference)>;

    explicit PartDamageManager(Session& session) : session(session) {}
    virtual ~PartDamageManager() = default;

    // Listens to the part health changes. False when it cannot: then every game shows its own damage.
    bool Start();
    void SetVehicles(ShareVehicleFunction share, FindVehicleFunction find);
    // Told of a hit's source this game does not have, when there is one (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }
    // Once a tick, before the server's scene events are applied.
    void Update(double now);
    // A level is being loaded, or another session starts.
    virtual void ForgetAll();

protected:
    // A part as this game's vehicle has it.
    struct ReadPart
    {
        ScenePartDamage damage;
        bool damaged = false;  // below its maximum: the part's health or a group's
    };

    virtual void UpdateRole() = 0;
    static std::vector<ReadPart> ReadParts(const EngineVehicle& vehicle);

    Session& session;
    bool started = false;
    PartDamageListener listener;
    ShareVehicleFunction shareVehicle;
    FindVehicleFunction findVehicle;
    std::shared_ptr<SyncInspector> syncInspector;
    double lastNow = 0.0;
};
