// TownStoragesListener.h
//
// The repositories an object was put into or taken out of (ObjectRepositoryChangedEvent: a
// truck, cabin, gun ... bought from a town's storage or sold into it, a co-op copy put there),
// collected for TakeChanged (once a tick): TownStoragesManager sends a host's town whose storage
// is among them - no storage is read on a timer.

#pragma once

#include "listeners/EngineListener.h"

#include <cstdint>
#include <set>
#include <utility>

class TownStoragesListener : public EngineListener
{
public:
    // Registers the event. False when it is not available (logged by EngineProtocol).
    bool Start();

    // The repositories (engine addresses, compare only) changed since the last call.
    std::set<std::uintptr_t> TakeChanged() { return std::exchange(changed, {}); }

private:
    void OnObjectRepositoryChanged(const ObjectRepositoryChangedEvent& event);

    // Game thread: the engine raises it on it, and the mod reads it on its ticks.
    std::set<std::uintptr_t> changed;
};
