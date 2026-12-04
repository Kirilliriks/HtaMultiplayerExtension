// ServerChestsManager.cpp

#include "server/ServerChestsManager.h"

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

#include <algorithm>
#include <format>
#include <string>

void ServerChestsManager::ForgetAll()
{
    ChestsManager::ForgetAll();
    createdBefore.clear();
    sent.clear();
}

void ServerChestsManager::UpdateRole([[maybe_unused]] double now)
{
    listener.SetBlocking(false);
    UpdateServer();
}

void ServerChestsManager::UpdateServer()
{
    std::vector<SceneChest> changes;
    for (const int objectId : listener.TakeRemoved())
    {
        if (sent.erase(objectId) != 0)
        {
            SceneChest removed;
            removed.serverObjectId = objectId;
            removed.removed = true;
            changes.push_back(removed);
        }
    }

    // new ones, from the tick before: their items were added right after their creation, and a
    // dying vehicle's loot box that got no item is removed by the game at once - it leaves the
    // object table only after this tick, so one still there now is a real one
    const std::vector<int> created = std::exchange(createdBefore, listener.TakeCreated());
    if (!created.empty())
    {
        const std::set<int> createdIds(created.begin(), created.end());
        const std::map<int, std::vector<Item>> items = ReadItems(createdIds);
        for (const int objectId : created)
        {
            SceneChest chest;
            if (sent.contains(objectId) || !ReadChest(objectId, items, chest))
            {
                continue;
            }
            if (const std::optional<Vector3> place = clearPlace ? clearPlace(chest.position) : std::nullopt)
            {
                const LuaGameObject luaChest = LuaGame::GetObjectById(objectId);
                if (luaChest.SetPositionOnGround(*place) && luaChest.SetLinearVelocity({}) && luaChest.GetPosition(chest.position))
                {
                    chest.velocity = {};
                    Log::Write("chests: {} moved off a player's truck to ({:.1f}, {:.1f}, {:.1f})", objectId,
                               chest.position.x, chest.position.y, chest.position.z);
                }
            }
            Log::Write("chests: '{}' {} created with {} item(s){}", chest.prototypeName, objectId, chest.items.size(),
                       chest.objectName.empty() ? std::string() : std::format(" ('{}')", chest.objectName));
            sent[objectId] = {chest};
            changes.push_back(std::move(chest));
        }
    }
    SendMoves(changes);

    // (taken also when it has no chest: what changed before a chest was sent is in that chest's first read)
    const bool itemsChanged = listener.TakeItemsChanged();
    if ((itemsChanged || std::exchange(itemsCheckDue, false)) && !sent.empty())
    {
        std::set<int> chestIds;
        for (const auto& [objectId, last] : sent)
        {
            chestIds.insert(objectId);
        }
        const std::map<int, std::vector<Item>> items = ReadItems(chestIds);  // one walk of the objects for all
        const std::vector<Item> none;
        for (auto& [objectId, last] : sent)
        {
            // the same item objects as sent: each item's own serialization (ReadChest) is made only for a changed chest
            const auto found = items.find(objectId);
            if (!last.resend && SameItems(found != items.end() ? found->second : none, last.chest.items))
            {
                continue;
            }
            SceneChest chest;
            if (!ReadChest(objectId, items, chest) || (chest.items == last.chest.items && !last.resend))
            {
                continue;
            }
            Log::Write("chests: '{}' {} changed: {} item(s), was {}", chest.prototypeName, objectId, chest.items.size(),
                       last.chest.items.size());
            // a client takes its place only when no later move came (moveSequence)
            chest.moveSequence = last.chest.moveSequence;
            last = {chest, false};
            changes.push_back(std::move(chest));
        }
    }

    if (changes.empty())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitChests(changes))
    {
        serverSession.SendSceneEvent(part);
    }
    sentCount += static_cast<unsigned>(changes.size());
}

