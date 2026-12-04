// ClientChestsManager.cpp

#include "client/ClientChestsManager.h"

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

void ClientChestsManager::ForgetAll()
{
    ChestsManager::ForgetAll();
    physicsCopies.Clear();
    serverPresent.clear();
    waitingEvents.clear();
    ownWindowFilling = false;
}

void ClientChestsManager::UpdateRole(double now)
{
    listener.SetBlocking(session.IsConnected());
    UpdateClient(now);
    FillOwnWindowWhenReady();
}

bool ClientChestsManager::CloseOwnWindowGround()
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    int truckId = -1;
    if (!truck.IsValid() || !truck.GetId(truckId) || EngineGame::GetInventoryWindowVehicleId() != truckId)
    {
        return false;
    }
    if (ownWindowFilling && IsOwnWindowGroundEmpty())
    {
        return true;
    }
    EngineVehicle* const vehicle = truck.GetEngineVehicle();
    if (vehicle == nullptr || !vehicle->CloseGround())
    {
        Log::Write("chests: the open inventory window's ground could not close");
        return false;
    }
    if (listener.IsBlocking())
    {
        RemoveOwnCreated();
    }
    return true;
}

void ClientChestsManager::FillOwnWindow()
{
    ownWindowFilling = true;
    FillOwnWindowWhenReady();
}

void ClientChestsManager::FillOwnWindowWhenReady()
{
    if (!ownWindowFilling || IsOwnWindowDragging() || EngineGame::IsRemovingObjects())
    {
        return;
    }
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    int truckId = -1;
    if (!truck.IsValid() || !truck.GetId(truckId) || EngineGame::GetInventoryWindowVehicleId() != truckId)
    {
        ownWindowFilling = false;  // closed meanwhile: its next opening fills it
        return;
    }
    if (!IsOwnWindowGroundEmpty())
    {
        // dropped onto the closed ground meanwhile: that goes into a chest first, as the window's
        // closing puts it (a client's own new chest is removed: the fill waits for that again)
        ownWindowFilling = CloseOwnWindowGround();
        return;
    }
    ownWindowFilling = false;
    if (!EngineGame::FillInventoryWindow())
    {
        Log::Write("chests: the open inventory window could not be filled again");
    }
}

bool ClientChestsManager::IsOwnWindowGroundEmpty()
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    const EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    const EngineRepository* const ground = vehicle != nullptr ? vehicle->GetGroundRepository() : nullptr;
    return ground == nullptr || ground->GetItems().empty();
}

std::vector<std::int32_t> ClientChestsManager::GetOwnWindowChestIds()
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    int truckId = -1;
    if (!truck.IsValid() || !truck.GetId(truckId) || EngineGame::GetInventoryWindowVehicleId() != truckId)
    {
        return {};
    }
    const EngineVehicle* const vehicle = truck.GetEngineVehicle();
    const EngineRepository* const ground = vehicle != nullptr ? vehicle->GetGroundRepository() : nullptr;
    return ground != nullptr ? ground->GetChestIds() : std::vector<std::int32_t>{};
}

bool ClientChestsManager::IsOwnWindowDragging()
{
    return EngineGame::GetInventoryWindowVehicleId() >= 0 && EngineGame::IsDraggingItem();
}

void ClientChestsManager::UpdateClient(double now)
{
    physicsCopies.ForgetObjects(listener.TakeRemoved());
    listener.TakeMoves();  // its own copies are not watched; nothing of this game's moves goes out
    if (!session.IsConnected())
    {
        listener.TakeCreated();
        waitingEvents.clear();
        return;
    }
    for (const ReceivedPhysicsMove& received : clientSession.TakePhysicsMoves(PhysicsMove::Kind::Chest))
    {
        physicsCopies.Follow(received);
    }
    physicsCopies.Update(now);
    RemoveOwnCreated();
    // the events that came during a drag in the own inventory window, now that it ended
    if (!waitingEvents.empty() && !IsOwnWindowDragging())
    {
        const bool closed =
            std::ranges::any_of(waitingEvents, [this](const SceneEvent& event) { return ChangesOwnWindow(event); }) &&
            CloseOwnWindowGround();
        for (const SceneEvent& sceneEvent : std::exchange(waitingEvents, {}))
        {
            ApplyEvent(sceneEvent);
        }
        if (closed)
        {
            FillOwnWindow();
        }
    }
}

