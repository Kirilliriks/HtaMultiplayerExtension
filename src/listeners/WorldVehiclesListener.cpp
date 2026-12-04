// WorldVehiclesListener.cpp

#include "listeners/WorldVehiclesListener.h"

#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineVehicle.h"

#include <algorithm>

namespace
{
    constexpr int NotCreated = -1;  // what CreateNewObject returns when it cannot create
}

WorldVehiclesListener::Events WorldVehiclesListener::events;

WorldVehiclesListener::ScriptScope::ScriptScope(std::vector<std::string> allowedVehicles)
    : outer(scriptScope), allowed(std::move(allowedVehicles))
{
    scriptScope = this;
}

WorldVehiclesListener::ScriptScope::~ScriptScope()
{
    scriptScope = outer;
}

bool WorldVehiclesListener::Start()
{
    bool all = RegisterListener<&WorldVehiclesListener::OnObjectCreating>();
    all = RegisterListener<&WorldVehiclesListener::OnObjectCreated>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnVehicleSpawned>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnVehicleRemoved>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnObjectRepositoryChanged>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnObjectParentChanged>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnWandererSpawn>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnSettlementVehicleSpawn>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnInfectionZoneUpdate>() && all;
    all = RegisterListener<&WorldVehiclesListener::OnGunTarget>() && all;
    return all;
}

void WorldVehiclesListener::BlockVehicleCreation(bool block, int newAllowedBelong)
{
    allowedBelong = newAllowedBelong;
    blockingVehicleCreation = block;
}

void WorldVehiclesListener::SetExistingScriptVehicles(std::map<std::string, int> objectIdsByName)
{
    existingScriptVehicles = std::move(objectIdsByName);
}

WorldVehiclesListener::Events WorldVehiclesListener::TakeEvents()
{
    Events taken;
    {
        const std::lock_guard lock(mutex);
        std::swap(taken, events);
    }
    taken.skippedWandererSpawns = skippedWandererSpawns.exchange(0);
    taken.skippedSettlementSpawns = skippedSettlementSpawns.exchange(0);
    return taken;
}

std::map<int, Vector3> WorldVehiclesListener::TakeGunTargets()
{
    std::map<int, Vector3> taken;
    const std::lock_guard lock(gunTargetsMutex);
    taken.swap(gunTargets);
    return taken;
}

void WorldVehiclesListener::Forget()
{
    {
        const std::lock_guard lock(mutex);
        ownObjectIds.clear();
        interfaceObjectIds.clear();
    }
    existingScriptVehicles.clear();
    TakeGunTargets();
}

// Runs inside the engine, possibly in the middle of loading a level.
EventResult WorldVehiclesListener::OnObjectCreating(ObjectCreatingEvent& event)
{
    if (ownCreationDepth > 0 || event.fromScript == 0 || (!blockingVehicleCreation && scriptScope == nullptr) ||
        !EnginePrototype::IsKindOf(event.prototypeId, EngineClasses::Vehicle))
    {
        return EventResult::Continue;
    }
    const ScriptVehicle requested{event.objectName, event.prototypeId};
    if (scriptScope != nullptr)
    {
        if (const int existingObjectId = TakeExistingScriptVehicle(requested); existingObjectId >= 0)
        {
            scriptScope->reused.push_back(requested);
            event.resultObjectId = existingObjectId;
            return EventResult::Block;
        }
    }
    if (blockingVehicleCreation && event.belong != allowedBelong && !TakeAllowedScriptVehicle(requested.objectName))
    {
        BlockedVehicle blocked{requested.objectName, requested.prototypeId, event.belong};
        const std::lock_guard lock(mutex);
        events.blocked.push_back(std::move(blocked));
        event.resultObjectId = NotCreated;
        return EventResult::Block;
    }
    if (scriptScope != nullptr)
    {
        scriptScope->creating.push_back(requested);  // created when its ObjectCreatedEvent comes
    }
    return EventResult::Continue;
}

void WorldVehiclesListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    if (ownCreationDepth > 0)
    {
        const std::lock_guard lock(mutex);
        ownObjectIds.insert(event.objectId);
        return;
    }
    if (scriptScope == nullptr || event.source != EngineProtocolObjectSource_Created || scriptScope->creating.empty())
    {
        return;
    }
    // the vehicle's own parts are created inside its creation: matched by name and prototype
    const ScriptVehicle vehicle{event.objectName, event.prototypeId};
    std::vector<ScriptVehicle>& creating = scriptScope->creating;
    if (const auto match = std::ranges::find(creating, vehicle); match != creating.end())
    {
        creating.erase(match);
        scriptScope->created.push_back(vehicle);
    }
}

void WorldVehiclesListener::OnVehicleSpawned(const VehicleSpawnedEvent& event)
{
    const std::lock_guard lock(mutex);
    if (event.interfaceObject != 0)
    {
        interfaceObjectIds.insert(event.objectId);
        return;
    }
    if (!ownObjectIds.contains(event.objectId))
    {
        events.created.push_back(event.objectId);
    }
}

