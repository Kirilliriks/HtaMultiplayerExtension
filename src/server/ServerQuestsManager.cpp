// ServerQuestsManager.cpp

#include "server/ServerQuestsManager.h"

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
    SceneQuest ToScene(const QuestState& state)
    {
        SceneQuest quest;
        quest.questName = state.name;
        quest.canBeGiven = state.canBeGiven;
        quest.taken = state.taken;
        quest.completeStatus = static_cast<SceneQuest::CompleteStatus>(static_cast<std::uint8_t>(state.completeStatus));
        quest.takeTime = state.takeTime;
        return quest;
    }

    // the names the network carries (quests.xml's are short; a longer one is not sent)
    bool IsSendable(const std::string& questName)
    {
        return !questName.empty() && questName.size() <= NetworkProtocol::MaximumQuestNameLength;
    }
}

void ServerQuestsManager::UpdateRole()
{
    listener.SetBlocking(false);
    UpdateServer();
}

void ServerQuestsManager::ApplyPlayerChange(PlayerId playerId, const std::string& questName, std::uint8_t action,
                                            bool mayChange)
{
    const std::vector<QuestState> quests = EngineQuests::GetAll();
    const auto quest = std::ranges::find_if(quests, [&questName](const QuestState& state) { return state.name == questName; });
    if (quest == quests.end())
    {
        Log::Write("quests: player {}'s game changed '{}', no quest here: not done", playerId, questName);
        return;
    }
    const bool open = quest->completeStatus == QuestState::CompleteStatus::NotComplete;
    const char* function = nullptr;
    bool needed = false;
    switch (action)
    {
    case EngineProtocolQuestAction_Take:
        function = "TakeQuest";
        needed = !quest->taken && open;
        break;
    case EngineProtocolQuestAction_Complete:
        function = "CompleteQuest";
        needed = open;
        break;
    case EngineProtocolQuestAction_CompleteIfTaken:
        function = "CompleteQuestIfTaken";
        needed = quest->taken && open;
        break;
    case EngineProtocolQuestAction_Fail:
        function = "FailQuest";
        needed = open;
        break;
    case EngineProtocolQuestAction_FailIfTaken:
        function = "FailQuestIfTaken";
        needed = quest->taken && open;
        break;
    default:
        return;  // a time-out is each game's own clock
    }
    if (!needed)
    {
        return;  // done here already (the game ran the host's script after it)
    }
    if (!mayChange)
    {
        Log::Write("quests: player {}'s game did {}('{}'), this one had not: refused (no script of the story runs for "
                   "that player)", playerId, function, questName);
        return;
    }
    LuaScript::CallFunction(function, {LuaValue(questName)});
    Log::Write("quests: player {}'s game did {}('{}'), this one had not: done here{}", playerId, function, questName,
               LuaScript::LastCallSucceeded() ? "" : " - FAILED: " + LuaScript::GetLastError());
}

std::vector<SceneQuest> ServerQuestsManager::CollectQuests()
{
    std::vector<SceneQuest> quests;
    for (const QuestState& state : EngineQuests::GetAll())
    {
        if (!IsSendable(state.name))
        {
            continue;
        }
        quests.push_back(ToScene(state));
        book->Set(quests.back());
    }
    return quests;
}

void ServerQuestsManager::ShareQuests(PlayerId playerId)
{
    if (std::ranges::find(newShares, playerId) == newShares.end())
    {
        newShares.push_back(playerId);
    }
}

std::vector<SceneEvent> ServerQuestsManager::CollectQuestParts(PlayerId spawnedPlayerId)
{
    if (sharing.erase(spawnedPlayerId) != 0)
    {
        std::vector<SceneEvent> parts = CollectShare();
        Log::Write("quests: the caravan's quests go to player {} with its truck ({} in its quest log)", spawnedPlayerId,
                   book->CountOpen());
        return parts;
    }
    return NetworkProtocol::SplitPresentQuests(CollectQuests());
}

std::vector<SceneEvent> ServerQuestsManager::CollectShare()
{
    std::vector<SceneQuest> quests = CollectQuests();
    std::ranges::stable_sort(quests, [](const SceneQuest& left, const SceneQuest& right)
                             { return IsInLog(left) == IsInLog(right) ? IsInLog(left) && left.takeTime < right.takeTime
                                                                      : IsInLog(right); });
    return NetworkProtocol::SplitShareQuests(quests);
}

void ServerQuestsManager::UpdateServer()
{
    for (const PlayerId playerId : std::exchange(newShares, {}))
    {
        const std::vector<SceneEvent> parts = CollectShare();
        if (parts.empty() || !serverSession.SendSceneEventTo(playerId, parts.front()))
        {
            sharing.insert(playerId);  // not playing yet: with its truck's spawn
            Log::Write("quests: player {} joined the caravan: its quests go to it with its truck", playerId);
            continue;
        }
        for (std::size_t index = 1; index < parts.size(); ++index)
        {
            serverSession.SendSceneEventTo(playerId, parts[index]);
        }
        Log::Write("quests: player {} joined the caravan: its quests sent ({} parts)", playerId, parts.size());
    }

    if (listener.TakeLoaded())
    {
        listener.TakeChanges();
        const std::vector<SceneQuest> quests = CollectQuests();  // every quest's state, the book's too
        Log::Write("quests: every state read ({} quests, {} open){}", quests.size(), book->CountOpen(),
                   session.IsConnected() ? ", sent to the playing clients" : "");
        if (session.IsConnected())
        {
            for (const SceneEvent& part : NetworkProtocol::SplitPresentQuests(quests))
            {
                serverSession.SendSceneEvent(part);
            }
        }
        return;
    }

    std::vector<SceneQuest> changed;
    for (const QuestState& state : listener.TakeChanges())
    {
        const SceneQuest quest = ToScene(state);
        if (!IsSendable(quest.questName) || !book->Set(quest))
        {
            continue;
        }
        Log::Write("quests: '{}' {}", quest.questName, DescribeState(quest));
        changed.push_back(quest);
    }
    // a loner's quests (not implemented yet) would go to its player only
    if (changed.empty() || !session.IsConnected())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitQuests(changed))
    {
        serverSession.SendSceneEvent(part);
    }
}
