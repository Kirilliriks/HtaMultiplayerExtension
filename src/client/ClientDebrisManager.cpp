// ClientDebrisManager.cpp

#include "client/ClientDebrisManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "data/VehiclePrototypes.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"
#include "objects/EngineVehicle.h"

#include <format>
#include <string>
#include <utility>

void ClientDebrisManager::ForgetAll()
{
    DebrisManager::ForgetAll();
    physicsCopies.Clear();
    pieceComposites.clear();
    pendingLosses.clear();
    destroyedCopies.clear();
    killedCopies.clear();
}

void ClientDebrisManager::UpdateRole(double now)
{
    listener.SetBlocking(session.IsConnected());
    UpdateClient(now);
}

void ClientDebrisManager::UpdateClient(double now)
{
    physicsCopies.ForgetObjects(listener.TakeRemoved());
    listener.TakeLosses();  // its own (made while not connected) are not the host's
    listener.TakeMoves();   // its pieces are not watched; nothing of this game's moves goes out
    if (!session.IsConnected())
    {
        return;
    }
    // a destroyed copy's chassis waits for the game's update that killed it (OnVehicleHealthLost)
    for (const int vehicleId : std::exchange(killedCopies, {}))
    {
        ApplyPending(vehicleId);
    }
    for (const ReceivedPhysicsMove& received : clientSession.TakePhysicsMoves(PhysicsMove::Kind::Debris))
    {
        physicsCopies.Follow(received);
    }
    physicsCopies.Update(now);
}

// The game's update lowers the health of a copy the server's news destroyed (Destroy sets it through the scripts):
// at 0 its waiting losses are made, after that update (the event comes inside it). ApplyLoss reads the health again:
// another listener may have kept the vehicle alive.
void ClientDebrisManager::OnVehicleHealthLost(const VehicleHealthLostEvent& event)
{
    if (event.healthAfter <= 0.0f && destroyedCopies.contains(event.objectId) && pendingLosses.contains(event.objectId))
    {
        killedCopies.insert(event.objectId);
    }
}

void ClientDebrisManager::Apply(const SceneEvents::Debris& sceneEvent)
{
    for (const ScenePartLoss& loss : sceneEvent.partLosses)
    {
        ApplyLoss(loss);
    }
    for (const SceneBreakableDebris& broken : sceneEvent.breakableDebris)
    {
        ApplyBreakable(broken);
    }
    for (const SceneDebrisRest& rest : sceneEvent.debrisRests)
    {
        ApplyRest(rest);
    }
    for (const std::int32_t serverObjectId : sceneEvent.debrisRemoved)
    {
        RemoveCopy(serverObjectId);
    }
}

void ClientDebrisManager::RemoveCopy(std::int32_t serverObjectId)
{
    int removedId = physicsCopies.Find(serverObjectId);
    if (removedId < 0)
    {
        return;
    }
    // a broken model's member goes with the whole model, as in the host's game (the model's removal removes every
    // member; one member alone is never removed there)
    if (const auto composite = pieceComposites.find(serverObjectId); composite != pieceComposites.end())
    {
        removedId = composite->second;
        pieceComposites.erase(composite);
    }
    if (const EngineObject* const object = EngineObject::Find(removedId); object != nullptr && !object->IsRemoved())
    {
        LuaGame::GetObjectById(removedId).Remove();
    }
    physicsCopies.Remove(serverObjectId);
}

void ClientDebrisManager::VehicleDestroyed(int vehicleObjectId)
{
    destroyedCopies.insert(vehicleObjectId);
    ApplyPending(vehicleObjectId);
}

void ClientDebrisManager::ApplyPending(int vehicleObjectId)
{
    const auto pending = pendingLosses.find(vehicleObjectId);
    if (pending == pendingLosses.end())
    {
        return;
    }
    const std::vector<ScenePartLoss> losses = std::move(pending->second);
    pendingLosses.erase(pending);
    for (const ScenePartLoss& loss : losses)
    {
        ApplyLoss(loss);
    }
}

void ClientDebrisManager::VehicleGone(int vehicleObjectId)
{
    destroyedCopies.erase(vehicleObjectId);
    if (const auto pending = pendingLosses.find(vehicleObjectId); pending != pendingLosses.end())
    {
        Log::Write("debris: vehicle {} is gone before its death here; its {} waiting loss(es) dropped", vehicleObjectId,
                   pending->second.size());
        pendingLosses.erase(pending);
    }
}

