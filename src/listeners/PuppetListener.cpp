// PuppetListener.cpp

#include "listeners/PuppetListener.h"

#include "logging/Log.h"
#include "objects/EngineObject.h"

bool PuppetListener::Start()
{
    const bool orders = RegisterListener<&PuppetListener::OnVehicleDestination>();
    const bool teams = RegisterListener<&PuppetListener::OnTeamDecisionStep>();
    const bool fire = RegisterListener<&PuppetListener::OnVehicleAiFire>();
    const bool headlights = RegisterListener<&PuppetListener::OnVehicleHeadlights>();
    const bool horn = RegisterListener<&PuppetListener::OnVehicleHorn>();
    const bool customControl = RegisterListener<&PuppetListener::OnVehicleCustomControl>();
    const bool radio = RegisterListener<&PuppetListener::OnRadioFirstSee>();
    return orders && teams && fire && headlights && horn && customControl && radio;
}

void PuppetListener::IgnoreOrders(int vehicleObjectId)
{
    const std::lock_guard lock(mutex);
    ignoredVehicles.insert(vehicleObjectId);
    anyIgnored = true;
}

void PuppetListener::AcceptOrders(int vehicleObjectId)
{
    const std::lock_guard lock(mutex);
    ignoredVehicles.erase(vehicleObjectId);
    anyIgnored = !ignoredVehicles.empty() || !ignoredTeams.empty();
}

void PuppetListener::IgnoreTeam(int teamObjectId)
{
    const std::lock_guard lock(mutex);
    ++ignoredTeams[teamObjectId];
    anyIgnored = true;
}

void PuppetListener::AcceptTeam(int teamObjectId)
{
    const std::lock_guard lock(mutex);
    if (const auto team = ignoredTeams.find(teamObjectId); team != ignoredTeams.end() && --team->second <= 0)
    {
        ignoredTeams.erase(team);
    }
    anyIgnored = !ignoredVehicles.empty() || !ignoredTeams.empty();
}

void PuppetListener::AddPlayerTruck(int vehicleObjectId)
{
    const std::lock_guard lock(mutex);
    playerTrucks.insert(vehicleObjectId);
}

void PuppetListener::AcceptAll()
{
    const std::lock_guard lock(mutex);
    ignoredVehicles.clear();
    ignoredTeams.clear();
    playerTrucks.clear();
    anyIgnored = false;
    radioSilent = false;  // (the player is in no town of the next level yet)
}

EventResult PuppetListener::OnVehicleDestination(const VehicleDestinationEvent& event)
{
    if (!anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    if (!ignoredVehicles.contains(event.objectId))
    {
        return EventResult::Continue;
    }
    ++ignoredOrderCount;
    return EventResult::Block;
}

EventResult PuppetListener::OnVehicleHeadlights(const VehicleHeadlightsEvent& event)
{
    if (!anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    return ignoredVehicles.contains(event.objectId) ? EventResult::Block : EventResult::Continue;
}

EventResult PuppetListener::OnVehicleHorn(const VehicleHornEvent& event)
{
    if (!anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    return ignoredVehicles.contains(event.objectId) ? EventResult::Block : EventResult::Continue;
}

EventResult PuppetListener::OnRadioFirstSee(const RadioFirstSeeEvent& event)
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    const EngineObject* const observer = EngineObject::Find(event.observerObjectId);
    const EngineObject* const seen = EngineObject::Find(event.seenObjectId);
    Log::Write("diagnostic: radio: {} '{}' first sees {} '{}'", event.observerObjectId,
               observer != nullptr ? observer->GetName() : std::string_view(), event.seenObjectId,
               seen != nullptr ? seen->GetName() : std::string_view());
#endif
    if (radioSilent.load(std::memory_order_relaxed))
    {
        return EventResult::Block;
    }
    const std::lock_guard lock(mutex);
    return ignoredVehicles.contains(event.observerObjectId) || ignoredTeams.contains(event.observerObjectId) ||
                   playerTrucks.contains(event.seenObjectId)
               ? EventResult::Block
               : EventResult::Continue;
}

EventResult PuppetListener::OnVehicleCustomControl(const VehicleCustomControlEvent& event)
{
    if (event.enabled != 0 || !anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    if (!ignoredVehicles.contains(event.objectId))
    {
        return EventResult::Continue;
    }
    Log::Write("vehicle {}: a script's SetCustomControlEnabled(false) blocked (a puppet keeps its custom control)",
               event.objectId);
    return EventResult::Block;
}

EventResult PuppetListener::OnTeamDecisionStep(const TeamDecisionStepEvent& event)
{
    if (!anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    if (!ignoredTeams.contains(event.teamObjectId))
    {
        return EventResult::Continue;
    }
    ++skippedStepCount;
    return EventResult::Block;
}

EventResult PuppetListener::OnVehicleAiFire(const VehicleAiFireEvent& event)
{
    if (!anyIgnored.load(std::memory_order_relaxed))
    {
        return EventResult::Continue;
    }
    const std::lock_guard lock(mutex);
    if (!ignoredVehicles.contains(event.objectId))
    {
        return EventResult::Continue;
    }
    if (event.fire != 0)
    {
        ++ignoredFireCount;
    }
    return EventResult::Block;
}
