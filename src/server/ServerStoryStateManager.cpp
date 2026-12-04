// ServerStoryStateManager.cpp

#include "server/ServerStoryStateManager.h"
#include "configuration/TriggersMap.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "network/NetworkProtocol.h"
#include "network/ObjectXmlCodec.h"
#include "objects/EngineNpc.h"
#include "objects/EngineObject.h"
#include "objects/EngineQuests.h"
#include "objects/EngineTrigger.h"

#include <algorithm>
#include <format>
#include <optional>
#include <string>
#include <vector>

namespace
{
    // A trigger variable as the network carries it (numbers and texts); nothing for the rest.
    std::optional<SceneStoryVariable> ToScene(const TriggerVariable& variable)
    {
        if (variable.name.empty() || variable.name.size() > NetworkProtocol::MaximumStoryTextLength)
        {
            return std::nullopt;
        }
        SceneStoryVariable scene;
        scene.name = variable.name;
        switch (variable.type)
        {
        case TriggerVariable::Type::Float:
            scene.number = variable.values[0];
            return scene;
        case TriggerVariable::Type::Id:
            scene.number = static_cast<float>(variable.id);
            return scene;
        case TriggerVariable::Type::String:
            scene.type = SceneStoryVariable::Type::Text;
            scene.text = variable.text.substr(0, NetworkProtocol::MaximumStoryTextLength);
            return scene;
        default:
            return std::nullopt;
        }
    }

    // The journal's histories or books (kind) as the game saves them, for the network; empty when they
    // cannot be read or are too large (logged).
    std::vector<std::uint8_t> SaveJournal(EngineProtocolJournalEntryKind kind, const char* what)
    {
        const std::optional<std::string> text = EngineQuests::SaveJournal(kind);
        std::vector<std::uint8_t> data = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
        if (data.empty() || data.size() > NetworkProtocol::MaximumJournalBytes)
        {
            Log::Write("story: the journal's {} not sent ({})", what,
                       data.empty() ? "not read" : std::format("{} bytes, too large", data.size()));
            return {};
        }
        return data;
    }

    // The story's trigger of this level; nullptr: none.
    const EngineTrigger* FindStoryTrigger()
    {
        int triggerId = -1;
        const LuaGameObject trigger = LuaGame::GetObjectByName(LuaGame::StoryVariablesTrigger);
        return trigger.IsValid() && trigger.GetId(triggerId) ? EngineTrigger::Find(triggerId) : nullptr;
    }
}

void ServerStoryStateManager::UpdateRole()
{
    listener.SetBlocking(false);
    UpdateServer();
}

std::vector<SceneEvent> ServerStoryStateManager::CollectStory()
{
    std::vector<SceneEvent> parts;
    auto& items = parts.emplace_back().emplace<SceneEvents::QuestItems>();
    items.questItems = CollectQuestItems();

    std::vector<SceneSpokenCount> spokenCounts;
    for (const int objectId : EngineObject::GetAllIds())
    {
        const EngineNpc* const npc = EngineNpc::Find(objectId);
        if (npc == nullptr)
        {
            continue;
        }
        const SceneSpokenCount spokenCount{std::string(npc->GetName()), npc->GetSpokenCount()};
        book->SetSpokenCount(spokenCount);
        if (spokenCount.spokenCount != 0 && !spokenCount.npcName.empty() &&
            spokenCount.npcName.size() <= NetworkProtocol::MaximumObjectNameLength)
        {
            spokenCounts.push_back(spokenCount);  // a fresh level's are 0
        }
    }
    const std::vector<SceneEvent> spokenParts = NetworkProtocol::SplitSpokenCounts(spokenCounts);
    parts.insert(parts.end(), spokenParts.begin(), spokenParts.end());

    std::vector<SceneStoryVariable> variables;
    if (const EngineTrigger* const trigger = FindStoryTrigger())
    {
        for (const TriggerVariable& variable : trigger->GetVariables())
        {
            if (const std::optional<SceneStoryVariable> scene = ToScene(variable))
            {
                book->SetVariable(*scene);
                variables.push_back(*scene);
            }
        }
    }
    const std::vector<SceneEvent> variableParts = NetworkProtocol::SplitStoryVariables(variables);
    parts.insert(parts.end(), variableParts.begin(), variableParts.end());

    // the journal whole (a loaded save's entries too, which no record has), the map by its records
    auto& journal = parts.emplace_back().emplace<SceneEvents::Journal>();
    journal.histories = SaveJournal(EngineProtocolJournalEntryKind_History, "histories");
    journal.books = SaveJournal(EngineProtocolJournalEntryKind_Book, "books");
    std::vector<SceneStoryRecord> mapRecords = book->GetRecords();
    std::erase_if(mapRecords, IsJournal);
    const std::vector<SceneEvent> recordParts = NetworkProtocol::SplitStoryRecords(mapRecords);
    parts.insert(parts.end(), recordParts.begin(), recordParts.end());
    return parts;
}

