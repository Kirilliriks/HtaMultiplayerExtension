// StaticAutoGunsListener.cpp

#include "listeners/StaticAutoGunsListener.h"

#include "logging/Log.h"
#include "objects/EngineStaticAutoGun.h"

bool StaticAutoGunsListener::Start()
{
    const bool level = RegisterListener<&StaticAutoGunsListener::OnLevelLoaded>();
    const bool creation = RegisterListener<&StaticAutoGunsListener::OnObjectCreated>();
    const bool removal = RegisterListener<&StaticAutoGunsListener::OnObjectRemoved>();
    const bool damage = RegisterListener<&StaticAutoGunsListener::OnDamage>();
    const bool death = RegisterListener<&StaticAutoGunsListener::OnDestroyed>();
    const bool aim = RegisterListener<&StaticAutoGunsListener::OnGunTarget>();
    if (!(level && creation && removal && damage && death && aim))
    {
        UnregisterListeners();  // half of them would control turrets that nothing then drives
        return false;
    }
    return true;
}

// The old level's objects are gone (object ids start again).
void StaticAutoGunsListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    turrets.clear();
    created.clear();
    removed.clear();
    changed.clear();
    gunAims.clear();
    levelLoaded = true;
}

// A client's turret does nothing of its own from its first update: the host's aims drive it.
void StaticAutoGunsListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    EngineStaticAutoGun* const turret = event.interfaceObject == 0 ? EngineStaticAutoGun::Find(event.objectId) : nullptr;
    if (turret == nullptr)
    {
        return;
    }
    turrets.insert(event.objectId);
    created.push_back(event.objectId);
    if (controlling && controlling() && !turret->SetControlled(true))
    {
        Log::Write("turrets: turret {} not controlled: it aims and fires on its own", event.objectId);
    }
}

void StaticAutoGunsListener::OnObjectRemoved(const ObjectRemovedEvent& event)
{
    if (turrets.erase(event.objectId) > 0)
    {
        removed.push_back(event.objectId);
        changed.erase(event.objectId);
    }
}

EventResult StaticAutoGunsListener::OnDamage(const StaticAutoGunDamageEvent& event)
{
    if (controlling && controlling())
    {
        return EventResult::Block;  // the host's game decides its health
    }
    changed.insert(event.objectId);
    return EventResult::Continue;
}

void StaticAutoGunsListener::OnDestroyed(const StaticAutoGunDestroyedEvent& event)
{
    changed.insert(event.objectId);
}

void StaticAutoGunsListener::OnGunTarget(const GunTargetEvent& event)
{
    gunAims[event.objectId] = {event.x, event.y, event.z};
}
