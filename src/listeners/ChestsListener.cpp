// ChestsListener.cpp

#include "listeners/ChestsListener.h"

#include "logging/Log.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"

bool ChestsListener::Start()
{
    const bool level = RegisterListener<&ChestsListener::OnLevelLoaded>();
    const bool created = RegisterListener<&ChestsListener::OnObjectCreated>();
    const bool removal = RegisterListener<&ChestsListener::OnObjectRemoved>();
    const bool drop = RegisterListener<&ChestsListener::OnVehicleDropChest>();
    const bool moved = RegisterListener<&ChestsListener::OnPhysicsObjectMoved>();
    const bool items = RegisterListener<&ChestsListener::OnObjectRepositoryChanged>();
    return level && created && removal && drop && moved && items;
}

// The old level's objects are gone (object ids start again).
void ChestsListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    chests.clear();
    created.clear();
    removed.clear();
    moves.clear();
    itemsChanged = false;
}

void ChestsListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    const EngineObject* const object = EngineObject::Find(event.objectId);
    if (object == nullptr || !object->IsKindOf(EngineClasses::Chest))
    {
        return;
    }
    chests.insert(event.objectId);
    // the host's (and single player's): their moves go to the clients; a client's copies follow them
    const EnginePhysicObject* const physicObject = object->As<EnginePhysicObject>();
    if (!blocking && (physicObject == nullptr || !physicObject->WatchMoves(true)))
    {
        Log::Write("chests: the moves of chest {} cannot be followed", event.objectId);
    }
    if (!creatingOwn)
    {
        created.push_back(event.objectId);
    }
}

void ChestsListener::OnObjectRemoved(const ObjectRemovedEvent& event)
{
    if (chests.erase(event.objectId) != 0)
    {
        removed.push_back(event.objectId);
        moves.erase(event.objectId);
    }
    // an item removed while it lay in a chest (the event comes while the object still exists)
    else if (const EngineObject* const object = EngineObject::Find(event.objectId);
             object != nullptr && chests.contains(object->GetParentId()))
    {
        itemsChanged = true;
    }
}

// Whichever object and repositories: which chest an item counts for is read from the game (EngineObject::GetChestId),
// and an item put into a chest gets the chest as its parent only after it lies in its repository.
void ChestsListener::OnObjectRepositoryChanged([[maybe_unused]] const ObjectRepositoryChangedEvent& event)
{
    itemsChanged = true;
}

void ChestsListener::OnPhysicsObjectMoved(const PhysicsObjectMovedEvent& event)
{
    if (!chests.contains(event.objectId))
    {
        return;
    }
    moves[event.objectId] = {{event.position[0], event.position[1], event.position[2]},
                             {event.rotation[0], event.rotation[1], event.rotation[2], event.rotation[3]},
                             {event.linearVelocity[0], event.linearVelocity[1], event.linearVelocity[2]},
                             {event.angularVelocity[0], event.angularVelocity[1], event.angularVelocity[2]},
                             event.moving != 0};
}

EventResult ChestsListener::OnVehicleDropChest(VehicleDropChestEvent& event)
{
    if (!blocking)
    {
        if (keepsGuns && keepsGuns(event.objectId))
        {
            event.keepGuns = 1;
        }
        return EventResult::Continue;
    }
    ++blockedCount;
    return EventResult::Block;
}
