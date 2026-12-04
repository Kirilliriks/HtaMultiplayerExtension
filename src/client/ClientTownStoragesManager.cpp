// ClientTownStoragesManager.cpp

#include "client/ClientTownStoragesManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"

#include <algorithm>
#include <array>
#include <format>
#include <utility>

void ClientTownStoragesManager::ForgetAll()
{
    TownStoragesManager::ForgetAll();
    receiving.clear();
    copies.clear();
    waiting.clear();
    tradedObjectId = -1;
    heldObjectId = -1;
    heldTownName.clear();
}

// its own trades change its storages until the server's town comes
void ClientTownStoragesManager::UpdateRole()
{
    listener.TakeChanged();
    if (EngineGame::IsDraggingItem())
    {
        return;
    }
    for (const auto& [townName, serverItems] : std::exchange(waiting, {}))
    {
        Mirror(townName, serverItems);
    }
    if (tradedObjectId < 0 && heldObjectId >= 0)
    {
        RemoveHeldObject();
    }
}

void ClientTownStoragesManager::RemoveHeldObject()
{
    const std::int32_t objectId = std::exchange(heldObjectId, -1);
    EngineTown* const town = EngineTown::FindByName(heldTownName);
    EngineObject* const object = EngineObject::Find(objectId);
    // a copy a later mirror kept is the server's again; one the deal took lies in no storage
    if (town == nullptr || object == nullptr || FindServerObjectId(objectId))
    {
        return;
    }
    const auto inStorage = [town, object](EngineTown::StorageKind kind)
    { return AddressOf(object->GetParentRepository()) == AddressOf(town->GetStorage(kind)); };
    if (std::ranges::any_of(StorageKinds, inStorage) && object->RemoveFromRepository())
    {
        RefreshViews(*town);
        Log::Write("storages: '{}': the object {} the exchange window showed is removed (not the host's)", heldTownName,
                   objectId);
    }
}

void ClientTownStoragesManager::SetTradedObject(std::int32_t objectId)
{
    tradedObjectId = objectId;
}

void ClientTownStoragesManager::RefreshViews(EngineTown& town)
{
    for (const EngineTown::StorageKind kind : StorageKinds)
    {
        if (EngineRepository* const storage = town.GetStorage(kind))
        {
            storage->RefreshViews();
        }
    }
}

std::optional<std::int32_t> ClientTownStoragesManager::FindServerObjectId(std::int32_t objectId) const
{
    for (const auto& [townName, townCopies] : copies)
    {
        for (const auto& [serverObjectId, copyId] : townCopies)
        {
            if (copyId == objectId)
            {
                return serverObjectId;
            }
        }
    }
    return std::nullopt;
}

void ClientTownStoragesManager::Apply(const SceneEvents::TownStorages& sceneEvent)
{
    const SceneTownStorages& part = sceneEvent.townStorages;
    std::vector<SceneStorageItem>& items = receiving[part.townName];
    items.insert(items.end(), part.items.begin(), part.items.end());
    if (part.complete)
    {
        const std::vector<SceneStorageItem> serverItems = std::move(items);
        receiving.erase(part.townName);
        Mirror(part.townName, serverItems);
    }
}

