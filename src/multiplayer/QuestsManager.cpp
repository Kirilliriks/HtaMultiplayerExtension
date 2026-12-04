// QuestsManager.cpp

#include "multiplayer/QuestsManager.h"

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

void QuestsManager::Update()
{
    if (!started)
    {
        return;
    }
    UpdateRole();
}

bool QuestsManager::Start()
{
    started = listener.Start();
    return started;
}

void QuestsManager::ForgetAll()
{
    // not the listener's changes: the new level's quests were read before this (its Loaded counts)
    listener.TakeBlockedChanges();
    listener.TakeBlockedScripts();
}

// in the quest log: taken, or complete or failed
bool QuestsManager::IsInLog(const SceneQuest& quest)
{
    return quest.taken || quest.completeStatus != SceneQuest::CompleteStatus::NotComplete;
}

const char* QuestsManager::DescribeState(const SceneQuest& quest)
{
    switch (quest.completeStatus)
    {
    case SceneQuest::CompleteStatus::Complete:
        return "complete";
    case SceneQuest::CompleteStatus::Failed:
        return "failed";
    case SceneQuest::CompleteStatus::NotComplete:
        break;
    }
    return quest.taken ? "taken" : quest.canBeGiven ? "can be given" : "not given";
}