// a script's box (the host's comes as a copy), a full truck's overflow, an inventory window
// ground's loose items (the host's game makes the box of its puppet, and it comes as a copy too)
void ClientChestsManager::RemoveOwnCreated()
{
    for (const int objectId : listener.TakeCreated())
    {
        if (const EngineObject* const object = EngineObject::Find(objectId); object != nullptr)
        {
            Log::Write("chests: this game's chest {} '{}' removed (the chests are the host's)", objectId,
                       object->GetName());
            RemoveWithItems(objectId);
            ++removedOwnCount;
        }
    }
}

// The own open inventory window's ground gives the chests their items back first and shows the
// chests as the host has them afterwards: the window follows the host's chests while it is open.
void ClientChestsManager::Apply(const SceneEvent& sceneEvent)
{
    if (!waitingEvents.empty() || IsOwnWindowDragging())
    {
        waitingEvents.push_back(sceneEvent);
        return;
    }
    const bool closed = ChangesOwnWindow(sceneEvent) && CloseOwnWindowGround();
    ApplyEvent(sceneEvent);
    if (closed)
    {
        FillOwnWindow();
    }
}

bool ClientChestsManager::ChangesOwnWindow(const SceneEvent& sceneEvent) const
{
    if (EngineGame::GetInventoryWindowVehicleId() < 0)
    {
        return false;
    }
    const auto* const changes = std::get_if<SceneEvents::Chests>(&sceneEvent);
    if (changes == nullptr)
    {
        return true;  // all of the host's: the chests not among them go
    }
    const std::vector<std::int32_t> groundChests = GetOwnWindowChestIds();
    for (const SceneChest& chest : changes->chests)
    {
        const int copyId = physicsCopies.Find(chest.serverObjectId);
        if (copyId < 0 ? !chest.removed : std::ranges::find(groundChests, copyId) != groundChests.end())
        {
            return true;
        }
    }
    return false;
}

void ClientChestsManager::ApplyEvent(const SceneEvent& sceneEvent)
{
    if (const auto* const changes = std::get_if<SceneEvents::Chests>(&sceneEvent))
    {
        for (const SceneChest& chest : changes->chests)
        {
            ApplyChest(chest);
        }
        return;
    }
    const auto& present = std::get<SceneEvents::PresentChests>(sceneEvent);
    for (const SceneChest& chest : present.chests)
    {
        ApplyChest(chest);
        serverPresent.insert(chest.serverObjectId);
    }
    if (!present.presentComplete)
    {
        return;
    }
    // all of the host's are here: the others go (copies of chests gone meanwhile, this game's own)
    std::set<int> keep;
    std::vector<std::int32_t> gone;
    for (const auto& [serverObjectId, copyId] : physicsCopies.GetAll())
    {
        if (serverPresent.contains(serverObjectId))
        {
            keep.insert(copyId);
        }
        else
        {
            gone.push_back(serverObjectId);
        }
    }
    for (const std::int32_t serverObjectId : gone)
    {
        physicsCopies.Remove(serverObjectId);
    }
    const std::set<int> chests = listener.GetChests();  // RemoveWithItems does not change it at once
    unsigned removed = 0;
    for (const int objectId : chests)
    {
        if (!keep.contains(objectId))
        {
            RemoveWithItems(objectId);
            ++removed;
        }
    }
    Log::Write("chests: the host has {}; {} here removed", serverPresent.size(), removed);
    serverPresent.clear();
}

void ClientChestsManager::ApplyChest(const SceneChest& serverChest)
{
    const int copyId = physicsCopies.Find(serverChest.serverObjectId);
    const bool exists = copyId >= 0 && listener.GetChests().contains(copyId) && EngineObject::Find(copyId) != nullptr;
    if (serverChest.removed)
    {
        if (exists)
        {
            RemoveWithItems(copyId);
            ++appliedCount;
        }
        physicsCopies.Remove(serverChest.serverObjectId);
        return;
    }
    if (!exists)
    {
        if (copyId >= 0)
        {
            Log::Write("chests: the copy {} of the host's {} is gone here; made again with {} item(s)", copyId,
                       serverChest.serverObjectId, serverChest.items.size());
        }
        if (const int objectId = CreateCopy(serverChest); objectId >= 0)
        {
            physicsCopies
                .Add(serverChest.serverObjectId, objectId, std::format("chest {}", serverChest.serverObjectId),
                     serverChest.moveSequence)
                .Reset(serverChest.position, serverChest.rotation);
            ++appliedCount;
        }
        else
        {
            physicsCopies.Remove(serverChest.serverObjectId);
        }
        return;
    }
    // its rest place only when no later move of it came (a change sent again arrives late); a
    // moving one's place comes with its moves
    if (PhysicsPuppetController* const puppet =
            physicsCopies.TakeLater(serverChest.serverObjectId, serverChest.moveSequence);
        puppet != nullptr && serverChest.velocity.Length() == 0.0f)
    {
        puppet->AddRest(serverChest.position, serverChest.rotation);
    }
    MatchItems(copyId, serverChest.items);
    ++appliedCount;
}

