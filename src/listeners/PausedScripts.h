// PausedScripts.h
//
// host: the scripts paused at a message box (EngineGame::SetScriptPausing: SceneListener's asker answered
// PauseScriptAnswer), each kept with its run under its pause key while the server's game goes on, until Resume runs
// the rest of it from the box with the player's answer (EngineGame::ResumeScript: SceneListener takes the run back,
// TakeResumed) or Drop forgets it. Game thread only.

#pragma once

#include "listeners/ScriptRun.h"

#include <cstdint>
#include <map>
#include <optional>

class PausedScripts
{
public:
    PausedScripts() = delete;

    // The key the next pause gets (SceneListener::ScriptMessageBox::pauseKey); ClaimKey takes it once a box pauses.
    static int GetNextKey() { return nextKey; }
    static void ClaimKey() { ++nextKey; }

    // A run paused at its box (script: EngineGame::ResumeScript's number).
    static void Park(int pauseKey, std::int32_t script, RunningScript running);
    // The paused script goes on from its box, the box answering answer (added to the run's answers: the players' games
    // run the script whole with every answer). False: no such paused script, or its trigger is gone (dropped; logged).
    static bool Resume(int pauseKey, std::int8_t answer);
    // The paused script is forgotten, the rest of it not run.
    static void Drop(int pauseKey);
    // SceneListener, as Resume's script goes on: its run (nothing: not one Resume runs).
    static std::optional<RunningScript> TakeResumed(std::int32_t script);
    // A shared run (not personal, not requested) of that trigger waits paused.
    static bool HasSharedRun(int triggerObjectId);
    // A level is being loaded: EngineProtocol drops the scripts with it.
    static void Forget() { paused.clear(); }

private:
    struct Paused
    {
        std::int32_t script = 0;
        RunningScript running;
    };
    static inline std::map<int, Paused> paused;  // by pause key
    static inline int nextKey = 1;
    static inline std::map<std::int32_t, int> resuming;  // Resume's script -> its pause key, while it runs
};
