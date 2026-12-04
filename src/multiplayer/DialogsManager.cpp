// DialogsManager.cpp

#include "multiplayer/DialogsManager.h"

#include "lua/LuaGame.h"
#include "objects/EngineObject.h"

bool DialogsManager::Start(StoryManager& newStoryManager, EngineProtocolScheduler& newScheduler)
{
    storyManager = &newStoryManager;
    scheduler = &newScheduler;
    listener.SetStartDecision([this](int npcObjectId, EngineProtocolNpcTalkOrigin origin)
                              { return DecideStart(npcObjectId, origin); });
    StartRole();
    started = listener.Start();
    if (started)
    {
        OnStarted();
    }
    return started;
}

void DialogsManager::ForgetAll()
{
    if (storyManager == nullptr)
    {
        return;
    }
    for (const auto& caravan : storyManager->GetCaravans())
    {
        caravan->EndDialog(caravan->GetSpeaker());
    }
    for (const auto& loner : storyManager->GetLoners())
    {
        loner->EndDialog(loner->GetSpeaker());
    }
}

std::string DialogsManager::GetNpcName(int npcObjectId)
{
    const EngineObject* const npc = EngineObject::Find(npcObjectId);
    return npc != nullptr ? std::string(npc->GetName()) : std::string();
}

// The npc of this object name in this game; nullptr: none.
const EngineNpc* DialogsManager::FindNpc(const std::string& npcName)
{
    int npcObjectId = -1;
    const LuaGameObject object = LuaGame::GetObjectByName(npcName);
    return object.IsValid() && object.GetId(npcObjectId) ? EngineNpc::Find(npcObjectId) : nullptr;
}

const char* DialogsManager::DescribeKind(bool job)
{
    return job ? "job" : "story";
}
