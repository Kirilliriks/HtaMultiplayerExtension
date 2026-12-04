// ChestsManager.cpp

#include "multiplayer/ChestsManager.h"

#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineRepository.h"
#include "objects/EngineVehicle.h"

#include <map>
#include <set>
#include <algorithm>
#include <format>
#include <string>

void ChestsManager::ForgetAll()
{
    listener.TakeCreated();
    listener.TakeRemoved();
    listener.TakeMoves();
}

void ChestsManager::Update(double now)
{
    if (!started)
    {
        return;
    }
    UpdateRole(now);
}

bool ChestsManager::Start()
{
    started = listener.Start();
    return started;
}

std::map<int, std::vector<ChestsManager::Item>> ChestsManager::ReadItems(const std::set<int>& chestIds)
{
    std::map<int, std::vector<Item>> items;
    if (chestIds.empty())
    {
        return items;
    }
    for (const int objectId : EngineObject::GetAllIds())
    {
        // in it, not only its child: the "take" leaves the parent id of what it moved into a trunk
        // unchanged, so the parent id alone counts taken items as still in the chest
        const EngineObject* const object = EngineObject::Find(objectId);
        if (object == nullptr || !chestIds.contains(object->GetParentId()) || object->GetChestId() < 0)
        {
            continue;
        }
        Item item{objectId, {}};
        if (const LuaGameObject luaItem = LuaGame::GetObjectById(objectId);
            luaItem.IsValid() && luaItem.GetPrototypeName(item.prototypeName))
        {
            items[object->GetParentId()].push_back(std::move(item));
        }
    }
    return items;
}
