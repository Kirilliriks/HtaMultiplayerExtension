// InventoryManager.cpp

#include "multiplayer/InventoryManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineWindow.h"
#include "network/ObjectXmlCodec.h"
#include "lua/LuaGame.h"

#include <algorithm>
#include <cstdlib>
#include <format>
#include <iterator>
#include <set>
#include <string>

bool InventoryManager::Start()
{
    started = listener.Start();
    listener.SetWindowFunction([this](const InventoryWindowEvent& event) { OnInventoryWindow(event); });
    listener.SetDragFunction([this](const ItemDraggedEvent& event) { OnItemDragged(event); });
    listener.SetItemsChangeFunction([this](const RepositoryItemsChangeEvent& event)
                                    { return ownTrunkChanges > 0 ? EventResult::Continue : OnItemsChange(event); });
    if (!listener.HasItemsChangeEvent())
    {
        Log::Write("inventory: the scripts' trunk changes are not seen (RepositoryItemsChangeEvent missing)");
    }
    return started;
}

std::optional<std::vector<NetworkProtocol::InventoryItem>> InventoryManager::Read(const EngineVehicle* vehicle)
{
    if (vehicle == nullptr)
    {
        return std::nullopt;
    }
    const EngineRepository* const cargo = vehicle->GetCargoRepository();
    if (cargo == nullptr)
    {
        return std::vector<NetworkProtocol::InventoryItem>{};  // no basket: it carries nothing
    }
    return ReadRepository(*cargo);
}

InventoryManager::TrunkObjects InventoryManager::ReadTrunkObjects(const EngineVehicle* vehicle)
{
    TrunkObjects objects;
    const EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
    if (cargo == nullptr)
    {
        return objects;
    }
    for (const EngineRepositoryItem& item : cargo->GetItems())
    {
        // by the object's own prototype: an object's item names its prototype's resource type
        if (const EngineObject* const object =
                item.kind == EngineRepositoryItem::Kind::Object ? EngineObject::Find(item.objectId) : nullptr)
        {
            objects.emplace_back(item.objectId, object->GetPrototypeId());
        }
    }
    return objects;
}

std::vector<std::int32_t> InventoryManager::FindEnteredObjects(const TrunkObjects& before, const TrunkObjects& after,
                                                               const std::vector<NetworkProtocol::InventoryItem>& kinds)
{
    std::set<std::int32_t> was;
    for (const auto& [objectId, prototypeId] : before)
    {
        was.insert(objectId);
    }
    std::vector<std::int32_t> entered;
    for (const NetworkProtocol::InventoryItem& kind : kinds)
    {
        std::int32_t left = kind.amount;
        for (const auto& [objectId, prototypeId] : after)
        {
            if (left > 0 && prototypeId == kind.prototypeId && !was.contains(objectId))
            {
                entered.push_back(objectId);
                --left;
            }
        }
    }
    return entered;
}

bool InventoryManager::EmptyTrunk(EngineVehicle& vehicle)
{
    EngineRepository* const cargo = vehicle.GetCargoRepository();
    if (cargo == nullptr)
    {
        return true;
    }
    for (const NetworkProtocol::InventoryItem& item : ReadRepository(*cargo))
    {
        cargo->RemoveItems(item.prototypeId, item.amount);
    }
    return cargo->GetItems().empty();
}

std::vector<NetworkProtocol::InventoryItem> InventoryManager::ReadRepository(const EngineRepository& repository)
{
    std::vector<NetworkProtocol::InventoryItem> inventory;
    std::map<std::int32_t, std::int32_t> amounts;  // by prototype id
    for (const EngineRepositoryItem& item : repository.GetItems())
    {
        if (item.kind == EngineRepositoryItem::Kind::Object)
        {
            const EngineObject* const object = EngineObject::Find(item.objectId);
            const int prototypeId = object != nullptr ? object->GetPrototypeId() : item.prototypeId;
            if (prototypeId >= 0)
            {
                ++amounts[prototypeId];
            }
        }
        else if (item.prototypeId >= 0 && item.amount > 0)
        {
            amounts[item.prototypeId] += item.amount;
        }
    }
    for (const auto& [prototypeId, amount] : amounts)
    {
        if (inventory.size() == NetworkProtocol::MaximumInventoryItems)
        {
            break;
        }
        inventory.push_back({prototypeId, amount});
    }
    return inventory;
}

void InventoryManager::Update(const VehiclesManager& vehiclesManager, const std::set<int>& changedAppearances,
                              double now)
{
    if (!session.IsStarted())
    {
        return;
    }
    UpdateRole(vehiclesManager, changedAppearances, now);
}

std::map<std::string, std::int32_t> InventoryManager::SetTrunk(const WrappedVehicle& truck,
                                                               const std::map<std::string, std::int32_t>& wanted,
                                                               unsigned& changes)
{
    const OwnTrunkChangeScope own;
    std::map<std::string, std::int32_t> differences = wanted;  // wanted - has
    if (const std::optional<std::vector<NetworkProtocol::InventoryItem>> current = Read(truck.GetEngineVehicle()))
    {
        for (const NetworkProtocol::InventoryItem& item : *current)
        {
            const std::string_view name = EnginePrototype::GetName(item.prototypeId);
            if (!name.empty())
            {
                differences[std::string(name)] -= item.amount;
            }
        }
    }
    std::map<std::string, std::int32_t> notDone;
    for (const bool removing : {true, false})
    {
        for (const auto& [name, difference] : differences)
        {
            if (difference == 0 || (difference < 0) != removing)
            {
                continue;
            }
            const int amount = std::abs(difference);
            bool result = false;
            bool done = false;
            if (removing)
            {
                done = truck.RemoveItems(name, amount, result) && result;
            }
            else
            {
                bool fits = false;
                done = truck.CanPlaceItems(name, amount, fits) && fits && truck.AddItems(name, amount, result) && result;
            }
            if (done)
            {
                ++changes;
            }
            else
            {
                notDone[name] = difference;
            }
        }
    }
    return notDone;
}

bool InventoryManager::ChangeTrunk(const WrappedVehicle& truck, std::int32_t prototypeId, std::int32_t count)
{
    const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunkNow = Read(truck.GetEngineVehicle());
    const std::string_view name = EnginePrototype::GetName(prototypeId);
    if (!trunkNow || name.empty())
    {
        return false;
    }
    std::map<std::string, std::int32_t> before;
    for (const NetworkProtocol::InventoryItem& item : *trunkNow)
    {
        before[std::string(EnginePrototype::GetName(item.prototypeId))] += item.amount;
    }
    std::map<std::string, std::int32_t> wanted = before;
    std::int32_t& amount = wanted[std::string(name)];
    if (amount + count < 0)
    {
        return false;
    }
    amount += count;
    unsigned changes = 0;
    if (!SetTrunk(truck, wanted, changes).empty())
    {
        SetTrunk(truck, before, changes);  // back as it was
        return false;
    }
    return true;
}

std::int32_t InventoryManager::CountItems(const std::vector<NetworkProtocol::InventoryItem>& items)
{
    std::int32_t count = 0;
    for (const NetworkProtocol::InventoryItem& item : items)
    {
        count += item.amount;
    }
    return count;
}

std::string InventoryManager::ListItems(const std::vector<NetworkProtocol::InventoryItem>& items)
{
    std::string list;
    for (const NetworkProtocol::InventoryItem& item : items)
    {
        list += std::format("{}'{}' {}", list.empty() ? "" : ", ", EnginePrototype::GetName(item.prototypeId), item.amount);
    }
    return list.empty() ? "nothing" : list;
}
