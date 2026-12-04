// TownJobsListener.cpp

#include "listeners/TownJobsListener.h"

bool TownJobsListener::Start()
{
    const bool status = RegisterListener<&TownJobsListener::OnStatus>();
    const bool create = RegisterListener<&TownJobsListener::OnCreate>();
    const bool finish = RegisterListener<&TownJobsListener::OnFinish>();
    return status && create && finish;
}

EventResult TownJobsListener::OnStatus(const DynamicQuestStatusEvent& event)
{
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    const bool allowed = !statusDecision || statusDecision(event.questId, event.oldStatus, event.newStatus, before);
    return before && !allowed ? EventResult::Block : EventResult::Continue;
}

EventResult TownJobsListener::OnCreate(const DynamicQuestCreateEvent& event)
{
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    const bool allowed =
        !createDecision || createDecision(event.type, event.targetId, event.hirerId, event.questId, before);
    return before && !allowed ? EventResult::Block : EventResult::Continue;
}

EventResult TownJobsListener::OnFinish(const DynamicQuestFinishEvent& event)
{
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    const bool allowed = !finishDecision || finishDecision(event.questId, before);
    return before && !allowed ? EventResult::Block : EventResult::Continue;
}
