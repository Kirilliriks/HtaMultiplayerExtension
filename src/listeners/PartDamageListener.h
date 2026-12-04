// PartDamageListener.h
//
// The vehicles' part damage, for PartDamageManager: the vehicles whose parts' health changed
// (VehiclePartHealthChangedEvent: a hit on a part - its group lost health, it got a bullet hole -
// or a part's own health set: damage, a repair), collected for TakeChanged (once a tick): the host
// reads only those, so engine state is not polled; the hits themselves, in their order
// (TakeHits: what the part took and what did it, for the clients to repeat); and the vehicles that appeared or
// got a part (VehicleSpawnedEvent, VehicleAppearanceEvent), for a client's damage that waits for
// its vehicle. A level load (LevelLoadedEvent) drops them all.

#pragma once

#include "listeners/EngineListener.h"

#include <set>
#include <string>
#include <utility>
#include <vector>

class PartDamageListener : public EngineListener
{
public:
    // Registers the events. False when the part health changes are not available (logged by
    // EngineProtocol).
    bool Start();

    // A hit on a vehicle's part.
    struct Hit
    {
        int vehicleId = -1;
        std::string slotName;
        int sourceId = -1;  // what did it (-1: unknown)
        EngineProtocolPartHit hit{};
    };

    // The vehicles (object ids) whose parts' health changed since the last call.
    std::set<int> TakeChanged() { return std::exchange(changed, {}); }
    // The hits on vehicles' parts since the last call, in their order.
    std::vector<Hit> TakeHits() { return std::exchange(hits, {}); }
    // On a client the host's game decides which wheels are shot: this game's own stay whole.
    void SetBlockWheelBreaks(bool block) { blockWheelBreaks = block; }
    // Whether a vehicle appeared or got a part since the last call.
    bool TakeVehiclesShown() { return std::exchange(vehiclesShown, false); }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    void OnVehiclePartHealthChanged(const VehiclePartHealthChangedEvent& event);
    void OnVehicleSpawned(const VehicleSpawnedEvent& event);
    void OnVehicleAppearance(const VehicleAppearanceEvent& event);
    EventResult OnVehicleWheelBroken(const VehicleWheelBrokenEvent& event);

    // Game thread: the engine raises them on it, and the manager runs on its ticks.
    std::set<int> changed;
    std::vector<Hit> hits;
    bool vehiclesShown = false;
    bool blockWheelBreaks = false;
};
