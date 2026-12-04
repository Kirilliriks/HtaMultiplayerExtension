// StoryBook.h
//
// A story's progress (StoryWalker) as the host keeps it: every quest's state by its name, the
// quest items, the npcs' spoken counts, the story variables, and the journal entries and map
// knowledge the story added (records: the game keeps no list of them it could read back). The caravan's book mirrors the
// host's own game (the host's story is the caravan's, its clients write it into theirs,
// QuestsManager and StoryStateManager). A loner's book will be kept by the host apart from its
// game (its story is not the host's game's) and go only to that loner's player.

#pragma once

#include "network/packets/SceneEventPackets.h"

#include <cstddef>
#include <cstdint>
#include <map>
#include <string>
#include <vector>

class StoryBook
{
public:
    // The quest of this name; nullptr: the book has none.
    const SceneQuest* Find(const std::string& questName) const;

    // Writes the quest's state. True when it is new to the book or changed.
    bool Set(const SceneQuest& quest);

    // Every quest, by name.
    std::vector<SceneQuest> GetAll() const;
    std::size_t GetCount() const { return quests.size(); }
    // The taken quests that are neither complete nor failed.
    std::size_t CountOpen() const;

    // The quest items (prototype names, in their order). True when they changed.
    const std::vector<std::string>& GetQuestItems() const { return questItems; }
    bool SetQuestItems(const std::vector<std::string>& items);

    // An npc's spoken count (0: never talked to). True when it changed.
    std::int32_t GetSpokenCount(const std::string& npcName) const;
    bool SetSpokenCount(const SceneSpokenCount& spokenCount);
    std::vector<SceneSpokenCount> GetSpokenCounts() const;

    // A story variable; nullptr: the book has none. True when it is new or changed.
    const SceneStoryVariable* FindVariable(const std::string& name) const;
    bool SetVariable(const SceneStoryVariable& variable);
    std::vector<SceneStoryVariable> GetVariables() const;

    // A journal entry or map knowledge, after the ones before. True when it is new to the book (an
    // equal one is kept once) and the book has room (MaximumRecords).
    static constexpr std::size_t MaximumRecords = 2048;
    bool HasRecord(const SceneStoryRecord& record) const;
    bool AddRecord(const SceneStoryRecord& record);
    const std::vector<SceneStoryRecord>& GetRecords() const { return records; }

    void Clear();

private:
    std::map<std::string, SceneQuest> quests;
    std::vector<std::string> questItems;
    std::map<std::string, std::int32_t> spokenCounts;
    std::map<std::string, SceneStoryVariable> variables;
    std::vector<SceneStoryRecord> records;
};
