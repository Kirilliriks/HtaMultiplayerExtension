// WrappedTrigger.cpp

#include "multiplayer/objects/WrappedTrigger.h"

#include "lua/LuaGame.h"
#include "objects/EngineTrigger.h"

WrappedTrigger::WrappedTrigger(int triggerObjectId)
{
    const EngineTrigger* const trigger = EngineTrigger::Find(triggerObjectId);
    if (trigger == nullptr)
    {
        return;
    }
    objectId = triggerObjectId;
    name = std::string(trigger->GetName());
    options = TriggersMap::Find(name);
}

WrappedTrigger WrappedTrigger::FindByName(std::string_view triggerName)
{
    const LuaGameObject object = LuaGame::GetObjectByName(std::string(triggerName));
    int objectId = -1;
    return WrappedTrigger(object.IsValid() && object.GetId(objectId) ? objectId : -1);
}
