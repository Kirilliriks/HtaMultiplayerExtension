// QuestsListener.cpp

#include "listeners/QuestsListener.h"

#include "logging/Log.h"

namespace
{
    const char* DescribeAction(EngineProtocolQuestAction action)
    {
        switch (action)
        {
        case EngineProtocolQuestAction_Take:
            return "take";
        case EngineProtocolQuestAction_Complete:
            return "complete";
        case EngineProtocolQuestAction_CompleteIfTaken:
            return "complete if taken";
        case EngineProtocolQuestAction_Fail:
            return "fail";
        case EngineProtocolQuestAction_FailIfTaken:
            return "fail if taken";
        case EngineProtocolQuestAction_TimeOut:
            return "time out";
        }
        return "change";
    }
}

bool QuestsListener::Start()
{
    const bool state = RegisterListener<&QuestsListener::OnQuestStateChanged>();
    const bool change = RegisterListener<&QuestsListener::OnQuestChange>();
    const bool script = RegisterListener<&QuestsListener::OnQuestScript>();
    return state && change && script;
}

void QuestsListener::OnQuestStateChanged(const QuestStateChangedEvent& event)
{
    if (event.change == EngineProtocolQuestChangeKind_Loaded)
    {
        // the load's own notifications came first: the whole list says it all
        changes.clear();
        loaded = true;
        return;
    }
    changes.push_back(QuestState::FromApi(event.state));
}

EventResult QuestsListener::OnQuestChange(const QuestChangeEvent& event)
{
    if (!blocking)
    {
        return EventResult::Continue;
    }
    ++blockedChanges;
    Log::Write("quests: '{}' {} not done here (the host's quests count)",
               event.questName != nullptr ? event.questName : "?", DescribeAction(event.action));
    if (event.questName != nullptr && event.action != EngineProtocolQuestAction_TimeOut)
    {
        blockedChangeList.push_back({event.questName, event.action});
    }
    return EventResult::Block;
}

EventResult QuestsListener::OnQuestScript(const QuestScriptEvent& event)
{
    if (!blocking || event.stage != EngineProtocolWorkshopServiceStage_Before)
    {
        return EventResult::Continue;
    }
    ++blockedScripts;
    return EventResult::Block;
}
