// ServerTownStoragesManager.cpp

#include "server/ServerTownStoragesManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"
#include "lua/LuaGame.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"

#include <algorithm>
#include <array>
#include <format>

void ServerTownStoragesManager::ForgetAll()
{
    TownStoragesManager::ForgetAll();
    resend.clear();
}

void ServerTownStoragesManager::UpdateRole()
{
    if (session.IsConnected())
    {
        UpdateServer();
        return;
    }
    listener.TakeChanged();
    resend.clear();
}

void ServerTownStoragesManager::RestockBought(EngineTown& town, const std::vector<std::int32_t>& objectIds)
{
    for (const std::int32_t objectId : objectIds)
    {
        // the bought object itself: in the buyer's truck now (a deal that left it in a storage offers it still)
        const EngineObject* const bought = EngineObject::Find(objectId);
        const auto inStorage = [&town, bought](EngineTown::StorageKind kind)
        { return bought->GetParentRepository() == town.GetStorage(kind); };
        if (bought == nullptr || !town.IsOwnOffer(objectId) || std::ranges::any_of(StorageKinds, inStorage))
        {
            continue;  // gone, a player's (sold into the storage), or still offered
        }
        const std::string prototypeName(EnginePrototype::GetName(bought->GetPrototypeId()));
        // as the level's file puts one there: the prototype as the game makes it
        const LuaGameObject made = prototypeName.empty() ? LuaGameObject() : LuaGame::CreateObject(prototypeName, "", -1);
        int madeId = -1;
        const EngineObject* const object = made.GetId(madeId) ? EngineObject::Find(madeId) : nullptr;
        // listed in the bought one's place: the saves keep it as the town's, and the game's own removal of what is
        // not listed (as it loads the level again?) keeps it; the bought one, sold back, is a player's
        if (object != nullptr && town.PutIntoStorage(*object))
        {
            town.ReplaceOwnOffer(objectId, madeId);
            Log::Write("storages: '{}' offers '{}' again (object {})", town.GetName(), prototypeName, madeId);
            continue;
        }
        Log::Write("storages: '{}' cannot offer '{}' again", town.GetName(), prototypeName);
        if (made.IsValid())
        {
            made.Remove();
        }
    }
}

std::vector<SceneEvent> ServerTownStoragesManager::CollectStorages()
{
    std::vector<SceneEvent> parts;
    for (const EngineTown* const town : EngineTown::GetAll())
    {
        if (town->GetName().empty())
        {
            continue;
        }
        const SceneTownStorages storages = ReadTown(*town);
        if (storages.items.empty() &&
            std::ranges::none_of(StorageKinds, [town](EngineTown::StorageKind kind) { return town->GetStorage(kind) != nullptr; }))
        {
            continue;  // no workshop with storages
        }
        for (SceneEvent& part : NetworkProtocol::SplitTownStorages(storages))
        {
            parts.push_back(std::move(part));
        }
    }
    return parts;
}

SceneTownStorages ServerTownStoragesManager::ReadTown(const EngineTown& town)
{
    SceneTownStorages storages;
    storages.townName = std::string(town.GetName());
    unsigned stacks = 0;
    for (const EngineTown::StorageKind kind : StorageKinds)
    {
        const EngineRepository* const storage = town.GetStorage(kind);
        if (storage == nullptr)
        {
            continue;
        }
        for (const EngineRepositoryItem& item : storage->GetItems())
        {
            const EngineObject* const object =
                item.kind == EngineRepositoryItem::Kind::Object ? EngineObject::Find(item.objectId) : nullptr;
            if (object == nullptr)
            {
                stacks += item.kind == EngineRepositoryItem::Kind::Object ? 0 : 1;
                continue;
            }
            SceneStorageItem& entry = storages.items.emplace_back();
            entry.serverObjectId = item.objectId;
            entry.storageKind = static_cast<std::uint8_t>(kind);
            entry.column = static_cast<std::int16_t>(item.column);
            entry.row = static_cast<std::int16_t>(item.row);
            const std::optional<std::string> text = object->SaveXml();
            entry.objectData = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
            if (entry.objectData.empty())
            {
                Log::Write("storages: '{}' object {} cannot be serialized; not sent", storages.townName, item.objectId);
                storages.items.pop_back();
            }
        }
    }
    if (stacks != 0)
    {
        Log::Write("storages: '{}' keeps {} stacks besides objects; they are not sent", storages.townName, stacks);
    }
    return storages;
}

void ServerTownStoragesManager::UpdateServer()
{
    const std::set<std::uintptr_t> changed = listener.TakeChanged();
    if (changed.empty() && resend.empty())
    {
        return;
    }
    for (const EngineTown* const town : EngineTown::GetAll())
    {
        const std::string townName(town->GetName());
        const bool storageChanged = std::ranges::any_of(
            StorageKinds, [&](EngineTown::StorageKind kind) { return changed.contains(AddressOf(town->GetStorage(kind))); });
        if (townName.empty() || !(resend.erase(townName) > 0 || storageChanged))
        {
            continue;
        }
        const SceneTownStorages storages = ReadTown(*town);
        Log::Write("storages: '{}' changed here ({} items), sent to the clients", townName, storages.items.size());
        for (const SceneEvent& part : NetworkProtocol::SplitTownStorages(storages))
        {
            sentCount += static_cast<unsigned>(std::get<SceneEvents::TownStorages>(part).townStorages.items.size());
            serverSession.SendSceneEvent(part);
        }
    }
    resend.clear();  // towns not in this game
}

std::optional<std::int32_t> ServerTownStoragesManager::FindStorageObject(const EngineTown& town, EngineTown::StorageKind kind,
                                                                   std::int32_t prototypeId,
                                                                   const std::vector<std::int32_t>& preferredIds,
                                                                   const std::set<std::int32_t>& skippedIds)
{
    if (prototypeId < 0)
    {
        return std::nullopt;
    }
    std::vector<EngineRepositoryItem> items;
    for (const EngineTown::StorageKind storageKind : StorageKinds)
    {
        const EngineRepository* const storage =
            kind == EngineTown::StorageKind::ByPrototype || kind == storageKind ? town.GetStorage(storageKind) : nullptr;
        if (storage != nullptr)
        {
            const std::vector<EngineRepositoryItem> storageItems = storage->GetItems();
            items.insert(items.end(), storageItems.begin(), storageItems.end());
        }
    }
    std::optional<std::int32_t> found;
    for (const EngineRepositoryItem& item : items)
    {
        const EngineObject* const object =
            item.kind == EngineRepositoryItem::Kind::Object ? EngineObject::Find(item.objectId) : nullptr;
        if (object == nullptr || object->GetPrototypeId() != prototypeId || skippedIds.contains(item.objectId))
        {
            continue;
        }
        if (std::ranges::find(preferredIds, item.objectId) != preferredIds.end())
        {
            return item.objectId;
        }
        if (!found)
        {
            found = item.objectId;
        }
    }
    return found;
}
