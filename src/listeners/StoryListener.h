// StoryListener.h
//
// The rest of the story besides the quests, for StoryStateManager:
//  - the player's quest items (QuestItemChangeEvent): a change done is noted (TakeQuestItemsChanged);
//    blocking (a co-op client): this game adds and removes none of its own (its quest items are
//    the host's, StoryStateManager writes them without the event);
//  - an npc's spoken count set (NpcSpokenCountChangedEvent): the last count of each npc;
//  - a trigger's variable set (TriggerVariableChangedEvent): which, in their order;
//  - the map's knowledge added (MapKnowledgeAddedEvent) and a journal entry about to be added
//    (JournalEntryEvent): as records, in their order; blocking: this game adds no journal entry of
//    its own (the host's come as records, written while SetApplyingServer is on). The map's are a
//    union, so its own are kept;
// a level load (LevelLoadedEvent) ends what was noted (object ids start again).

#pragma once

#include "listeners/EngineListener.h"
#include "network/packets/SceneEventPackets.h"

#include <cstdint>
#include <map>
#include <string>
#include <utility>
#include <vector>

class StoryListener : public EngineListener
{
public:
    struct VariableChange
    {
        int triggerObjectId = -1;
        std::string name;
    };

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }
    // On while the host's journal entries are written (they pass while blocking).
    void SetApplyingServer(bool newApplyingServer) { applyingServer = newApplyingServer; }

    // True when the quest items changed since the last call.
    bool TakeQuestItemsChanged() { return std::exchange(questItemsChanged, false); }
    // The npcs whose spoken count was set since the last call: object id -> the count.
    std::map<int, std::int32_t> TakeSpokenCounts() { return std::exchange(spokenCounts, {}); }
    // The variables set since the last call, in their order.
    std::vector<VariableChange> TakeVariables() { return std::exchange(variables, {}); }
    // The journal entries and map knowledge added since the last call, in their order.
    std::vector<SceneStoryRecord> TakeRecords() { return std::exchange(records, {}); }
    // The quest item changes and journal entries blocked since the last call.
    unsigned TakeBlockedQuestItems() { return std::exchange(blockedQuestItems, 0); }
    unsigned TakeBlockedJournalEntries() { return std::exchange(blockedJournalEntries, 0); }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    EventResult OnQuestItemChange(const QuestItemChangeEvent& event);
    void OnNpcSpokenCountChanged(const NpcSpokenCountChangedEvent& event);
    void OnTriggerVariableChanged(const TriggerVariableChangedEvent& event);
    void OnMapKnowledgeAdded(const MapKnowledgeAddedEvent& event);
    EventResult OnJournalEntry(const JournalEntryEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    bool questItemsChanged = false;
    std::map<int, std::int32_t> spokenCounts;
    std::vector<VariableChange> variables;
    std::vector<SceneStoryRecord> records;
    bool blocking = false;
    bool applyingServer = false;
    unsigned blockedQuestItems = 0;
    unsigned blockedJournalEntries = 0;
};