std::vector<std::string> ServerStoryStateManager::CollectQuestItems()
{
    std::vector<std::string> items = EngineQuests::GetQuestItems();
    if (items.size() > NetworkProtocol::MaximumQuestItems)
    {
        Log::Write("story: {} quest items, only the first {} go to the clients", items.size(),
                   NetworkProtocol::MaximumQuestItems);
        items.resize(NetworkProtocol::MaximumQuestItems);
    }
    book->SetQuestItems(items);
    return items;
}

void ServerStoryStateManager::UpdateServer()
{
    std::vector<SceneEvent> parts;
    if (listener.TakeQuestItemsChanged())
    {
        const std::vector<std::string> before = book->GetQuestItems();
        auto& items = parts.emplace_back().emplace<SceneEvents::QuestItems>();
        items.questItems = CollectQuestItems();
        if (items.questItems == before)
        {
            parts.pop_back();
        }
        else
        {
            Log::Write("story: {} quest item(s)", items.questItems.size());
        }
    }

    std::vector<SceneSpokenCount> spokenCounts;
    for (const auto& [npcId, count] : listener.TakeSpokenCounts())
    {
        const EngineObject* const npc = EngineObject::Find(npcId);
        const SceneSpokenCount spokenCount{npc != nullptr ? std::string(npc->GetName()) : std::string(), count};
        if (spokenCount.npcName.empty() || spokenCount.npcName.size() > NetworkProtocol::MaximumObjectNameLength ||
            !book->SetSpokenCount(spokenCount))
        {
            continue;
        }
        Log::Write("story: npc '{}' spoken count {}", spokenCount.npcName, count);
        spokenCounts.push_back(spokenCount);
    }
    const std::vector<SceneEvent> spokenParts = NetworkProtocol::SplitSpokenCounts(spokenCounts);
    parts.insert(parts.end(), spokenParts.begin(), spokenParts.end());

    std::vector<SceneStoryVariable> variables;
    const std::vector<StoryListener::VariableChange> changes = listener.TakeVariables();
    const EngineTrigger* const trigger = changes.empty() ? nullptr : FindStoryTrigger();
    if (trigger != nullptr)
    {
        const std::vector<TriggerVariable> current = trigger->GetVariables();
        for (const StoryListener::VariableChange& change : changes)
        {
            if (change.triggerObjectId != trigger->GetId())
            {
                continue;  // another trigger's (the scripts keep the story's on LuaGame::StoryVariablesTrigger)
            }
            if (TriggersMap::IsPlayerVariable(change.name))
            {
                continue;  // each player's own (ServerPersonalTriggers): its game runs the same personal scripts
            }
            const auto found =
                std::ranges::find_if(current, [&](const TriggerVariable& variable) { return variable.name == change.name; });
            const std::optional<SceneStoryVariable> scene =
                found != current.end() ? ToScene(*found) : std::optional<SceneStoryVariable>();
            if (!scene || !book->SetVariable(*scene))
            {
                continue;
            }
            Log::Write("story: variable '{}' = {}", scene->name, Describe(*scene));
            variables.push_back(*scene);
        }
    }
    const std::vector<SceneEvent> variableParts = NetworkProtocol::SplitStoryVariables(variables);
    parts.insert(parts.end(), variableParts.begin(), variableParts.end());

    std::vector<SceneStoryRecord> records;
    for (const SceneStoryRecord& record : listener.TakeRecords())
    {
        if (record.text.empty() || record.text.size() > NetworkProtocol::MaximumStoryTextLength ||
            record.bookText.size() > NetworkProtocol::MaximumStoryTextLength)
        {
            Log::Write("story: {} '{}' is too long for the clients", Describe(record.kind), record.text);
            continue;
        }
        if (!book->AddRecord(record))
        {
            continue;  // kept already (or the book is full)
        }
        Log::Write("story: {} '{}'", Describe(record.kind), record.text);
        records.push_back(record);
    }
    const std::vector<SceneEvent> recordParts = NetworkProtocol::SplitStoryRecords(records);
    parts.insert(parts.end(), recordParts.begin(), recordParts.end());

    // a loner's story (not implemented yet) would go to its player only
    if (!session.IsConnected())
    {
        return;
    }
    for (const SceneEvent& part : parts)
    {
        serverSession.SendSceneEvent(part);
    }
}
