// ClientDebrisManager.h
//
// A client's debris (DebrisManager): while connected its own vehicles lose no part (DebrisListener blocks the losses);
// it loses the server's (Apply) - the same part of its copy of the vehicle - and takes the objects that loss makes
// here, in their order, as the copies of the server's pieces, which then are where the server's are (a
// PhysicsPuppetController each: the server's moves, interpolated; this game's physics does not move them). A loss of a
// vehicle this game no longer has (it died and was removed here first) is skipped. A vehicle loses its parts as it
// dies, but the news of its death comes after the loss (a world vehicle's with its next state, WorldVehicles; a
// player's truck's with PlayerLives): a loss of a copy still alive here waits for the copy's death (VehicleDestroyed),
// as in the game itself, where only a dying vehicle loses parts (and a living one's CHASSIS cannot be lost at all).
// A breakable object's pieces: it takes the pieces its own application of the server's change made as the copies
// (ApplyBreakable).

#pragma once

#include "client/ClientSession.h"
#include "client/PhysicsCopies.h"
#include "listeners/EngineListener.h"
#include "multiplayer/DebrisManager.h"
#include "multiplayer/WorldObjectsManager.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

class ClientDebrisManager final : public DebrisManager, public EngineListener
{
public:
    explicit ClientDebrisManager(ClientSession& session) : DebrisManager(session), clientSession(session) {}

    // This game's pieces of a breakable object, made by its own application of the server's change
    // (ClientWorldObjectsManager::TakeOwnPieces).
    using OwnPiecesFunction = std::function<std::optional<BreakablePieces>(const std::string& objectName)>;
    void SetOwnPiecesFunction(OwnPiecesFunction take) { takeOwnPieces = std::move(take); }
    // A scene event of the server's debris (Debris).
    void Apply(const SceneEvents::Debris& sceneEvent);
    // This game's copy of a vehicle was destroyed (a world vehicle by ClientWorldVehiclesManager, a player's truck by
    // ClientMode or VehiclesManager): the server's losses that waited for its death are made now.
    void VehicleDestroyed(int vehicleObjectId);
    // This game's copy of a world vehicle is gone: the losses that waited for it are dropped.
    void VehicleGone(int vehicleObjectId);
    // Losses of the server's still wait for that copy's death here (its chassis waits for the game's update that
    // killed it): it must not be removed yet, or the wreck's hull the chassis' loss makes is lost.
    bool HoldsLosses(int vehicleObjectId) const { return pendingLosses.contains(vehicleObjectId); }
    // Listens to the vehicles' health losses: a destroyed copy's chassis, which waits for the game's update that takes
    // its health to 0, is lost after it. False when it cannot: that loss then waits until the copy is gone.
    bool StartDeathWatch() { return RegisterListener<&ClientDebrisManager::OnVehicleHealthLost>(); }

    void ForgetAll() override;

private:
    void UpdateRole(double now) override;
    void UpdateClient(double now);
    void OnVehicleHealthLost(const VehicleHealthLostEvent& event);
    void RemoveCopy(std::int32_t serverObjectId);
    void ApplyLoss(const ScenePartLoss& serverLoss);
    void ApplyPending(int vehicleObjectId);
    void ApplyRest(const SceneDebrisRest& rest);
    void ApplyBreakable(const SceneBreakableDebris& hostDebris);

    ClientSession& clientSession;
    PhysicsCopies physicsCopies;  // the server's pieces' copies here
    std::map<std::int32_t, int> pieceComposites;  // the server's id of a broken model's member -> this game's model
    OwnPiecesFunction takeOwnPieces;
    // this game's vehicle -> the server's losses that wait for its death here
    std::map<int, std::vector<ScenePartLoss>> pendingLosses;
    // this game's vehicles the server's news destroyed (VehicleDestroyed): dead here, whatever their health reads
    // until the game's next update
    std::set<int> destroyedCopies;
    // destroyed copies with waiting losses whose health the game took to 0 since the last update
    std::set<int> killedCopies;
};
