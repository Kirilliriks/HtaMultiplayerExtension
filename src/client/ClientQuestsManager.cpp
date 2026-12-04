// ClientQuestsManager.cpp

#include "client/ClientQuestsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineQuests.h"
#include "objects/EngineTexts.h"

#include <algorithm>
#include <cstdint>
#include <map>
#include <string>
#include <utility>

namespace
{
    // A host's change of a quest this game had otherwise: the line the game's own TakeQuest /
    // CompleteQuest / FailQuest (data\scripts\dialoghelpers.lua) show, which the state's write does
    // not (it is not the quest's notification, it is their script's).
    void ShowChangeMessage(const QuestState& local, const SceneQuest& quest)
    {
        const char* id = nullptr;
        if (quest.completeStatus == SceneQuest::CompleteStatus::Complete &&
            local.completeStatus != QuestState::CompleteStatus::Complete)
        {
            id = "fm_complete_quest";
        }
        else if (quest.completeStatus == SceneQuest::CompleteStatus::Failed &&
                 local.completeStatus != QuestState::CompleteStatus::Failed)
        {
            id = "fm_fail_quest";
        }
        else if (quest.taken && !local.taken && quest.completeStatus == SceneQuest::CompleteStatus::NotComplete)
        {
            id = "fm_take_quest";
        }
        if (id != nullptr && EngineTexts::Has(id))
        {
            LuaGame::AddImportantFadingMessage(EngineTexts::Get(id));
        }
    }

    QuestState FromScene(const SceneQuest& quest)
    {
        QuestState state;
        state.name = quest.questName;
        state.canBeGiven = quest.canBeGiven;
        state.taken = quest.taken;
        state.completeStatus = static_cast<QuestState::CompleteStatus>(static_cast<std::int32_t>(quest.completeStatus));
        state.takeTime = quest.takeTime;
        return state;
    }
}

void ClientQuestsManager::UpdateRole()
{
    listener.SetBlocking(session.IsConnected());
    listener.TakeChanges();  // its own (made while not connected, or written for the server)
    listener.TakeLoaded();   // the server's come with its truck's spawn
    const unsigned blockedChanges = listener.TakeBlockedChanges();
    const unsigned blockedScripts = listener.TakeBlockedScripts();
    // the server does each one its own quest is not yet (a replayed script's are: nothing happens)
    for (const QuestsListener::BlockedChange& change : listener.TakeBlockedChangeList())
    {
        clientSession.SendQuestChange(change.questName, static_cast<std::uint8_t>(change.action));
    }
    if (blockedScripts != 0)
    {
        Log::Write("quests: {} quest script(s) of this game not run (the host's quests count){}", blockedScripts,
                   blockedChanges != 0 ? std::string(", ") + std::to_string(blockedChanges) + " change(s) blocked" : "");
    }
}

void ClientQuestsManager::Apply(const std::vector<SceneQuest>& hostQuests, bool shown, bool shared)
{
    // this game's states before: a change it made ahead of the host (its own talk's reply) shows
    // nothing again
    std::map<std::string, QuestState, std::less<>> before;
    if (shown)
    {
        for (QuestState& state : EngineQuests::GetAll())
        {
            std::string name = state.name;
            before.emplace(std::move(name), std::move(state));
        }
    }
    unsigned written = 0;
    for (const SceneQuest& quest : hostQuests)
    {
        if (!EngineQuests::SetState(FromScene(quest), shown))
        {
            Log::Write("quests: the host's '{}' ({}) cannot be written here", quest.questName, DescribeState(quest));
            continue;
        }
        book->Set(quest);
        ++written;
        if (shown)
        {
            Log::Write("quests: the host's '{}' {}", quest.questName, DescribeState(quest));
            if (const auto local = before.find(quest.questName); local != before.end())
            {
                ShowChangeMessage(local->second, quest);
            }
        }
    }
    if (!shown)
    {
        Log::Write("quests: {} of the host's {} quest states written ({} open so far)", written,
                   hostQuests.size(), book->CountOpen());
    }
    if (!shared)
    {
        return;
    }
    // the caravan's quests for a new member: into the quest log as a saved game's load puts them
    // (the host sent the taken and finished ones by take time)
    unsigned inLog = 0;
    for (const SceneQuest& quest : hostQuests)
    {
        if (IsInLog(quest) && EngineQuests::ShowInLog(quest.questName))
        {
            ++inLog;
        }
    }
    if (inLog != 0)
    {
        Log::Write("quests: {} of the caravan's quests put in the quest log", inLog);
    }
}
