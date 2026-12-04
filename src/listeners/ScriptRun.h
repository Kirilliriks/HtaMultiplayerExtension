// ScriptRun.h
//
// A level's trigger script's run as SceneListener follows it: a RunningScript while it runs (and while it waits
// paused at a message box: PausedScripts), a ScriptRun once it is reported (SceneListener::TakeEvents).

#pragma once

#include "listeners/WorldVehiclesListener.h"
#include "multiplayer/MainPlayerBorrower.h"
#include "math/MathTypes.h"

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <vector>

using ScriptVehicle = WorldVehiclesListener::ScriptVehicle;

// host: what scripts gave the cinematic - its camera items and the cinema panel's lines, in their order: a personal
// run's (none of it plays in the host's game) or a shared cutscene's (CutsceneTime times either by them).
struct CutsceneCalls
{
    struct Item
    {
        float time = 0.0f;
        float fadeInTime = 0.0f;
        float fadeOutTime = 0.0f;
        bool waitWhenStop = false;
    };
    struct Line
    {
        std::int32_t id = 0;
        float delay = 0.0f;
    };
    std::vector<Item> items;
    std::vector<Line> lines;
};

// A personal trigger a personal run activated or deactivated (host).
struct TriggerActivation
{
    std::string triggerName;
    bool active = false;
};

// A script's run as it is reported.
struct ScriptRun
{
    std::string triggerName;
    int triggerObjectId = -1;
    bool requested = false;  // SceneListener::Run asked for it
    bool ran = false;        // false: it has no script (or it failed to compile)
    std::vector<ScriptVehicle> createdVehicles;
    std::vector<ScriptVehicle> reusedVehicles;  // here already: the script got those
    std::vector<std::int8_t> messageBoxAnswers;  // host: of the message boxes it showed, in their order
    int personalPlayer = -1;          // host: a personal trigger's run for this player (PersonalScriptRuns::RunFor)
    std::int32_t personalMoney = -1;  // host: that player's money after it (-1: not known)
    bool startedCutscene = false;     // host, a personal run: it started a cutscene (its camera items, StartCinematic)
    CutsceneCalls cutscene;           // host, a personal run: what it gave the cinematic
    bool movedPlayerTruck = false;    // it moved the game's player truck (not the own one) by MovedTruckDistance
    std::vector<TriggerActivation> personalActivations;  // host, a personal run: that player's, in their order
};

// A reported script while it runs (its trigger's update; scripts may run scripts).
struct RunningScript
{
    const void* trigger = nullptr;
    int triggerObjectId = -1;
    int eventObjectId = -1;
    bool requested = false;
    bool ended = false;  // host: EndScriptAnswer
    std::unique_ptr<WorldVehiclesListener::ScriptScope> scope;
    // the game's player while it runs: client, the story teller's truck; host, a personal run's player's truck and money
    std::unique_ptr<MainPlayerBorrower> mainPlayer;
    std::vector<std::int8_t> answers;  // host: its message boxes' answers; requested: the host's to give
    std::size_t nextAnswer = 0;        // requested: the next one to give
    bool personal = false;             // SceneListener::IsPersonalScriptRunning
    int personalPlayer = -1;           // host: RunFor's player
    bool startedCutscene = false;      // host, a personal run: SceneListener::OnScriptCinematic
    CutsceneCalls cutscene;            // ... its calls
    bool variablesSwapped = false;     // host, a personal run: the variables swap told its start
    std::vector<TriggerActivation> activations;  // host, a personal run: its player's (OnTriggerActivation)
    std::optional<int> stateBefore;    // host, a personal run: the level's trigger's state before it (EngineTrigger::State)
    int playerTruckId = -1;            // the game's player truck while it runs, when not the own one
    std::optional<Vector3> playerTruckPlace;  // ... where it stood at the script's start (or its resume)
    int pauseKey = 0;                  // host: its box paused it (PauseScriptAnswer) under this key
    bool movedBeforePause = false;     // host: it moved the game's player truck before a pause
    // host: what it created and reused before its pause (its scope is closed while it waits: the scopes nest)
    std::vector<ScriptVehicle> createdBeforePause;
    std::vector<ScriptVehicle> reusedBeforePause;
};
