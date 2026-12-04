// RewardsListener.h
//
// The player's money changes (PlayerMoneyChangeEvent) and the quests' scripts (QuestScriptEvent),
// for RewardsManager: whether a change of the money may be done is asked of the money decision
// it gives, at once (before it is done), and so is what it was after; a quest's script is told to
// the quest script observer before and after it runs (the rewards it gives come in between).
// The objects created are told to the object observer (a story's boxes, RewardsManager).

#pragma once

#include "listeners/EngineListener.h"

#include <functional>
#include <utility>

class RewardsListener : public EngineListener
{
public:
    // Before the money changes by amount: true lets it, false blocks it. After (before false):
    // it changed (the answer does not count).
    using MoneyDecision = std::function<bool(int amount, bool before)>;
    // A quest's script runs (before: true) or ran (false).
    using QuestScriptObserver = std::function<void(bool before)>;
    // An object was created (its id).
    using ObjectObserver = std::function<void(int objectId)>;

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetMoneyDecision(MoneyDecision decision) { moneyDecision = std::move(decision); }
    void SetQuestScriptObserver(QuestScriptObserver observer) { questScriptObserver = std::move(observer); }
    void SetObjectObserver(ObjectObserver observer) { objectObserver = std::move(observer); }

private:
    EventResult OnPlayerMoneyChange(const PlayerMoneyChangeEvent& event);
    EventResult OnQuestScript(const QuestScriptEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);

    // Game thread: the engine raises them on it.
    MoneyDecision moneyDecision;
    QuestScriptObserver questScriptObserver;
    ObjectObserver objectObserver;
};
