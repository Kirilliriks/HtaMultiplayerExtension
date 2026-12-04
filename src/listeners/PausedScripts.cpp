// PausedScripts.cpp

#include "listeners/PausedScripts.h"

#include "multiplayer/objects/WrappedTrigger.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <utility>

void PausedScripts::Park(int pauseKey, std::int32_t script, RunningScript running)
{
    paused.insert_or_assign(pauseKey, Paused{script, std::move(running)});
}

bool PausedScripts::Resume(int pauseKey, std::int8_t answer)
{
    const auto found = paused.find(pauseKey);
    if (found == paused.end())
    {
        return false;
    }
    const std::int32_t script = found->second.script;
    found->second.running.answers.push_back(answer);
    ++found->second.running.nextAnswer;
    resuming[script] = pauseKey;
    const bool resumed = EngineGame::ResumeScript(script, answer);
    resuming.erase(script);
    if (!resumed)
    {
        // (TakeResumed took the run when the script went on: what is left is a script that did not)
        if (const auto left = paused.find(pauseKey); left != paused.end())
        {
            Log::Write("scene: '{}' paused at its message box cannot go on (its trigger is gone): dropped",
                       WrappedTrigger(left->second.running.triggerObjectId).GetName());
            paused.erase(left);
        }
    }
    return resumed;
}

void PausedScripts::Drop(int pauseKey)
{
    const auto found = paused.find(pauseKey);
    if (found == paused.end())
    {
        return;
    }
    EngineGame::DropScript(found->second.script);
    paused.erase(found);
}

std::optional<RunningScript> PausedScripts::TakeResumed(std::int32_t script)
{
    const auto key = resuming.find(script);
    const auto found = key != resuming.end() ? paused.find(key->second) : paused.end();
    if (found == paused.end())
    {
        return std::nullopt;
    }
    RunningScript running = std::move(found->second.running);
    paused.erase(found);
    return running;
}

bool PausedScripts::HasSharedRun(int triggerObjectId)
{
    return std::ranges::any_of(paused, [&](const auto& entry)
                               {
                                   const RunningScript& running = entry.second.running;
                                   return running.triggerObjectId == triggerObjectId && running.personalPlayer < 0 &&
                                          !running.requested;
                               });
}
