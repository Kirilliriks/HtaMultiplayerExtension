// ScriptQuestions.h
//
// The message boxes of the level's scripts, asked of their players while the server's game goes on: a personal
// trigger's of that player, a shared one's of the story teller (the server's game shows none: nobody reads it). The
// script pauses at the box (SceneListener::PauseScriptAnswer) and the answer runs the rest of it at the next frame's
// start (PausedScripts::Resume): nothing of it runs twice. A box that cannot pause (a script called from the engine's
// C code) ends the run (EndScriptAnswer: its lines before it ran in this game only, as the run left nothing reported):
// the answer runs the trigger again with the answers so far (a personal one for its player, the rerun handler; a
// shared one fired, SceneListener::AnswerNextRun), and a shared trigger whose box waits ends there again. A question
// waits as long as the box stays open in that player's game; it ends with the answer or the player's leave. Nobody to
// ask (no story teller): the script goes on with No.

#pragma once

#include "listeners/SceneListener.h"
#include "network/NetworkProtocol.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <vector>

class EngineProtocolScheduler;
class ServerSession;
class ServerTownsManager;
class VehiclesManager;

class ScriptQuestions
{
public:
    ScriptQuestions(ServerSession& serverSession, ServerTownsManager& towns, const VehiclesManager& vehicles,
                    EngineProtocolScheduler& scheduler)
        : serverSession(serverSession), towns(towns), vehicles(vehicles), scheduler(scheduler)
    {
    }

    // The story teller (NetworkProtocol::UnassignedPlayerId: none).
    void SetStoryTellerReader(std::function<PlayerId()> reader) { storyTellerReader = std::move(reader); }
    // A personal trigger to run again for its player with these answers to its first boxes.
    using Rerun = std::function<void(PlayerId playerId, std::string triggerName, std::vector<std::int8_t> answers)>;
    void SetPersonalRerun(Rerun rerun) { personalRerun = std::move(rerun); }

    // SceneListener's asker: the box asked of its player; PauseScriptAnswer or EndScriptAnswer (asked), or NoAnswer.
    std::int8_t Ask(const SceneListener::ScriptMessageBox& box);
    // The player's answer to a question (MessageBoxAnswer).
    void Answer(std::uint32_t question, std::int32_t answer);
    // That player's personal trigger waits for its answer.
    bool IsAsking(PlayerId playerId, const std::string& triggerName) const;
    // Nothing: every one, unanswered (a level's load); a player who left: its personal ones go, its story ones are
    // answered No (as a box nobody answers).
    void Forget(std::optional<PlayerId> playerId);

private:
    struct Question
    {
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
        bool personal = false;  // a personal trigger's (its player's), else a shared one's (the story teller's)
        std::string triggerName;
        std::vector<std::int8_t> messageBoxAnswers;  // the run's earlier boxes'
        int pauseKey = 0;  // not 0: its script waits paused at the box (PausedScripts::Resume)
    };
    // the paused script goes on with the answer (its player's truck shown out of its town for it), or is dropped
    void Resume(const Question& answered, std::int32_t answer);

    ServerSession& serverSession;
    ServerTownsManager& towns;
    const VehiclesManager& vehicles;
    EngineProtocolScheduler& scheduler;
    std::function<PlayerId()> storyTellerReader;
    Rerun personalRerun;
    std::map<std::uint32_t, Question> questions;  // by the question's number
};
