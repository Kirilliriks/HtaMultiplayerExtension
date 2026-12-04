// PartDamageListener.cpp

#include "listeners/PartDamageListener.h"

bool PartDamageListener::Start()
{
    const bool level = RegisterListener<&PartDamageListener::OnLevelLoaded>();
    const bool health = RegisterListener<&PartDamageListener::OnVehiclePartHealthChanged>();
    // without these a client's damage for a vehicle not there yet waits for the next one
    RegisterListener<&PartDamageListener::OnVehicleSpawned>();
    RegisterListener<&PartDamageListener::OnVehicleAppearance>();
    RegisterListener<&PartDamageListener::OnVehicleWheelBroken>();
    return level && health;
}

// The old level's objects are gone (object ids start again).
void PartDamageListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    changed.clear();
    hits.clear();
    vehiclesShown = false;
}

void PartDamageListener::OnVehiclePartHealthChanged(const VehiclePartHealthChangedEvent& event)
{
    if (event.vehicleObjectId < 0)
    {
        return;
    }
    changed.insert(event.vehicleObjectId);
    if (event.change == EngineProtocolVehiclePartHealthChange_Hit && event.hit != nullptr && event.slotName != nullptr &&
        event.slotName[0] != '\0')
    {
        hits.push_back({event.vehicleObjectId, event.slotName, event.damageSourceObjectId, *event.hit});
    }
}

EventResult PartDamageListener::OnVehicleWheelBroken(const VehicleWheelBrokenEvent& event)
{
    if (blockWheelBreaks)
    {
        return EventResult::Block;
    }
    changed.insert(event.vehicleObjectId);
    return EventResult::Continue;
}

void PartDamageListener::OnVehicleSpawned([[maybe_unused]] const VehicleSpawnedEvent& event)
{
    vehiclesShown = true;
}

void PartDamageListener::OnVehicleAppearance([[maybe_unused]] const VehicleAppearanceEvent& event)
{
    vehiclesShown = true;
}
