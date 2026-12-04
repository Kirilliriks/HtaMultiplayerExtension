// PersonalScriptRuns.h
//
// host: a personal trigger (WrappedTrigger::IsPersonal, the triggers map) run for one player (RunFor). While its
// script runs, the game's player truck and money are that player's (MainPlayerBorrower: Lua GetPlayerVehicle,
// GetPlayerMoney, AddPlayerMoney) and so are the story variables (the variables swap); the level's trigger keeps the
// state it had before the run (the player's own state is ServerPersonalTriggers'). SceneListener begins and ends each
// such run around its script, also around a pause at a message box (PausedScripts). Game thread, but for the setters.

#pragma once

#include "listeners/ScriptRun.h"

#include <cstdint>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string_view>
#include <vector>

class PersonalScriptRuns
{
public:
    PersonalScriptRuns() = delete;

    // The truck and the money of a player for a run for it; nothing: it has none here.
    struct PlayerMain
    {
        int truckId = -1;
        std::int32_t money = 0;
    };
    using PlayerMainReader = std::function<std::optional<PlayerMain>(int playerId)>;
    static void SetPlayerMainReader(PlayerMainReader reader);
    // A run paused at its box gives its player the money it left (what it paid before the box is no more the player's
    // to spend while the box waits); its resume lends the player's money then.
    static void SetMoneyWriter(std::function<void(int playerId, std::int32_t money)> writer);
    // swap is told at a run's start or resume (true) and at its end or pause (false): the player's own story variables.
    static void SetVariablesSwap(std::function<void(int playerId, bool start)> swap);

    // The personal trigger (object id) runs its script on its next update for that player; its first message boxes
    // answer messageBoxAnswers (in their order), the next ones go to SceneListener's asker. False when that object is
    // not a trigger, or a run of it for a player waits for that update already.
    static bool RunFor(int triggerObjectId, int playerId, std::vector<std::int8_t> messageBoxAnswers = {});

    // SceneListener, as the trigger's script starts: the run RunFor asked of it, taken (nothing: none).
    struct Request
    {
        int playerId = -1;
        std::vector<std::int8_t> messageBoxAnswers;
        int stateBefore = 0;  // the level's trigger's (EngineTrigger::State)
    };
    static std::optional<Request> Take(int triggerObjectId);
    // The run's player's truck, money and variables as the game's player's (its start, its resume).
    static void Begin(RunningScript& running, std::string_view triggerName);
    // ... given back (its end, its pause: paused, the money goes to the player's record), the level's trigger's
    // state as before the run: the money the run left (-1: not known).
    static std::int32_t End(RunningScript& running, bool paused);

    // A level is being loaded: the runs asked for are forgotten.
    static void Forget();

private:
    static inline std::mutex mutex;  // everything below
    static inline std::map<int, Request> requests;  // RunFor's, by object id
    static inline PlayerMainReader playerMainReader;
    static inline std::function<void(int, std::int32_t)> moneyWriter;
    static inline std::function<void(int, bool)> variablesSwap;
};
