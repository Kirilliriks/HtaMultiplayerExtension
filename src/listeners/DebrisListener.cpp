// DebrisListener.cpp

#include "listeners/DebrisListener.h"

#include "logging/Log.h"
#include "objects/EngineClass.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"

bool DebrisListener::Start()
{
    const bool level = RegisterListener<&DebrisListener::OnLevelLoaded>();
    const bool loss = RegisterListener<&DebrisListener::OnVehiclePartLost>();
    const bool created = RegisterListener<&DebrisListener::OnObjectCreated>();
    const bool removal = RegisterListener<&DebrisListener::OnObjectRemoved>();
    const bool moved = RegisterListener<&DebrisListener::OnPhysicsObjectMoved>();
    return level && loss && created && removal && moved;
}

// The old level's objects are gone (object ids start again).
void DebrisListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    openLosses.clear();
    losses.clear();
    debris.clear();
    watched.clear();
    moves.clear();
    removed.clear();
}

EventResult DebrisListener::OnVehiclePartLost(const VehiclePartLostEvent& event)
{
    if (event.stage == EngineProtocolWorkshopServiceStage_Before)
    {
        if (blocking && !losingOwn)
        {
            return EventResult::Block;
        }
        Loss loss;
        loss.vehicleObjectId = event.vehicleObjectId;
        loss.kind = event.loss == EngineProtocolVehiclePartLoss_BlownOff ? ScenePartLoss::Kind::BlownOff
                                                                        : ScenePartLoss::Kind::BrokenOff;
        loss.slotName = event.slotName != nullptr ? event.slotName : "";
        loss.wheelIndex = event.wheelIndex;
        loss.force = event.force;
        openLosses.push_back(std::move(loss));
        return EventResult::Continue;
    }
    if (openLosses.empty())
    {
        return EventResult::Continue;
    }
    Loss loss = std::move(openLosses.back());
    openLosses.pop_back();
    // a wheel broken off flies on as an object of its own (a removed part does not)
    if (loss.kind == ScenePartLoss::Kind::BrokenOff && loss.wheelIndex >= 0 && event.partObjectId >= 0)
    {
        loss.debrisIds.insert(loss.debrisIds.begin(), event.partObjectId);
    }
    debris.insert(loss.debrisIds.begin(), loss.debrisIds.end());
    losses.push_back(std::move(loss));
    return EventResult::Continue;
}

// Within a loss: its splinters (the physics objects it makes).
void DebrisListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    if (openLosses.empty())
    {
        return;
    }
    const EngineObject* const object = EngineObject::Find(event.objectId);
    if (object != nullptr && object->IsKindOf(EngineClasses::PhysicObj))
    {
        openLosses.back().debrisIds.push_back(event.objectId);
    }
}

void DebrisListener::OnObjectRemoved(const ObjectRemovedEvent& event)
{
    if (debris.erase(event.objectId) != 0)
    {
        watched.erase(event.objectId);
        moves.erase(event.objectId);
        removed.push_back(event.objectId);
    }
}

bool DebrisListener::Watch(int objectId)
{
    const EngineObject* const object = EngineObject::Find(objectId);
    const EnginePhysicObject* const physicObject = object != nullptr ? object->As<EnginePhysicObject>() : nullptr;
    if (physicObject == nullptr || !physicObject->WatchMoves(true))
    {
        Log::Write("debris: the moves of object {} cannot be followed", objectId);
        return false;
    }
    watched.insert(objectId);
    debris.insert(objectId);  // its removal is reported too (a breakable object's piece is in no loss)
    return true;
}

void DebrisListener::OnPhysicsObjectMoved(const PhysicsObjectMovedEvent& event)
{
    if (!watched.contains(event.objectId))
    {
        return;
    }
    moves[event.objectId] = {{event.position[0], event.position[1], event.position[2]},
                             {event.rotation[0], event.rotation[1], event.rotation[2], event.rotation[3]},
                             {event.linearVelocity[0], event.linearVelocity[1], event.linearVelocity[2]},
                             {event.angularVelocity[0], event.angularVelocity[1], event.angularVelocity[2]},
                             event.moving != 0};
}
