// TriggerZones.h
//
// The level's locations a trigger listens to with GE_OBJECT_ENTERS_LOCATION (its triggers.xml
// <event eventid="GE_OBJECT_ENTERS_LOCATION" ObjName="<location>"/>). A location raises that event for
// every object that enters it (EngineLocation), so a truck put inside one fires the trigger as it
// appears there and the trigger's script runs for a truck no player drove in. The co-op puts no truck
// into one: not a new or returning player's truck, not a ghost moved off another truck, not a truck
// moved off what a cutscene or a script put on it. Only triggers that can fire count: waiting, or
// fired and about to run (a deactivated one ignores its events); the scripts activate and
// deactivate them as the story goes, so the zones are read when asked.

#pragma once

#include "math/MathTypes.h"

#include <string>
#include <string_view>
#include <vector>

class TriggerZones
{
public:
    // The zones of the triggers ready to fire now. A location that holds truckObjectId already
    // raises nothing for it again (it entered before): such a location does not count (-1: a truck
    // still to come). heldTriggers: triggers whose fire is held to run once later whoever else enters
    // (the lobby's, SceneListener's deferred ones): their locations count only for another trigger.
    static TriggerZones FindReadyToFire(int truckObjectId = -1, const std::vector<int>& heldTriggers = {});

    // The location a truck at that place would touch (its body reaches TruckRadius metres from its
    // centre); empty: none.
    std::string_view FindAt(const Vector3& place) const;
    bool Contains(const Vector3& place) const { return !FindAt(place).empty(); }

    static constexpr float TruckRadius = 3.0f;  // m: the free place checks' truck-sized probe

private:
    struct Zone
    {
        std::string locationName;
        Vector3 center;
        float radius = 0.0f;
    };

    std::vector<Zone> zones;
};
