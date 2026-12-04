// ScriptQuestions.cpp

#include "server/ScriptQuestions.h"

#include "listeners/PausedScripts.h"
#include "logging/Log.h"
#include "multiplayer/VehiclesManager.h"
#include "multiplayer/objects/WrappedTrigger.h"
#include "objects/EngineTrigger.h"
#include "server/ServerSession.h"
#include "server/ServerTownsManager.h"
#include "tools/EngineProtocolScheduler.h"

#include <algorithm>
#include <utility>

std::int8_t ScriptQuestions::Ask(const SceneListener::ScriptMessageBox& box)
{
    const bool personal = box.personalPlayer >= 0;
    const PlayerId playerId = personal ? static_cast<PlayerId>(box.personalPlayer)
                              : storyTellerReader ? storyTellerReader()
                                                  : NetworkProtocol::UnassignedPlayerId;
    const WrappedTrigger trigger(box.triggerObjectId);
    if (!personal && box.pauseKey == 0 && trigger.IsValid() &&
        std::ranges::any_of(questions, [&](const auto& asked)
                            { return !asked.second.personal && asked.second.triggerName == trigger.GetName(); }))
    {
        return SceneListener::EndScriptAnswer;
    }
    const std::uint32_t question = serverSession.IsStarted() && trigger.IsValid() && playerId != NetworkProtocol::UnassignedPlayerId
                                       ? serverSession.AskMessageBox(playerId, box.messageId, box.pause)
                                       : 0;
    if (question == 0)
    {
        Log::Write("scene: message box {}: nobody to answer it", box.messageId);
        return SceneListener::NoAnswer;
    }
    Log::Write("scene: message box {} of '{}' goes to player {} ('{}'{}): {}", box.messageId, trigger.GetName(), playerId,
               serverSession.GetPlayerName(playerId), personal ? "" : ", the story teller",
               box.pauseKey != 0 ? "its script pauses here" : "its run ends here and runs again with the answer");
    questions[question] = Question{playerId, personal, trigger.GetName(), box.answers, box.pauseKey};
    if (personal)
    {
        // its truck out of a town only while the script runs (the resume or the rerun shows it again)
        towns.EndPersonalScript(playerId, false);
    }
    return box.pauseKey != 0 ? SceneListener::PauseScriptAnswer : SceneListener::EndScriptAnswer;
}

void ScriptQuestions::Answer(std::uint32_t question, std::int32_t answer)
{
    const auto asked = questions.find(question);
    if (asked == questions.end())
    {
        return;
    }
    Question answered = std::move(asked->second);
    questions.erase(asked);
    serverSession.ForgetMessageBox(question);
    if (answered.pauseKey != 0)
    {
        Log::Write("scene: player {} answered {} to '{}': its script goes on", answered.playerId, answer, answered.triggerName);
        // at the next frame's start: an answer may come while a script runs (a player's leave answers No)
        scheduler.RunNextFrame([this, answered, answer] { Resume(answered, answer); });
        return;
    }
    Log::Write("scene: player {} answered {} to '{}': it runs again", answered.playerId, answer, answered.triggerName);
    answered.messageBoxAnswers.push_back(static_cast<std::int8_t>(answer));
    if (answered.personal)
    {
        if (personalRerun)
        {
            personalRerun(answered.playerId, std::move(answered.triggerName), std::move(answered.messageBoxAnswers));
        }
        return;
    }
    const WrappedTrigger trigger = WrappedTrigger::FindByName(answered.triggerName);
    if (EngineTrigger* const engineTrigger = trigger.IsValid() ? EngineTrigger::Find(trigger.GetId()) : nullptr)
    {
        SceneListener::AnswerNextRun(trigger.GetId(), std::move(answered.messageBoxAnswers));
        engineTrigger->Fire();
    }
}

void ScriptQuestions::Resume(const Question& answered, std::int32_t answer)
{
    if (answered.personal && vehicles.FindPuppetObjectId(answered.playerId) < 0)
    {
        // its player left or lost its truck since the answer: the rest is that player's, run for nobody
        Log::Write("scene: '{}' of player {} dropped: the player has no truck here", answered.triggerName, answered.playerId);
        PausedScripts::Drop(answered.pauseKey);
        towns.SetScriptGhost(answered.playerId, false);
        return;
    }
    if (answered.personal)
    {
        towns.ShowForPersonalScript(answered.playerId);
    }
    if (!PausedScripts::Resume(answered.pauseKey, static_cast<std::int8_t>(answer)) && answered.personal)
    {
        towns.EndPersonalScript(answered.playerId, false);
        towns.SetScriptGhost(answered.playerId, false);
    }
}

bool ScriptQuestions::IsAsking(PlayerId playerId, const std::string& triggerName) const
{
    return std::ranges::any_of(questions, [&](const auto& asked)
                               { return asked.second.personal && asked.second.playerId == playerId &&
                                        asked.second.triggerName == triggerName; });
}

void ScriptQuestions::Forget(std::optional<PlayerId> playerId)
{
    std::vector<std::uint32_t> unanswered;
    std::erase_if(questions,
                  [&](auto& asked)
                  {
                      if (playerId && asked.second.playerId != *playerId)
                      {
                          return false;
                      }
                      if (playerId && !asked.second.personal)
                      {
                          unanswered.push_back(asked.first);  // the story goes on with No
                          return false;
                      }
                      serverSession.ForgetMessageBox(asked.first);
                      PausedScripts::Drop(asked.second.pauseKey);
                      return true;
                  });
    for (const std::uint32_t question : unanswered)
    {
        Answer(question, SceneListener::NoAnswer);
    }
}
