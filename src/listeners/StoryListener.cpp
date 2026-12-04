// StoryListener.cpp

#include "listeners/StoryListener.h"

#include "logging/Log.h"

#include <algorithm>
#include <iterator>

bool StoryListener::Start()
{
    const bool level = RegisterListener<&StoryListener::OnLevelLoaded>();
    const bool items = RegisterListener<&StoryListener::OnQuestItemChange>();
    const bool spoken = RegisterListener<&StoryListener::OnNpcSpokenCountChanged>();
    const bool variable = RegisterListener<&StoryListener::OnTriggerVariableChanged>();
    const bool map = RegisterListener<&StoryListener::OnMapKnowledgeAdded>();
    const bool journal = RegisterListener<&StoryListener::OnJournalEntry>();
    return level && items && spoken && variable && map && journal;
}

void StoryListener::OnLevelLoaded([[maybe_unused]] const LevelLoadedEvent& event)
{
    spokenCounts.clear();
    variables.clear();
}

EventResult StoryListener::OnQuestItemChange(const QuestItemChangeEvent& event)
{
    if (event.stage == EngineProtocolWorkshopServiceStage_Before)
    {
        if (!blocking)
        {
            return EventResult::Continue;
        }
        ++blockedQuestItems;
        Log::Write("story: quest item '{}' not {} here (the host's quest items count)",
                   event.prototypeName != nullptr ? event.prototypeName : "?",
                   event.action == EngineProtocolQuestItemAction_Add ? "added" : "removed");
        return EventResult::Block;
    }
    questItemsChanged = questItemsChanged || event.done != 0;
    return EventResult::Continue;
}

void StoryListener::OnNpcSpokenCountChanged(const NpcSpokenCountChangedEvent& event)
{
    spokenCounts[event.npcObjectId] = event.spokenCount;
}

void StoryListener::OnTriggerVariableChanged(const TriggerVariableChangedEvent& event)
{
    variables.push_back({event.triggerObjectId, event.variableName != nullptr ? event.variableName : ""});
}

void StoryListener::OnMapKnowledgeAdded(const MapKnowledgeAddedEvent& event)
{
    SceneStoryRecord& record = records.emplace_back();
    switch (event.kind)
    {
    case EngineProtocolMapKnowledgeKind_Circle:
        record.kind = SceneStoryRecord::Kind::Circle;
        break;
    case EngineProtocolMapKnowledgeKind_Rect:
        record.kind = SceneStoryRecord::Kind::Rect;
        break;
    default:
        record.kind = SceneStoryRecord::Kind::KnownLevel;
        break;
    }
    record.text = event.levelName != nullptr ? event.levelName : "";
    if (record.kind != SceneStoryRecord::Kind::KnownLevel)
    {
        std::copy(std::begin(event.values), std::end(event.values), record.values.begin());
    }
}

EventResult StoryListener::OnJournalEntry(const JournalEntryEvent& event)
{
    const std::string textId = event.textId != nullptr ? event.textId : "";
    if (blocking && !applyingServer)
    {
        ++blockedJournalEntries;
        Log::Write("story: journal entry '{}' not added here (the host's journal counts)", textId);
        return EventResult::Block;
    }
    SceneStoryRecord& record = records.emplace_back();
    record.text = textId;
    if (event.kind == EngineProtocolJournalEntryKind_Book)
    {
        record.kind = SceneStoryRecord::Kind::Book;
        record.bookText = event.bookTextId != nullptr ? event.bookTextId : "";
    }
    return EventResult::Continue;
}