void WorldVehiclesListener::OnVehicleRemoved(const VehicleRemovedEvent& event)
{
    const std::lock_guard lock(mutex);
    if (ownObjectIds.erase(event.objectId) != 0 || interfaceObjectIds.erase(event.objectId) != 0)
    {
        return;
    }
    // created and deleted again since the last TakeEvents: neither is reported
    if (const auto created = std::ranges::find(events.created, event.objectId); created != events.created.end())
    {
        events.created.erase(created);
        return;
    }
    events.removed.push_back(event.objectId);
    if (const EngineVehicle* const vehicle = EngineVehicle::Find(event.objectId); vehicle != nullptr && vehicle->IsDead())
    {
        events.deaths[event.objectId] = {vehicle->GetLastDamageSource(), static_cast<std::uint8_t>(vehicle->GetDeathKind())};
    }
}

// A vehicle in a repository is kept for a window (a workshop's truck for sale), not in the world:
// it leaves the world as if deleted, and comes back as if created when it is taken out (a truck
// deal gives it to a player).
// A vehicle's parent is its team: a script moved it to another one (or a new vehicle got its first).
void WorldVehiclesListener::OnObjectParentChanged(const ObjectParentChangedEvent& event)
{
    if (event.object == nullptr ||
        !EngineObject::At(reinterpret_cast<std::uintptr_t>(event.object))->IsKindOf(EngineClasses::Vehicle))
    {
        return;
    }
    const std::lock_guard lock(mutex);
    events.reparented.insert(event.objectId);
}

void WorldVehiclesListener::OnObjectRepositoryChanged(const ObjectRepositoryChangedEvent& event)
{
    if ((event.repository != nullptr) == (event.previousRepository != nullptr) || event.object == nullptr ||
        !EngineObject::At(reinterpret_cast<std::uintptr_t>(event.object))->IsKindOf(EngineClasses::Vehicle))
    {
        return;  // moved between repositories, or no vehicle
    }
    const std::lock_guard lock(mutex);
    if (ownObjectIds.contains(event.objectId) || interfaceObjectIds.contains(event.objectId))
    {
        return;
    }
    if (event.repository == nullptr)
    {
        if (ownCreationDepth > 0)
        {
            ownObjectIds.insert(event.objectId);  // taken out by the mod (a truck deal's new puppet)
            return;
        }
        events.created.push_back(event.objectId);
        return;
    }
    // put away since the last TakeEvents: neither is reported
    if (const auto created = std::ranges::find(events.created, event.objectId); created != events.created.end())
    {
        events.created.erase(created);
        return;
    }
    events.removed.push_back(event.objectId);
}

// The caravan manager wants a new caravan / vagabond team: not while blocking.
EventResult WorldVehiclesListener::OnWandererSpawn([[maybe_unused]] const WandererSpawnEvent& event)
{
    if (!blockingVehicleCreation)
    {
        return EventResult::Continue;
    }
    ++skippedWandererSpawns;
    return EventResult::Block;
}

// A settlement wants a truck (a convoy job's caravan, a lair's vehicle): not while blocking. The game
// goes on as when the settlement has no free place.
EventResult WorldVehiclesListener::OnSettlementVehicleSpawn([[maybe_unused]] const SettlementVehicleSpawnEvent& event)
{
    if (!blockingVehicleCreation)
    {
        return EventResult::Continue;
    }
    ++skippedSettlementSpawns;
    return EventResult::Block;
}

// An infection zone's update (every frame): not while blocking. The engine's own spawners do not
// expect a refused creation, so the zone is stopped before it spawns, not inside CreateNewObject.
EventResult WorldVehiclesListener::OnInfectionZoneUpdate([[maybe_unused]] const InfectionZoneUpdateEvent& event)
{
    return blockingVehicleCreation ? EventResult::Block : EventResult::Continue;
}

void WorldVehiclesListener::OnGunTarget(const GunTargetEvent& event)
{
    const std::lock_guard lock(gunTargetsMutex);
    gunTargets.insert_or_assign(event.objectId, Vector3(event.x, event.y, event.z));
}

// The running script may create this vehicle (once): the host's script created it too.
bool WorldVehiclesListener::TakeAllowedScriptVehicle(const std::string& objectName)
{
    if (scriptScope == nullptr)
    {
        return false;
    }
    const auto allowed = std::ranges::find(scriptScope->allowed, objectName);
    if (allowed == scriptScope->allowed.end())
    {
        return false;
    }
    scriptScope->allowed.erase(allowed);
    return true;
}

// The running script may create this vehicle and it is here already (the copy of the host's):
// its object id, or -1. Handing an existing object to CreateNewObject's callers is safe: they
// finish a new object through its one-time flags (already cleared) and set its
// side (the host's, the same).
int WorldVehiclesListener::TakeExistingScriptVehicle(const ScriptVehicle& vehicle)
{
    const auto existing = existingScriptVehicles.find(vehicle.objectName);
    if (existing == existingScriptVehicles.end() || EngineObject::Find(existing->second) == nullptr ||
        !TakeAllowedScriptVehicle(vehicle.objectName))
    {
        return NotCreated;
    }
    return existing->second;
}
