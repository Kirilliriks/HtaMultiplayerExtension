// TownJobsListener.h
//
// The towns' jobs (DynamicQuestStatusEvent, DynamicQuestCreateEvent, DynamicQuestFinishEvent), for
// TownJobsManager: whether a job may change its status, be made or end its hunt is asked of the
// decisions it gives, at once (before it is done), and so is what was done after (the answer does
// not count then).

#pragma once

#include "listeners/EngineListener.h"

#include <cstdint>
#include <functional>
#include <utility>

class TownJobsListener : public EngineListener
{
public:
    // Before the job questId changes its status: true lets it, false blocks it. After: it changed.
    using StatusDecision = std::function<bool(int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before)>;
    // Before a job of this type is made: true lets it, false blocks it. After: questId is the new
    // one (-1: the game could not make it).
    using CreateDecision = std::function<bool(int type, int targetId, int hirerId, int questId, bool before)>;
    // Before a hunt's time is over (it is done and pays): true lets it, false blocks it. After: it
    // ended.
    using FinishDecision = std::function<bool(int questId, bool before)>;

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetStatusDecision(StatusDecision decision) { statusDecision = std::move(decision); }
    void SetCreateDecision(CreateDecision decision) { createDecision = std::move(decision); }
    void SetFinishDecision(FinishDecision decision) { finishDecision = std::move(decision); }

private:
    EventResult OnStatus(const DynamicQuestStatusEvent& event);
    EventResult OnCreate(const DynamicQuestCreateEvent& event);
    EventResult OnFinish(const DynamicQuestFinishEvent& event);

    // Game thread: the engine raises them on it.
    StatusDecision statusDecision;
    CreateDecision createDecision;
    FinishDecision finishDecision;
};