void ClientTownStoragesManager::Mirror(const std::string& townName, const std::vector<SceneStorageItem>& serverItems)
{
    EngineTown* const town = EngineTown::FindByName(townName);
    if (town == nullptr)
    {
        Log::Write("storages: the host's town '{}' is not in this game (another level?)", townName);
        if (syncInspector)
        {
            syncInspector->ReportDesync(DesyncReport::TownStockNotApplied(townName, "its storages came, and it is not in this game"));
        }
        return;
    }
    if (EngineGame::IsDraggingItem())
    {
        // the dragged cell names an item of a storage or of the trunk, and the views' cells cannot be made anew under
        // it: a removed copy would be drawn after its deletion, a made one could move the items it names
        waiting[townName] = serverItems;
        return;
    }
    std::map<std::int32_t, std::int32_t>& townCopies = copies[townName];
    std::map<std::int32_t, std::int32_t> mirrored;  // host id -> own copy, as the host's town is now
    std::set<std::int32_t> kept;
    unsigned created = 0;
    unsigned failed = 0;
    for (const SceneStorageItem& item : serverItems)
    {
        const auto kind = static_cast<EngineTown::StorageKind>(item.storageKind);
        const std::uintptr_t storage = AddressOf(town->GetStorage(kind));
        if (storage == 0)
        {
            ++failed;
            continue;
        }
        // a copy still lying in that storage stays (one the player bought is in its truck now)
        if (const auto copy = townCopies.find(item.serverObjectId); copy != townCopies.end())
        {
            const EngineObject* const object = EngineObject::Find(copy->second);
            if (object != nullptr && AddressOf(object->GetParentRepository()) == storage)
            {
                mirrored[item.serverObjectId] = copy->second;
                kept.insert(copy->second);
                continue;
            }
        }
        if (const std::optional<std::int32_t> objectId = PutIntoStorage(*town, item, kind))
        {
            mirrored[item.serverObjectId] = *objectId;
            kept.insert(*objectId);
            ++created;
        }
        else
        {
            ++failed;
        }
    }
    // everything else: what the level's file put there before this was known, what the player sold; the object the
    // open exchange window trades stays until it closes (the window shows that very object)
    unsigned removed = 0;
    for (const EngineTown::StorageKind kind : StorageKinds)
    {
        const EngineRepository* const storage = town->GetStorage(kind);
        for (const EngineRepositoryItem& item : storage != nullptr ? storage->GetItems() : std::vector<EngineRepositoryItem>{})
        {
            EngineObject* const object =
                item.kind == EngineRepositoryItem::Kind::Object && !kept.contains(item.objectId)
                    ? EngineObject::Find(item.objectId)
                    : nullptr;
            if (object != nullptr && item.objectId == tradedObjectId)
            {
                heldObjectId = item.objectId;
                heldTownName = townName;
            }
            else if (object != nullptr && object->RemoveFromRepository())
            {
                ++removed;
            }
        }
    }
    townCopies = std::move(mirrored);
    // in this update, before the frame draws them
    if (created != 0 || removed != 0)
    {
        RefreshViews(*town);
    }
    Log::Write("storages: '{}' is the host's: {} items ({} made here{}), {} own removed", townName, serverItems.size(),
               created, failed != 0 ? std::format(", {} could not be", failed) : std::string(), removed);
    if (syncInspector && failed != 0)
    {
        syncInspector->ReportDesync(DesyncReport::TownStockNotApplied(
            townName, std::format("{} of its {} storage items could not be made here", failed, serverItems.size())));
    }
}

std::optional<std::int32_t> ClientTownStoragesManager::PutIntoStorage(EngineTown& town, const SceneStorageItem& item,
                                                                EngineTown::StorageKind kind)
{
    // the host's very object (a truck with its parts, guns and their affixes, an item with its own)
    const std::optional<std::string> text = ObjectXmlCodec::Decode(item.objectData);
    int objectId = -1;
    {
        // the mod's own object: no world vehicle, nothing a client's blocking refuses
        const WorldVehiclesListener::OwnCreationScope own;
        objectId = text ? EngineObject::LoadXml(*text, std::string()) : -1;
    }
    EngineObject* const object = objectId >= 0 ? EngineObject::Find(objectId) : nullptr;
    if (object == nullptr)
    {
        Log::Write("storages: the host's object {} could not be made for '{}'", item.serverObjectId, town.GetName());
        return std::nullopt;
    }
    if (!town.PutIntoStorage(*object, kind, item.column, item.row))
    {
        LuaGame::GetObjectById(objectId).Remove();
        return std::nullopt;
    }
    return objectId;
}
