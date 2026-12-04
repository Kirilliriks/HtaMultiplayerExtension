// RelationsListener.h
//
// The sides' tolerances (ToleranceChangeEvent), for RelationsManager: a pair's change done is noted
// with the pair's tolerance then (TakeChanged), and so is every tolerance read again - a level's
// start, a saved game's load (TakeLoaded). Blocking (a co-op client): this game changes no
// tolerance of its own (its scripts', its truck's hits); the host's are written through
// EngineGame::SetTolerance, which raises no event.

#pragma once

#include "listeners/EngineListener.h"
#include "network/packets/SceneEventPackets.h"

#include <utility>
#include <vector>

class RelationsListener : public EngineListener
{
public:
    // Registers the event. False when it is not available (logged by EngineProtocol).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }

    // The pairs changed since the last call, in their order (a pair may come more than once).
    std::vector<SceneTolerance> TakeChanged() { return std::exchange(changed, {}); }
    // True when every tolerance was read again since the last call.
    bool TakeLoaded() { return std::exchange(loaded, false); }
    // The changes blocked since the last call.
    unsigned TakeBlocked() { return std::exchange(blocked, 0); }

private:
    EventResult OnToleranceChange(const ToleranceChangeEvent& event);

    bool blocking = false;
    std::vector<SceneTolerance> changed;
    bool loaded = false;
    unsigned blocked = 0;
};