// The same part of this game's copy of the vehicle; the objects the loss makes here are the
// copies of the host's, in their order. A copy still alive here waits for the host's news of its
// death, which comes after the loss: from then on (VehicleDestroyed) it is dead here, although the
// game takes its health to 0 only in its next update (Destroy sets it through the scripts) - the
// copy loses at once all but its chassis, which a vehicle keeps until the game killed it.
void ClientDebrisManager::ApplyLoss(const ScenePartLoss& serverLoss)
{
    const int vehicleId = findVehicle ? findVehicle(serverLoss.vehicle) : -1;
    EngineVehicle* const vehicle = vehicleId >= 0 ? EngineVehicle::Find(vehicleId) : nullptr;
    if (vehicle == nullptr)
    {
        Log::Write("debris: the host's vehicle ({} {}) lost its {}, but it is not here", static_cast<int>(serverLoss.vehicle.kind),
                   serverLoss.vehicle.id, DescribeLoss(serverLoss));
        if (syncInspector)
        {
            if (std::optional<std::string> state = syncInspector->ExplainMissingVehicle(serverLoss.vehicle))
            {
                syncInspector->ReportDesync(
                    DesyncReport::PartLossOfUnexistedVehicle(serverLoss.vehicle, DescribeLoss(serverLoss), std::move(*state)));
            }
        }
        return;
    }
    const bool killed = vehicle->GetHealth().value_or(0.0f) <= 0.0f;
    const bool chassis = serverLoss.wheelIndex < 0 && serverLoss.slotName == VehiclePrototypes::ChassisSlot;
    if (!killed && (!destroyedCopies.contains(vehicleId) || chassis))
    {
        Log::Write("debris: vehicle {}: {} waits for its death here", vehicleId, DescribeLoss(serverLoss));
        pendingLosses[vehicleId].push_back(serverLoss);
        return;
    }
    listener.TakeLosses();
    listener.SetLosingOwn(true);
    const bool lost = vehicle->LosePart(serverLoss.slotName, serverLoss.wheelIndex,
                                        serverLoss.kind == ScenePartLoss::Kind::BlownOff
                                            ? EngineProtocolVehiclePartLoss_BlownOff
                                            : EngineProtocolVehiclePartLoss_BrokenOff,
                                        serverLoss.force);
    listener.SetLosingOwn(false);
    const std::vector<DebrisListener::Loss> losses = listener.TakeLosses();
    if (!lost || losses.empty())
    {
        Log::Write("debris: vehicle {} cannot lose its {} as on the host", vehicleId, DescribeLoss(serverLoss));
        return;
    }
    const std::vector<int>& ownIds = losses.back().debrisIds;
    if (ownIds.size() != serverLoss.debrisIds.size())
    {
        Log::Write("debris: vehicle {}: {} made {} piece(s) here, {} on the host", vehicleId, DescribeLoss(serverLoss),
                   ownIds.size(), serverLoss.debrisIds.size());
    }
    for (std::size_t index = 0; index < ownIds.size() && index < serverLoss.debrisIds.size(); ++index)
    {
        // the host removes it (Debris::debrisRemoved): its own timer would remove it at another moment
        if (EnginePhysicObject* const piece = EnginePhysicObject::Find(ownIds[index]))
        {
            piece->StopDeadTimer();
        }
        physicsCopies.Add(serverLoss.debrisIds[index], ownIds[index], std::format("piece {}", ownIds[index]));
    }
}

// The pieces this game's own application of the host's change made (the change came before this event, in the same
// stream) are the copies of the host's, in their order: the broken model's members, or the object itself. The broken
// model's own timer stops: the host's removal removes it (RemoveCopy).
void ClientDebrisManager::ApplyBreakable(const SceneBreakableDebris& hostDebris)
{
    const std::optional<BreakablePieces> own = takeOwnPieces ? takeOwnPieces(hostDebris.objectName) : std::nullopt;
    if (!own)
    {
        Log::Write("debris: '{}' broke into {} piece(s) on the host, none here", hostDebris.objectName,
                   hostDebris.debrisIds.size());
        return;
    }
    if (own->pieceIds.size() != hostDebris.debrisIds.size())
    {
        Log::Write("debris: '{}' broke into {} piece(s) here, {} on the host", hostDebris.objectName, own->pieceIds.size(),
                   hostDebris.debrisIds.size());
    }
    if (EngineCompositeObject* const model = own->compositeId >= 0 ? EngineCompositeObject::Find(own->compositeId) : nullptr)
    {
        model->StopLifetime();
    }
    for (std::size_t index = 0; index < own->pieceIds.size() && index < hostDebris.debrisIds.size(); ++index)
    {
        const std::int32_t serverObjectId = hostDebris.debrisIds[index];
        const int ownId = own->pieceIds[index];
        if (own->compositeId >= 0)
        {
            pieceComposites[serverObjectId] = own->compositeId;
        }
        physicsCopies.Add(serverObjectId, ownId, std::format("piece {}", ownId));
    }
}

// The piece lies where the host's came to rest, unless a later move came.
void ClientDebrisManager::ApplyRest(const SceneDebrisRest& rest)
{
    if (PhysicsPuppetController* const puppet = physicsCopies.TakeLater(rest.serverObjectId, rest.moveSequence))
    {
        puppet->AddRest(rest.position, rest.rotation);
    }
}
