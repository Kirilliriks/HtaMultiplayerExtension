// QuestsListener.h
//
// The quests' states, for QuestsManager:
//  - a quest's state changed in this game (QuestStateChangedEvent after it was taken, completed or
//    failed, or became one that can be given): noted, in their order (TakeChanges). Every state
//    read at once (a saved game's load, a new game's start) ends what was noted before: then
//    TakeLoaded says so, and the whole list counts;
//  - blocking (a co-op client): this game changes no quest of its own (QuestChangeEvent: Lua
//    TakeQuest, CompleteQuest, FailQuest, ..., the quests that follow them, a quest's time running
//    out) and runs no quest script (QuestScriptEvent): its quests are the host's.

#pragma once

#include "listeners/EngineListener.h"
#include "objects/EngineQuests.h"

#include <string>
#include <utility>
#include <vector>

class QuestsListener : public EngineListener
{
public:
    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }

    // The quests whose state changed since the last call, as each was then, in their order.
    std::vector<QuestState> TakeChanges() { return std::exchange(changes, {}); }
    // True when every quest's state was read at once since the last call.
    bool TakeLoaded() { return std::exchange(loaded, false); }
    // Blocked since the last call: the changes by name or time, the scripts.
    unsigned TakeBlockedChanges() { return std::exchange(blockedChanges, 0); }
    unsigned TakeBlockedScripts() { return std::exchange(blockedScripts, 0); }
    // The blocked changes by name since the last call (not the time-outs: the game's own clock).
    struct BlockedChange
    {
        std::string questName;
        EngineProtocolQuestAction action = EngineProtocolQuestAction_Take;
    };
    std::vector<BlockedChange> TakeBlockedChangeList() { return std::exchange(blockedChangeList, {}); }

private:
    void OnQuestStateChanged(const QuestStateChangedEvent& event);
    EventResult OnQuestChange(const QuestChangeEvent& event);
    EventResult OnQuestScript(const QuestScriptEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    std::vector<QuestState> changes;
    bool loaded = false;
    bool blocking = false;
    unsigned blockedChanges = 0;
    unsigned blockedScripts = 0;
    std::vector<BlockedChange> blockedChangeList;
};
