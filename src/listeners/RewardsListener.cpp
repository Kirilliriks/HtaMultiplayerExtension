// RewardsListener.cpp

#include "listeners/RewardsListener.h"

#include "multiplayer/MainPlayerBorrower.h"

bool RewardsListener::Start()
{
    const bool money = RegisterListener<&RewardsListener::OnPlayerMoneyChange>();
    const bool quests = RegisterListener<&RewardsListener::OnQuestScript>();
    const bool objects = RegisterListener<&RewardsListener::OnObjectCreated>();
    return money && quests && objects;
}

EventResult RewardsListener::OnPlayerMoneyChange(const PlayerMoneyChangeEvent& event)
{
    if (MainPlayerBorrower::IsLendingMoney())
    {
        return EventResult::Continue;  // a routine run with another player's money: its payment, no reward
    }
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    const bool allowed = !moneyDecision || moneyDecision(event.amount, before);
    return before && !allowed ? EventResult::Block : EventResult::Continue;
}

EventResult RewardsListener::OnQuestScript(const QuestScriptEvent& event)
{
    if (questScriptObserver)
    {
        questScriptObserver(event.stage == EngineProtocolWorkshopServiceStage_Before);
    }
    return EventResult::Continue;
}

void RewardsListener::OnObjectCreated(const ObjectCreatedEvent& event)
{
    if (objectObserver)
    {
        objectObserver(event.objectId);
    }
}
