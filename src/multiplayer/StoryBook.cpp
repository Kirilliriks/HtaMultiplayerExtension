// StoryBook.cpp

#include "multiplayer/StoryBook.h"

#include <algorithm>

namespace
{
    // Writes value into the map under key. True when it is new or changed.
    template <typename Map, typename Value>
    bool Store(Map& map, const std::string& key, const Value& value)
    {
        const auto [found, inserted] = map.try_emplace(key, value);
        if (inserted)
        {
            return true;
        }
        if (found->second == value)
        {
            return false;
        }
        found->second = value;
        return true;
    }
}

const SceneQuest* StoryBook::Find(const std::string& questName) const
{
    const auto found = quests.find(questName);
    return found != quests.end() ? &found->second : nullptr;
}

bool StoryBook::Set(const SceneQuest& quest)
{
    return Store(quests, quest.questName, quest);
}

std::vector<SceneQuest> StoryBook::GetAll() const
{
    std::vector<SceneQuest> all;
    all.reserve(quests.size());
    for (const auto& [questName, quest] : quests)
    {
        all.push_back(quest);
    }
    return all;
}

std::size_t StoryBook::CountOpen() const
{
    return static_cast<std::size_t>(std::ranges::count_if(
        quests, [](const auto& entry)
        { return entry.second.taken && entry.second.completeStatus == SceneQuest::CompleteStatus::NotComplete; }));
}

bool StoryBook::SetQuestItems(const std::vector<std::string>& items)
{
    if (items == questItems)
    {
        return false;
    }
    questItems = items;
    return true;
}

std::int32_t StoryBook::GetSpokenCount(const std::string& npcName) const
{
    const auto found = spokenCounts.find(npcName);
    return found != spokenCounts.end() ? found->second : 0;
}

bool StoryBook::SetSpokenCount(const SceneSpokenCount& spokenCount)
{
    return Store(spokenCounts, spokenCount.npcName, spokenCount.spokenCount);
}

std::vector<SceneSpokenCount> StoryBook::GetSpokenCounts() const
{
    std::vector<SceneSpokenCount> all;
    for (const auto& [npcName, spokenCount] : spokenCounts)
    {
        all.push_back({npcName, spokenCount});
    }
    return all;
}

const SceneStoryVariable* StoryBook::FindVariable(const std::string& name) const
{
    const auto found = variables.find(name);
    return found != variables.end() ? &found->second : nullptr;
}

bool StoryBook::SetVariable(const SceneStoryVariable& variable)
{
    return Store(variables, variable.name, variable);
}

std::vector<SceneStoryVariable> StoryBook::GetVariables() const
{
    std::vector<SceneStoryVariable> all;
    all.reserve(variables.size());
    for (const auto& [name, variable] : variables)
    {
        all.push_back(variable);
    }
    return all;
}

bool StoryBook::HasRecord(const SceneStoryRecord& record) const
{
    return std::ranges::find(records, record) != records.end();
}

bool StoryBook::AddRecord(const SceneStoryRecord& record)
{
    if (records.size() >= MaximumRecords || HasRecord(record))
    {
        return false;
    }
    records.push_back(record);
    return true;
}

void StoryBook::Clear()
{
    quests.clear();
    questItems.clear();
    spokenCounts.clear();
    variables.clear();
    records.clear();
}
