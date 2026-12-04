// ServerPersonalTriggers.h
//
// The players' personal triggers (configuration/TriggersMap), each player's in its own context
// (PersonalTriggerContexts): what a client's game reports is run only as the context allows (Accept); what a
// personal run of a player activates or deactivates is that player's (OnRun: ScriptRun's
// personalActivations); a personal trigger with a time period that waits in a player's context is timed here, per
// player, and run for that player every period while it waits (the game's own timer fires it so in a game: the
// engine's [trigger] activate), as its client's game cannot be believed about time. A personal trigger the host's
// own game fires by a player's truck (its location's event) runs for that player (AcceptObserved). The run itself is
// the run handler's (CoopMode: PersonalScriptRuns::RunFor).
// The level's player variables (TriggersMap) are each player's own: a personal run of a player reads and writes its
// value (SwapVariables at the run's start and end), the level's value stays for the others.
// A player_ghost trigger's ghost (the ghost handler, ServerTownsManager::SetScriptGhost) ends with the first personal
// run of that player that starts no cutscene while none of its personal cutscenes plays: the run that the cutscene's
// end fired (it puts the truck at its path's end), not one fired on the way (a side's location).
// A personal run's cutscene plays in its player's game alone (SceneListener keeps its calls from the host's game):
// from its start the host takes none of that player's states (the cutscene handlers' controls) and waits for its
// end from that game (OnCutsceneEnded, the cutscene's number as both games count them), at most its length
// (CutsceneTime, from its calls; a later run's items and lines add to it) and the grace, then ends it itself and
// tells that game to end its copy (the cutscene handlers' end sender). Its end raises GE_END_CINEMATIC (or
// GE_SKIP_CINEMATIC, skipped) in that player's context: each personal trigger waiting for it runs for the player.
// Game thread.

#pragma once

#include "server/CutsceneLineReader.h"
#include "listeners/SceneListener.h"
#include "multiplayer/CoopSave.h"
#include "server/PersonalTriggerContexts.h"
#include "tools/EngineProtocolScheduler.h"

#include <chrono>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>

class ServerPersonalTriggers
{
public:
    explicit ServerPersonalTriggers(EngineProtocolScheduler& scheduler) : scheduler(scheduler) {}

    // handler runs the player's personal trigger (by name).
    void SetRunHandler(std::function<void(PlayerId playerId, const std::string& triggerName)> handler)
    {
        runHandler = std::move(handler);
    }
    // The town the player's truck is inside (empty: none).
    void SetTownInside(std::function<std::string(PlayerId playerId)> function) { townInside = std::move(function); }
    // handler makes the player's truck a ghost for its personal script, or not any more (false).
    void SetGhostHandler(std::function<void(PlayerId playerId, bool ghost)> handler) { ghostHandler = std::move(handler); }
    // controls: the player's personal cutscene plays (true) or ended; endSender: the host ended the player's
    // cutscene of that number.
    void SetCutsceneHandlers(std::function<void(PlayerId playerId, bool playing)> controls,
                             std::function<void(PlayerId playerId, std::uint32_t number)> endSender)
    {
        controlsHandler = std::move(controls);
        endSendHandler = std::move(endSender);
    }
    // The player's game tells its personal cutscene of that number ended (skipped: by its skip key).
    void OnCutsceneEnded(PlayerId playerId, std::uint32_t number, bool skipped);

    // A client's game fired its personal trigger by that game event: true when the host runs it for the player.
    bool Accept(PlayerId playerId, const std::string& triggerName, std::int32_t eventId);
    // This game fired the player's personal trigger by its truck (an event of an object the host sees itself): true
    // when it waits in that player's context for that event.
    bool AcceptObserved(PlayerId playerId, const std::string& triggerName, std::int32_t eventId);
    // A personal run of the player starts (true) or ends: the player's own values of the player variables in the
    // game while it runs, the level's back after it.
    void SwapVariables(PlayerId playerId, bool start);
    // A personal run of the player ended (run.personalPlayer).
    void OnRun(const ScriptRun& run);
    // A script that was no personal run activated or deactivated the level's personal trigger: every player's is
    // the level's again.
    void OnLevelActivation(const std::string& triggerName);

    // The player's own state, for the co-op save (CoopSave: SavedPlayer::personal), and back at its join: its triggers'
    // states and its variables' values; its timers start again (its cutscene is not kept: none plays then).
    SavedPersonalState GetState(PlayerId playerId) const;
    void Restore(PlayerId playerId, const SavedPersonalState& state);

    void ForgetPlayer(PlayerId playerId);
    void ForgetAll();

private:
    // the player's timer of the trigger starts (once), when the trigger has a time period
    void StartTimer(PlayerId playerId, const std::string& triggerName);
    void StopTimer(PlayerId playerId, const std::string& triggerName);
    // a personal run of the player gave the cinematic these calls: its cutscene starts, or plays longer
    void AddCutscene(PlayerId playerId, const CutsceneCalls& cutscene);
    // byServer: its longest time passed (its player's game is told)
    void EndCutscene(PlayerId playerId, bool skipped, bool byServer);

    EngineProtocolScheduler& scheduler;
    std::function<void(PlayerId, const std::string&)> runHandler;
    std::function<std::string(PlayerId)> townInside;
    std::function<void(PlayerId, bool)> ghostHandler;
    std::function<void(PlayerId, bool)> controlsHandler;
    std::function<void(PlayerId, std::uint32_t)> endSendHandler;
    struct PlayingCutscene
    {
        std::uint32_t number = 0;
        std::chrono::steady_clock::time_point endsAt;  // its longest end
        EngineProtocolScheduler::Handle deadline = 0;
    };
    std::map<PlayerId, PlayingCutscene> playingCutscenes;
    std::map<PlayerId, std::uint32_t> cutsceneNumbers;  // each player's personal cutscenes since the level's start
    CutsceneLineReader lineReader;
    PersonalTriggerContexts contexts;
    using Value = SavedVariable;
    std::map<std::pair<PlayerId, std::string>, Value> playerValues;  // (player, variable): its own
    std::map<std::string, Value> levelValues;  // the level's, kept while a personal run has the player's
    std::map<std::string, Value> runValues;    // what that run started with (the player's own, else the level's)
    std::map<std::pair<PlayerId, std::string>, EngineProtocolScheduler::Handle> timers;
};
