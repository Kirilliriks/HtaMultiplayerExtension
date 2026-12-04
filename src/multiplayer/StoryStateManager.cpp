// StoryStateManager.cpp

#include "multiplayer/StoryStateManager.h"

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

void StoryStateManager::Update()
{
    if (!started)
    {
        return;
    }
    UpdateRole();
}

bool StoryStateManager::Start()
{
    started = listener.Start();
    return started;
}

void StoryStateManager::ForgetAll()
{
    listener.TakeBlockedQuestItems();
    listener.TakeBlockedJournalEntries();
}

std::string StoryStateManager::Describe(const SceneStoryVariable& variable)
{
    return variable.type == SceneStoryVariable::Type::Text ? "'" + variable.text + "'"
                                                           : std::to_string(variable.number);
}
const char* StoryStateManager::Describe(SceneStoryRecord::Kind kind)
{
    switch (kind)
    {
    case SceneStoryRecord::Kind::History:
        return "history";
    case SceneStoryRecord::Kind::Book:
        return "book";
    case SceneStoryRecord::Kind::KnownLevel:
        return "known level";
    case SceneStoryRecord::Kind::Circle:
        return "map circle";
    case SceneStoryRecord::Kind::Rect:
        return "map rectangle";
    }
    return "record";
}

bool StoryStateManager::IsJournal(const SceneStoryRecord& record)
{
    return record.kind == SceneStoryRecord::Kind::History || record.kind == SceneStoryRecord::Kind::Book;
}
