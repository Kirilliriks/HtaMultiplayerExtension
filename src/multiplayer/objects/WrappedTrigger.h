// WrappedTrigger.h
//
// One of the level's triggers (EngineTrigger) with the options the co-op's triggers map gives it
// (configuration/TriggersMap).

#pragma once

#include "configuration/TriggersMap.h"

#include <string>
#include <string_view>

class WrappedTrigger
{
public:
    // The trigger of that object id; not valid when the object is no trigger.
    explicit WrappedTrigger(int objectId);
    // The level's trigger of that name; not valid when there is none.
    static WrappedTrigger FindByName(std::string_view triggerName);

    bool IsValid() const { return objectId >= 0; }
    int GetId() const { return objectId; }
    const std::string& GetName() const { return name; }
    // One player's own, the player whose game fired it (TriggersMap personal).
    bool IsPersonal() const { return options.personal; }
    // Its run makes the player's truck a ghost (TriggersMap player_ghost).
    bool MakesPlayerGhost() const { return options.playerGhost; }

private:
    int objectId = -1;
    std::string name;
    TriggerOptions options;
};