int ClientChestsManager::CreateCopy(const SceneChest& serverChest)
{
    listener.SetCreatingOwn(true);
    const LuaGameObject luaChest = LuaGame::CreateObject(serverChest.prototypeName, serverChest.objectName, serverChest.belong);
    listener.SetCreatingOwn(false);
    int objectId = -1;
    if (!luaChest.IsValid() || !luaChest.GetId(objectId))
    {
        Log::Write("chests: the host's '{}' {} could not be made here", serverChest.prototypeName, serverChest.serverObjectId);
        return -1;
    }
    MatchItems(objectId, serverChest.items);
    Log::Write("chests: the host's '{}' {} made here as {} with {} item(s)", serverChest.prototypeName,
               serverChest.serverObjectId, objectId, serverChest.items.size());
    return objectId;
}

// The copy's items become the host's: each one made of its serialized object (its affixes,
// condition; one without: of its prototype). builtItems remembers what each item here was made of
// and which of the host's it is, so one is made once and the inventory window names the host's.
void ClientChestsManager::MatchItems(int chestId, const std::vector<SceneChestItem>& serverItems)
{
    std::erase_if(builtItems, [](const auto& entry) { return EngineObject::Find(entry.first) == nullptr; });
    std::vector<Item> own = ReadItems({chestId})[chestId];
    std::vector<const SceneChestItem*> missing;
    for (const SceneChestItem& serverItem : serverItems)
    {
        const auto found = std::ranges::find_if(own, [&](const Item& item)
                                                { const auto built = builtItems.find(item.objectId);
                                                  return built != builtItems.end() &&
                                                         built->second.serverObjectId == serverItem.serverObjectId &&
                                                         built->second.serialized == serverItem.serialized; });
        if (found != own.end())
        {
            own.erase(found);
        }
        else
        {
            missing.push_back(&serverItem);
        }
    }
    for (const Item& extra : own)
    {
        builtItems.erase(extra.objectId);
        if (const LuaGameObject item = LuaGame::GetObjectById(extra.objectId); item.IsValid())
        {
            item.Remove();
        }
    }
    if (missing.empty())
    {
        return;
    }
    const LuaGameObject luaChest = LuaGame::GetObjectById(chestId);
    for (const SceneChestItem* serverItem : missing)
    {
        const std::optional<std::string> text =
            serverItem->serialized.empty() ? std::nullopt : ObjectXmlCodec::Decode(serverItem->serialized);
        const int loadedId = text ? EngineObject::LoadXml(*text, std::string()) : -1;
        const LuaGameObject item =
            loadedId >= 0 ? LuaGame::GetObjectById(loadedId) : LuaGame::CreateObject(serverItem->prototypeName, "", -1);
        if (!luaChest.IsValid() || !item.IsValid() || !luaChest.AddChild(item))
        {
            Log::Write("chests: item '{}' could not be put into chest {}", serverItem->prototypeName, chestId);
            if (item.IsValid())
            {
                item.Remove();
            }
            continue;
        }
        if (int itemId = -1; item.GetId(itemId))
        {
            builtItems[itemId] = {loadedId >= 0 ? serverItem->serialized : std::vector<std::uint8_t>(), serverItem->serverObjectId};
        }
    }
}

// The items first: each leaves the chest when the game deletes it.
void ClientChestsManager::RemoveWithItems(int chestId)
{
    const std::vector<Item> items = ReadItems({chestId})[chestId];
    for (const Item& item : items)
    {
        if (const LuaGameObject luaItem = LuaGame::GetObjectById(item.objectId); luaItem.IsValid())
        {
            luaItem.Remove();
        }
    }
    if (const LuaGameObject luaChest = LuaGame::GetObjectById(chestId); luaChest.IsValid())
    {
        luaChest.Remove();
    }
}
