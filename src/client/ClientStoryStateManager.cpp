// ClientStoryStateManager.cpp

#include "client/ClientStoryStateManager.h"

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
    // The host's histories or books in place of this game's; nothing when they did not come.
    void LoadJournal(EngineProtocolJournalEntryKind kind, const std::vector<std::uint8_t>& data, const char* what)
    {
        if (data.empty())
        {
            Log::Write("story: the host's journal {} did not come (its game could not read them); this game's kept", what);
            return;
        }
        const std::optional<std::string> text = ObjectXmlCodec::Decode(data);
        if (!text || !EngineQuests::LoadJournal(kind, *text))
        {
            Log::Write("story: the host's journal {} cannot be loaded here", what);
            return;
        }
        Log::Write("story: the journal's {} as the host's ({} bytes)", what, text->size());
    }
}

void ClientStoryStateManager::UpdateRole()
{
    listener.SetBlocking(session.IsConnected());
    // its own (written for the server, or set by its scripts): the server's follow
    listener.TakeQuestItemsChanged();
    listener.TakeSpokenCounts();
    listener.TakeVariables();
    listener.TakeRecords();
    listener.TakeBlockedQuestItems();
    listener.TakeBlockedJournalEntries();
}

void ClientStoryStateManager::Apply(const SceneEvents::QuestItems& sceneEvent)
{
    ApplyQuestItems(sceneEvent.questItems);
    book->SetQuestItems(sceneEvent.questItems);
}

void ClientStoryStateManager::Apply(const SceneEvents::SpokenCounts& sceneEvent)
{
    for (const SceneSpokenCount& spokenCount : sceneEvent.spokenCounts)
    {
        int npcId = -1;
        const LuaGameObject object = LuaGame::GetObjectByName(spokenCount.npcName);
        EngineNpc* const npc = object.IsValid() && object.GetId(npcId) ? EngineNpc::Find(npcId) : nullptr;
        if (npc == nullptr)
        {
            Log::Write("story: the host's npc '{}' is not here", spokenCount.npcName);
            continue;
        }
        npc->SetSpokenCount(spokenCount.spokenCount);
        book->SetSpokenCount(spokenCount);
    }
    Log::Write("story: {} of the host's npc spoken counts written", sceneEvent.spokenCounts.size());
}

void ClientStoryStateManager::Apply(const SceneEvents::StoryVariables& sceneEvent)
{
    for (const SceneStoryVariable& variable : sceneEvent.storyVariables)
    {
        // as the scripts set them
        const LuaValue value = variable.type == SceneStoryVariable::Type::Text ? LuaValue(variable.text)
                                                                               : LuaValue(variable.number);
        if (!LuaGame::SetStoryVariable(variable.name, value))
        {
            Log::Write("story: the host's variable '{}' cannot be set here: {}", variable.name,
                       LuaScript::GetLastError());
            continue;
        }
        book->SetVariable(variable);
        Log::Write("story: the host's variable '{}' = {}", variable.name, Describe(variable));
    }
}

void ClientStoryStateManager::Apply(const SceneEvents::StoryRecords& sceneEvent)
{
    for (const SceneStoryRecord& record : sceneEvent.storyRecords)
    {
        if (IsJournal(record) && book->HasRecord(record))
        {
            continue;  // written already (a journal entry is added each time)
        }
        if (ApplyRecord(record))
        {
            book->AddRecord(record);
        }
    }
}

void ClientStoryStateManager::Apply(const SceneEvents::Journal& sceneEvent)
{
    LoadJournal(EngineProtocolJournalEntryKind_History, sceneEvent.histories, "histories");
    LoadJournal(EngineProtocolJournalEntryKind_Book, sceneEvent.books, "books");
}

// The difference only (the window shows them in their order, a new one at the end).
void ClientStoryStateManager::ApplyQuestItems(const std::vector<std::string>& serverItems)
{
    std::vector<std::string> missing = serverItems;
    std::vector<std::string> extra;
    for (const std::string& item : EngineQuests::GetQuestItems())
    {
        if (const auto found = std::ranges::find(missing, item); found != missing.end())
        {
            missing.erase(found);
        }
        else
        {
            extra.push_back(item);
        }
    }
    for (const std::string& item : extra)
    {
        if (!EngineQuests::ChangeQuestItem(item, false))
        {
            Log::Write("story: quest item '{}' cannot be removed here", item);
        }
    }
    for (const std::string& item : missing)
    {
        if (!EngineQuests::ChangeQuestItem(item, true))
        {
            Log::Write("story: the host's quest item '{}' cannot be added here", item);
        }
    }
    if (!extra.empty() || !missing.empty())
    {
        Log::Write("story: quest items as the host's ({}: {} added, {} removed)", serverItems.size(), missing.size(),
                   extra.size());
    }
}

// As the host's scripts did: the journal's as the scripts add them (a book is added once), the
// map's as the map's knowledge takes them.
bool ClientStoryStateManager::ApplyRecord(const SceneStoryRecord& record)
{
    bool written = false;
    switch (record.kind)
    {
    case SceneStoryRecord::Kind::History:
    case SceneStoryRecord::Kind::Book:
        listener.SetApplyingServer(true);
        written = record.kind == SceneStoryRecord::Kind::History ? LuaGame::AddJournalHistory(record.text)
                                                                 : LuaGame::AddJournalBook(record.text, record.bookText);
        listener.SetApplyingServer(false);
        break;
    case SceneStoryRecord::Kind::KnownLevel:
        written = LuaGame::AddKnownLevel(record.text);
        break;
    case SceneStoryRecord::Kind::Circle:
        written = LuaGame::AddMapCircle(record.text, {record.values[0], record.values[1], record.values[2]},
                                        record.values[3]);
        break;
    case SceneStoryRecord::Kind::Rect:
        written = LuaGame::AddMapRectangle(record.text, record.values[0], record.values[1], record.values[2],
                                           record.values[3]);
        break;
    }
    if (!written)
    {
        Log::Write("story: the host's {} '{}' cannot be written here: {}", Describe(record.kind), record.text,
                   LuaScript::GetLastError());
        return false;
    }
    Log::Write("story: the host's {} '{}' written", Describe(record.kind), record.text);
    return true;
}
