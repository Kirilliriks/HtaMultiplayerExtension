// AppearanceListener.h
//
// The vehicles whose appearance changed (VehicleAppearanceEvent: a part put on a slot or taken
// off, the skin set), collected for TakeChanged (once a tick): the own truck's appearance goes
// out then (GameMode), and a host's world vehicle's (WorldVehiclesManager) - none is read
// on a timer.

#pragma once

#include "listeners/EngineListener.h"

#include <set>
#include <utility>

class AppearanceListener : public EngineListener
{
public:
    // Registers the event. False when it is not available (logged by EngineProtocol).
    bool Start();

    // The vehicles (object ids) whose appearance changed since the last call.
    std::set<int> TakeChanged() { return std::exchange(changed, {}); }

private:
    void OnVehicleAppearance(const VehicleAppearanceEvent& event);

    // Game thread: the engine raises it on it, and the mod reads it on its ticks.
    std::set<int> changed;
};
