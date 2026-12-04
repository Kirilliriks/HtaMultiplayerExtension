// WorldObjectsListener.cpp

#include "listeners/WorldObjectsListener.h"

#include "objects/EngineClass.h"
#include "objects/EngineSceneObject.h"

bool WorldObjectsListener::Start()
{
    const bool created = RegisterListener<&WorldObjectsListener::OnObjectCreated>();
    const bool removed = RegisterListener<&WorldObjectsListener::OnObjectRemoved>();
    const bool state = RegisterListener<&WorldObjectsListener::OnBreakableObjectState>();
    const bool level = RegisterListener<&WorldObjectsListener::OnLevelLoaded>();
    return created && removed && state && level;
}

int WorldObjectsListener::FindBreakable(const std::string& objectName)
{
    if (!breakableNamesKnown)
    {
        // the names are read once the objects are set up (a saved game's get theirs after the event)
        breakablesByName.clear();
        for (const auto& [objectId, kind] : objects)
        {
            const EngineObject* const object = EngineObject::Find(objectId);
            if (kind == Kind::Breakable && object != nullptr && !object->GetName().empty())
            {
                breakablesByName.emplace(object->GetName(), objectId);
            }
        }
        breakableNamesKnown = true;
    }
    const auto found = breakablesByName.find(objectName);
    return found != breakablesByName.end() ? found->second : -1;
}

// The old level's objects are gone (object ids start again); the new level's are created next.
void WorldObjectsListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    objects.clear();
    breakablesByName.clear();
    breakableNamesKnown = false;
    changes.clear();
    broken.clear();
    pendingName.clear();
}

void WorldObjectsListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    const EngineObject* const object = EngineObject::Find(event.objectId);
    if (object == nullptr)
    {
        return;
    }
    if (!pendingName.empty() && object->IsKindOf(EngineClasses::CompositeObj))
    {
        broken.push_back({std::exchange(pendingName, {}), event.objectId});
        return;
    }
    if (object->As<EngineBreakableObject>() != nullptr)
    {
        objects[event.objectId] = Kind::Breakable;
        breakableNamesKnown = false;
    }
    else if (object->As<EngineDummyObject>() != nullptr)
    {
        objects[event.objectId] = Kind::Dummy;
    }
    else if (object->As<EngineSgNodeObject>() != nullptr)
    {
        objects[event.objectId] = Kind::SgNode;
    }
}

void WorldObjectsListener::OnObjectRemoved(const ObjectRemovedEvent& event)
{
    const auto tracked = objects.find(event.objectId);
    if (tracked == objects.end())
    {
        return;
    }
    if (tracked->second == Kind::Breakable)
    {
        const std::string_view name = EngineObject::At(reinterpret_cast<std::uintptr_t>(event.object))->GetName();
        if (!name.empty())
        {
            if (const auto byName = breakablesByName.find(std::string(name));
                byName != breakablesByName.end() && byName->second == event.objectId)
            {
                breakablesByName.erase(byName);
            }
            if (recording)
            {
                changes.push_back({std::string(name), SceneBreakable::State::Removed});
            }
        }
    }
    objects.erase(tracked);
}

EventResult WorldObjectsListener::OnBreakableObjectState(const BreakableObjectStateEvent& event)
{
    const std::string_view name = EngineObject::At(reinterpret_cast<std::uintptr_t>(event.object))->GetName();
    if (name.empty() || event.state < 0 || event.state > static_cast<int>(SceneBreakable::State::Destroyed))
    {
        return EventResult::Continue;
    }
    if (blocking)
    {
        ++blockedCount;
        return EventResult::Block;
    }
    if (recording)
    {
        changes.push_back({std::string(name), static_cast<SceneBreakable::State>(event.state)});
        // what moves from now on: itself (its own body falls), or the broken model its SetState makes next; a
        // destroyed one that is not destroyable is gone and makes none, so the next broken model is another's
        const EngineBreakableObject* const breakable =
            EngineObject::At(reinterpret_cast<std::uintptr_t>(event.object))->As<EngineBreakableObject>();
        if (breakable != nullptr && event.state == static_cast<int>(SceneBreakable::State::Loose) &&
            !breakable->IsDestroyable())
        {
            broken.push_back({std::string(name), event.objectId});
        }
        else if (breakable != nullptr && breakable->IsDestroyable() &&
                 event.state != static_cast<int>(SceneBreakable::State::Standing))
        {
            pendingName = name;
        }
    }
    return EventResult::Continue;
}