// The chests' moves of this tick go to the clients at once (one datagram set); a chest that came
// to rest also goes as a change (reliably: its last place). A chest this game had before the
// clients came (not sent yet) goes as a change with its first move.
void ServerChestsManager::SendMoves(std::vector<SceneChest>& changes)
{
    const std::map<int, ChestsListener::Move> moves = listener.TakeMoves();
    // the items of the chests read here (one not sent yet, one that came to rest), in one walk of the objects
    std::set<int> readIds;
    for (const auto& [objectId, move] : moves)
    {
        if (!sent.contains(objectId) || !move.moving)
        {
            readIds.insert(objectId);
        }
    }
    const std::map<int, std::vector<Item>> items = ReadItems(readIds);
    std::vector<PhysicsMove> physicsMoves;
    for (const auto& [objectId, move] : moves)
    {
        if (!sent.contains(objectId))
        {
            SceneChest chest;
            if (ReadChest(objectId, items, chest))
            {
                sent[objectId] = {chest};
                changes.push_back(std::move(chest));
            }
            continue;
        }
        physicsMoves.push_back({PhysicsMove::Kind::Chest, objectId, move.position, move.rotation, move.linearVelocity,
                                move.angularVelocity, move.moving});
    }
    const std::uint32_t sequence = serverSession.SendPhysicsMoves(physicsMoves);
    for (const PhysicsMove& move : physicsMoves)
    {
        SceneChest& last = sent[move.serverObjectId].chest;
        if (SceneChest chest; !move.moving && ReadChest(move.serverObjectId, items, chest))
        {
            last = std::move(chest);  // its items now too
        }
        last.position = move.position;
        last.rotation = move.rotation;
        last.velocity = move.moving ? move.linearVelocity : Vector3{};
        last.moveSequence = sequence;
        if (!move.moving)
        {
            changes.push_back(last);
        }
    }
}

void ServerChestsManager::ResendChests(const std::vector<std::int32_t>& chestIds)
{
    for (const std::int32_t chestId : chestIds)
    {
        if (const auto known = sent.find(chestId); known != sent.end())
        {
            known->second.resend = true;
            itemsCheckDue = true;
        }
    }
}

std::vector<SceneChest> ServerChestsManager::CollectChests()
{
    std::vector<SceneChest> chests;
    const std::map<int, std::vector<Item>> items = ReadItems(listener.GetChests());
    for (const int objectId : listener.GetChests())
    {
        if (SceneChest chest; ReadChest(objectId, items, chest))
        {
            chests.push_back(std::move(chest));
        }
    }
    return chests;
}

bool ServerChestsManager::SameItems(const std::vector<Item>& items, const std::vector<SceneChestItem>& sentItems)
{
    // each item object is in one chest once: the same count and each one sent means the same set
    return items.size() == sentItems.size() &&
           std::ranges::all_of(items, [&sentItems](const Item& item)
                               { return std::ranges::any_of(sentItems, [&item](const SceneChestItem& sentItem)
                                                            { return sentItem.serverObjectId == item.objectId &&
                                                                     sentItem.prototypeName == item.prototypeName; }); });
}

bool ServerChestsManager::ReadChest(int objectId, const std::map<int, std::vector<Item>>& items, SceneChest& chest)
{
    const EngineObject* const object = EngineObject::Find(objectId);
    if (object == nullptr || object->GetParentId() != -1)
    {
        return false;
    }
    chest.serverObjectId = objectId;
    chest.objectName = std::string(object->GetName());
    const LuaGameObject luaChest = LuaGame::GetObjectById(objectId);
    if (!luaChest.IsValid() || !luaChest.GetPrototypeName(chest.prototypeName) ||
        !luaChest.GetPosition(chest.position) || !luaChest.GetRotation(chest.rotation))
    {
        return false;
    }
    if (!luaChest.GetBelong(chest.belong))
    {
        chest.belong = -1;
    }
    if (!luaChest.GetLinearVelocity(chest.velocity))
    {
        chest.velocity = {};
    }
    if (const auto found = items.find(objectId); found != items.end())
    {
        for (const Item& item : found->second)
        {
            // the item itself (its affixes, condition)
            const EngineObject* const itemObject = EngineObject::Find(item.objectId);
            const std::optional<std::string> text = itemObject != nullptr ? itemObject->SaveXml() : std::nullopt;
            std::vector<std::uint8_t> serialized = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
            if (serialized.size() > NetworkProtocol::MaximumSerializedPartBytes)
            {
                serialized.clear();  // made of its prototype in the other games
            }
            chest.items.push_back({item.prototypeName, std::move(serialized), item.objectId});
        }
    }
    std::ranges::sort(chest.items);
    return true;
}

