// ClientInventoryManager.cpp

#include "client/ClientInventoryManager.h"

#include "multiplayer/InventoryCheck.h"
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

namespace
{
    // the trunk's item objects at their cells, by object id (the order of the repository's records says nothing)
    std::vector<NetworkProtocol::TrunkCell> ReadTrunkCells(const EngineVehicle* vehicle)
    {
        std::vector<NetworkProtocol::TrunkCell> cells;
        const EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
        if (cargo == nullptr)
        {
            return cells;
        }
        for (const EngineRepositoryItem& item : cargo->GetItems())
        {
            if (item.kind == EngineRepositoryItem::Kind::Object)
            {
                cells.push_back({item.objectId, item.column, item.row});
            }
        }
        std::ranges::sort(cells, {}, &NetworkProtocol::TrunkCell::objectId);
        return cells;
    }
}

// client: the host's trunk is laid out as its puppet's (the cells it sent), so the places free in this game's trunk
// are the ones free in the host's, which does the window's moves at the cells this game tells it
unsigned ClientInventoryManager::ArrangeAsServer(const WrappedPlayerVehicle& truck,
                                                 const std::vector<NetworkProtocol::SerializedItem>& objects,
                                                 const std::vector<NetworkProtocol::ObjectPair>& pairs)
{
    EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
    if (cargo == nullptr)
    {
        return 0;
    }
    std::map<std::int32_t, std::int32_t> own;  // host object id -> this game's
    for (const NetworkProtocol::ObjectPair& pair : pairs)
    {
        own[pair.serverObjectId] = pair.objectId;
    }
    std::map<std::int32_t, std::pair<std::int32_t, std::int32_t>> current;
    for (const NetworkProtocol::TrunkCell& cell : ReadTrunkCells(vehicle))
    {
        current[cell.objectId] = {cell.column, cell.row};
    }
    std::vector<EngineProtocolRepositoryCell> cells;
    unsigned moving = 0;
    for (const NetworkProtocol::SerializedItem& object : objects)
    {
        const auto ownId = own.find(object.objectId);
        if (object.gadgetSlot >= 0 || object.column < 0 || object.row < 0 || ownId == own.end())
        {
            continue;
        }
        cells.push_back({ownId->second, object.column, object.row});
        const auto at = current.find(ownId->second);
        if (at != current.end() && at->second != std::pair{object.column, object.row})
        {
            ++moving;
        }
    }
    if (moving == 0)
    {
        return 0;
    }
    const int placed = cargo->ArrangeObjects(cells);
    if (placed != static_cast<int>(cells.size()))
    {
        Log::Write("inventory: {} of the host's {} trunk item(s) at its cells here; the others at free places", placed,
                   cells.size());
    }
    return moving;
}

// client: the counts are the host's already (SetTrunk); each of the host's item objects takes the
// place of one of its prototype here: one made of it before stays (builtTrunkObjects: the same host
// object, made of the same serialization), else a plain one the counts made becomes it (made of its
// serialization: its affixes, condition; none, or one that cannot be made: the plain one is it).
// pairs: which own object each of the host's is (OwnInventoryApplied): the client's requests name
// its own objects, the host finds its own by these.
unsigned ClientInventoryManager::ApplyTrunkObjects(const WrappedPlayerVehicle& truck,
                                             const std::vector<NetworkProtocol::SerializedItem>& objects,
                                             std::vector<NetworkProtocol::ObjectPair>& pairs)
{
    EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
    if (cargo == nullptr)
    {
        return 0;
    }
    std::map<std::int32_t, std::vector<std::int32_t>> present;  // prototype id -> the trunk's objects of it
    std::set<std::int32_t> presentIds;
    for (const auto& [objectId, prototypeId] : ReadTrunkObjects(vehicle))
    {
        present[prototypeId].push_back(objectId);
        presentIds.insert(objectId);
    }
    std::erase_if(builtTrunkObjects, [&presentIds](const auto& entry) { return !presentIds.contains(entry.first); });
    std::set<std::int32_t> matched;
    std::vector<const NetworkProtocol::SerializedItem*> missing;
    for (const NetworkProtocol::SerializedItem& object : objects)
    {
        if (object.gadgetSlot >= 0)
        {
            continue;  // the cabin's (ApplyGadgets)
        }
        const std::vector<std::int32_t>& ids = present[object.prototypeId];
        const auto same = std::ranges::find_if(ids, [&](std::int32_t id)
                                               { const auto built = builtTrunkObjects.find(id);
                                                 return !matched.contains(id) && built != builtTrunkObjects.end() &&
                                                        built->second.serverObjectId == object.objectId &&
                                                        built->second.serialized == object.serialized; });
        if (same != ids.end())
        {
            matched.insert(*same);
            pairs.push_back({object.objectId, *same});
        }
        else
        {
            missing.push_back(&object);
        }
    }
    unsigned made = 0;
    for (const NetworkProtocol::SerializedItem* object : missing)
    {
        const std::vector<std::int32_t>& ids = present[object->prototypeId];
        const auto plain = std::ranges::find_if(ids, [&](std::int32_t id) { return !matched.contains(id); });
        EngineObject* const plainObject = plain != ids.end() ? EngineObject::Find(*plain) : nullptr;
        if (plainObject == nullptr)
        {
            Log::Write("inventory: no item of prototype {} here for the host's {} (the counts differ)", object->prototypeId,
                       object->objectId);
            continue;
        }
        matched.insert(*plain);
        std::int32_t own = *plain;
        if (const std::optional<std::string> text =
                object->serialized.empty() ? std::nullopt : ObjectXmlCodec::Decode(object->serialized))
        {
            const int objectId = EngineObject::LoadXml(*text);
            // in the plain one's stead, its cells freed first: a full trunk has no room for both (a gun takes many
            // cells), and a plain one kept in its place is the item at full condition, priced so in this game's
            // shop; the plain one is back when the made one does not fit
            if (objectId < 0)
            {
                Log::Write("inventory: a serialized item of prototype {} cannot be loaded; the plain one is it",
                           object->prototypeId);
            }
            else if (!plainObject->ReplaceInRepository(objectId))
            {
                Log::Write("inventory: no room in the trunk for the serialized item of prototype {}; the plain one is it",
                           object->prototypeId);
                if (const LuaGameObject loaded = LuaGame::GetObjectById(objectId); loaded.IsValid())
                {
                    loaded.Remove();
                }
            }
            else
            {
                if (const LuaGameObject replaced = LuaGame::GetObjectById(*plain); replaced.IsValid())
                {
                    replaced.Remove();  // in no repository now
                }
                own = objectId;
                ++made;
            }
        }
        builtTrunkObjects[own] = {own == *plain ? std::vector<std::uint8_t>() : object->serialized, object->objectId};
        pairs.push_back({object->objectId, own});
    }
    return made;
}

// client: the cabin's gadgets are the host's (the OwnInventory objects with a gadget slot). A gadget here that is the
// host's one in its slot stays: by the host's object id it is a copy of (one made here of the host's, a trunk item of
// the host's or a chest item the inventory window put there). Any other comes off and is removed, and the host's is
// made of its serialization into its slot.
unsigned ClientInventoryManager::ApplyGadgets(const WrappedPlayerVehicle& truck,
                                        const std::vector<NetworkProtocol::SerializedItem>& objects,
                                        std::vector<NetworkProtocol::ObjectPair>& pairs)
{
    EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    if (vehicle == nullptr)
    {
        return 0;
    }
    std::map<std::int32_t, const NetworkProtocol::SerializedItem*> wanted;  // by slot
    for (const NetworkProtocol::SerializedItem& object : objects)
    {
        if (object.gadgetSlot >= 0)
        {
            wanted[object.gadgetSlot] = &object;
        }
    }
    const auto serverIdOf = [this](std::int32_t objectId)
    {
        if (const auto built = builtGadgets.find(objectId); built != builtGadgets.end())
        {
            return built->second;
        }
        if (const auto built = builtTrunkObjects.find(objectId); built != builtTrunkObjects.end())
        {
            return built->second.serverObjectId;
        }
        return chests.FindServerItemId(objectId).value_or(-1);
    };
    const auto remove = [](std::int32_t objectId)
    {
        if (const LuaGameObject object = LuaGame::GetObjectById(objectId); object.IsValid())
        {
            object.Remove();
        }
    };
    std::map<std::int32_t, std::int32_t> kept;  // own gadget -> the host's
    unsigned changes = 0;
    for (const auto& [slot, objectId] : vehicle->GetGadgets())
    {
        const auto want = wanted.find(slot);
        if (want != wanted.end() && serverIdOf(objectId) == want->second->objectId)
        {
            kept[objectId] = want->second->objectId;
            wanted.erase(want);
        }
        else if (vehicle->TakeGadget(slot, nullptr))
        {
            remove(objectId);  // in no repository now
            ++changes;
        }
    }
    for (const auto& [slot, object] : wanted)
    {
        const std::optional<std::string> text =
            object->serialized.empty() ? std::nullopt : ObjectXmlCodec::Decode(object->serialized);
        const int objectId = text ? EngineObject::LoadXml(*text) : -1;
        if (objectId < 0 || !vehicle->PutGadget(slot, nullptr, objectId))
        {
            Log::Write("inventory: the host's gadget {} of prototype {} cannot be made in gadget slot {} here",
                       object->objectId, object->prototypeId, slot);
            if (objectId >= 0)
            {
                remove(objectId);
            }
            continue;
        }
        kept[objectId] = object->objectId;
        ++changes;
    }
    for (const auto& [objectId, serverObjectId] : kept)
    {
        pairs.push_back({serverObjectId, objectId});
    }
    builtGadgets = std::move(kept);
    return changes;
}

// client: the host's inventory for its truck (a join back into its saved truck, a workshop
// trade) replaces the trunk's (once the truck has a trunk, or TrunkWaitSeconds passed; after the
// town deals waiting are done or undone here: an undone truck trade makes the truck again); then
// the host hears the trunk.
void ClientInventoryManager::UpdateOwnInventory(double now)
{
    // after the inventory window's changes on their way are answered: the host refuses those while this trunk is
    // not in the truck, so it is the host's trunk after them too
    const std::optional<std::vector<NetworkProtocol::InventoryItem>>& given = clientSession.GetOwnInventory();
    // nor during a drag: the dragged cell and the windows' cells name the trunk's items, which this removes
    if (!given || clientSession.HasPendingTownDeals() || clientSession.HasPendingInventoryChanges() ||
        EngineGame::IsDraggingItem())
    {
        ownInventorySince = -1.0;
        return;
    }
    if (ownInventorySince < 0.0)
    {
        ownInventorySince = now;
    }
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    EngineVehicle* const vehicle = truck.IsValid() ? truck.GetEngineVehicle() : nullptr;
    if (vehicle == nullptr || (vehicle->GetCargoRepository() == nullptr && now - ownInventorySince < TrunkWaitSeconds))
    {
        return;
    }
    std::map<std::string, std::int32_t> wanted;
    for (const NetworkProtocol::InventoryItem& item : *given)
    {
        if (const std::string_view name = EnginePrototype::GetName(item.prototypeId); !name.empty())
        {
            wanted[std::string(name)] += item.amount;
        }
    }
    unsigned changes = 0;
    const std::map<std::string, std::int32_t> notDone = SetTrunk(truck, wanted, changes);
    std::vector<NetworkProtocol::ObjectPair> pairs;
    // the gadgets first: a trunk item the window put into a gadget slot is known by its host id until the trunk's
    // objects are applied
    changes += ApplyGadgets(truck, clientSession.GetOwnInventoryObjects(), pairs);
    changes += ApplyTrunkObjects(truck, clientSession.GetOwnInventoryObjects(), pairs);
    changes += ArrangeAsServer(truck, clientSession.GetOwnInventoryObjects(), pairs);
    RebaseOpenWindow(truck);
    truckWindowsStale = truckWindowsStale || changes != 0;
    std::string list;
    for (const auto& [name, difference] : notDone)
    {
        list += std::format("{}'{}' {:+}", list.empty() ? "" : ", ", name, difference);
    }
    Log::Write("inventory: the trunk is the host's ({} kind(s), {} change(s)){}{}", given->size(), changes,
               list.empty() ? "" : "; not done: ", list);
    if (syncInspector && !list.empty())
    {
        syncInspector->ReportDesync(DesyncReport::TrunkNotAsServer(list));
    }
    clientSession.AcknowledgeOwnInventory(std::move(pairs));
    takeTrunkComing = false;
    ownInventorySince = -1.0;
    ++givenCount;
}

// client: its presses go to the host; the host's answer is given to its truck.
// client: the take key's press goes to the host after the work of the inventory windows closed before it, as the
// host does them in the order they come: the host's take fills its puppet's ground anew, which drops what a window
// with no chest still holds on it until its closing change puts it into a box.
void ClientInventoryManager::SendTakePress()
{
    takePressed = listener.TakePressCount() != 0 || takePressed;
    if (takePressed && closedWindows.empty())
    {
        takePressed = false;
        clientSession.RequestTakeChests();
        ++takeCount;
    }
}

void ClientInventoryManager::UpdateTakingClient()
{
    // its guns change the slots a dragged cell may name: after the drag
    if (EngineGame::IsDraggingItem())
    {
        return;
    }
    if (const std::optional<NetworkProtocol::TakeChestsResult> result = clientSession.TakeTakeChestsResult())
    {
        ApplyTakeResult(*result);
    }
}

void ClientInventoryManager::ApplyTakeResult(const NetworkProtocol::TakeChestsResult& result)
{
    if (result.openInventory)
    {
        if (!EngineGame::OpenInventoryWindow())
        {
            Log::Write("inventory: the host took nothing; the inventory window could not be opened");
        }
        return;
    }
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    if (!truck.IsValid())
    {
        Log::Write("inventory: what the host took for this truck is lost (no truck)");
        return;
    }
    if (VehicleAppearance appearance; !result.parts.empty() && truck.ReadAppearance(appearance))
    {
        for (const VehicleAppearance::Part& part : result.parts)
        {
            const auto slot = std::ranges::find(appearance.parts, part.slotName, &VehicleAppearance::Part::slotName);
            if (slot != appearance.parts.end())
            {
                slot->prototypeName = part.prototypeName;
            }
            else
            {
                appearance.parts.push_back(part);
            }
        }
        truck.ApplyAppearance(appearance, "own truck (taken guns)");
        truckWindowsStale = true;
    }
    // what went into the trunk comes with the host's trunk right after this answer (OwnInventory): its very
    // objects, each paired with this game's, none made here meanwhile; the window's moves wait for it
    takeTrunkComing = takeTrunkComing || !result.items.empty();
    Log::Write("inventory: took {} kind(s) into the trunk and {} gun(s) onto slots (the host's chests)",
               result.items.size(), result.parts.size());
    // the game's own take shows a line per item it took, plays its sound, then the full trunk's line; this
    // game's take was the host's
    for (const std::int32_t prototypeId : result.pickedUpPrototypeIds)
    {
        EngineGame::ShowItemPickupMessage(prototypeId);
    }
    // what it took: into the trunk, onto a gun slot or into a gadget slot (that one comes with the host's trunk)
    if ((!result.items.empty() || !result.parts.empty() || !result.pickedUpPrototypeIds.empty()) &&
        !EngineUserInterface::PlaySound(EngineSounds::PickupItemsFromGround))
    {
        Log::Write("inventory: the take's sound could not be played");
    }
    if (result.itemsLeft && !EngineGame::ShowItemsLeftMessage())
    {
        Log::Write("inventory: the full trunk's line could not be shown");
    }
}

std::optional<ClientInventoryManager::WindowState> ClientInventoryManager::ReadWindowState(const WrappedVehicle& truck, bool withGround)
{
    EngineVehicle* const vehicle = truck.GetEngineVehicle();
    std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk = Read(vehicle);
    VehicleAppearance appearance;
    if (!trunk || !truck.ReadAppearance(appearance))
    {
        return std::nullopt;
    }
    WindowState state;
    state.trunk = std::move(*trunk);
    state.trunkObjects = ReadTrunkObjects(vehicle);
    state.trunkCells = ReadTrunkCells(vehicle);
    for (const VehicleAppearance::Part& part : appearance.parts)
    {
        state.slots[part.slotName] = part.prototypeName;
        if (const EngineObject* const object = vehicle->GetPart(part.slotName))
        {
            state.slotObjects[part.slotName] = object->GetId();
        }
    }
    for (const auto& [slot, objectId] : vehicle->GetGadgets())
    {
        if (const EngineObject* const gadget = EngineObject::Find(objectId))
        {
            state.slots[GadgetSlotName(slot)] = std::string(EnginePrototype::GetName(gadget->GetPrototypeId()));
            state.slotObjects[GadgetSlotName(slot)] = objectId;
        }
    }
    if (const EngineRepository* const ground = withGround ? vehicle->GetGroundRepository() : nullptr; ground != nullptr)
    {
        for (const std::int32_t chestId : ground->GetChestIds())
        {
            state.groundChestIds.push_back(chestId);
        }
    }
    return state;
}

// client (game thread, the world may stand still): the own truck's window as it opens and as the
// player leaves it.
void ClientInventoryManager::OnInventoryWindow(const InventoryWindowEvent& event)
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    int truckId = -1;
    if (event.state == EngineProtocolInventoryWindowState_Opened)
    {
        // diagnosis: the truck the window shows and the parts on its slots
        int ownId = -1;
        truck.GetId(ownId);
        VehicleAppearance appearance;
        std::string parts;
        if (truck.ReadAppearance(appearance))
        {
            for (const VehicleAppearance::Part& part : appearance.parts)
            {
                parts += std::format(" {}:{}", part.slotName, part.prototypeName);
            }
        }
        Log::Write("inventory: the window opens on vehicle {} (own truck {}; its parts:{})", event.vehicleId, ownId, parts);
    }
    if (inTown)
    {
        openedWindow.reset();
        closingWindow.reset();
        return;  // the town's trade: each deal goes to the host (TownDealsManager)
    }
    if (!truck.IsValid() || !truck.GetId(truckId) || event.vehicleId != truckId)
    {
        return;  // another vehicle's (a puppet's), or no truck
    }
    switch (event.state)
    {
    case EngineProtocolInventoryWindowState_Opened:
        openedWindow = ReadWindowState(truck, false);
        openWindowMoved = false;
        openWindowDragged = false;
        break;
    case EngineProtocolInventoryWindowState_Closing:
        closingWindow = openedWindow ? ReadWindowState(truck, true) : std::nullopt;
        break;
    case EngineProtocolInventoryWindowState_Closed:
        if (openedWindow && closingWindow)
        {
            closedWindows.push_back({std::move(*openedWindow), std::move(*closingWindow), openWindowMoved});
        }
        openedWindow.reset();
        closingWindow.reset();
        openWindowMoved = false;
        openWindowDragged = false;
        break;
    default:
        break;
    }
}

NetworkProtocol::InventoryChange ClientInventoryManager::DiffWindow(const WindowState& from, const WindowState& to) const
{
    NetworkProtocol::InventoryChange change;
    std::map<std::int32_t, std::int32_t> trunk;  // by prototype id: to - from
    for (const NetworkProtocol::InventoryItem& item : to.trunk)
    {
        trunk[item.prototypeId] += item.amount;
    }
    for (const NetworkProtocol::InventoryItem& item : from.trunk)
    {
        trunk[item.prototypeId] -= item.amount;
    }
    for (const auto& [prototypeId, amount] : trunk)
    {
        if (amount != 0 && change.trunk.size() < NetworkProtocol::MaximumChangedKinds)
        {
            change.trunk.push_back({prototypeId, amount});
        }
    }
    // the very objects: the host moves the ones that are these (an item of a chest by the host's id)
    const auto windowObject = [this](std::int32_t objectId)
    { return NetworkProtocol::WindowObject{objectId, chests.FindServerItemId(objectId).value_or(-1)}; };
    std::set<std::int32_t> trunkBefore;
    std::set<std::int32_t> trunkAfter;
    for (const auto& [objectId, prototypeId] : from.trunkObjects)
    {
        trunkBefore.insert(objectId);
    }
    for (const auto& [objectId, prototypeId] : to.trunkObjects)
    {
        trunkAfter.insert(objectId);
        if (!trunkBefore.contains(objectId))
        {
            change.trunkIn.push_back(windowObject(objectId));
        }
    }
    for (const auto& [objectId, prototypeId] : from.trunkObjects)
    {
        if (!trunkAfter.contains(objectId))
        {
            change.trunkOut.push_back({objectId, -1});
        }
    }
    // a slot changed: another object on it (another part, or another of the same kind)
    std::set<std::string> slotNames;
    for (const WindowState* state : {&from, &to})
    {
        for (const auto& [slotName, part] : state->slots)
        {
            slotNames.insert(slotName);
        }
    }
    const auto objectOn = [](const WindowState& state, const std::string& slotName)
    {
        const auto object = state.slotObjects.find(slotName);
        return object != state.slotObjects.end() ? object->second : -1;
    };
    for (const std::string& slotName : slotNames)
    {
        const std::int32_t was = objectOn(from, slotName);
        const std::int32_t now = objectOn(to, slotName);
        if (was == now || change.slots.size() >= NetworkProtocol::MaximumChangedSlots)
        {
            continue;
        }
        const auto after = to.slots.find(slotName);
        change.slots.push_back({slotName, after != to.slots.end() ? after->second : std::string()});
        change.slotsTakenOff.push_back({was, -1});
        change.slotsPutOn.push_back(now >= 0 ? windowObject(now) : NetworkProtocol::WindowObject{});
    }
    // the trunk's layout, when the window changed it: a drag from one cell to another moves nothing else
    if (to.trunkCells != from.trunkCells)
    {
        change.trunkCells = to.trunkCells;
    }
    return change;
}

bool ClientInventoryManager::SendChange(const NetworkProtocol::InventoryChange& change,
                                  std::string_view what)
{
    if (!clientSession.RequestInventoryChange(change))
    {
        Log::Write("inventory: too many inventory windows wait for the host; one is lost");
        return false;
    }
    ++windowChangeCount;
    Log::Write("inventory: {} goes to the host: {} kind(s) in or out of the trunk, {} slot(s), {} of its chests", what,
               change.trunk.size(), change.slots.size(), change.chestIds.size());
    return true;
}

// client: an item dragged in the own truck's open inventory window (ItemDragged), or a slot of the
// truck changed (its appearance): a move between the slots, the trunk and the window's ground (its
// chests) goes to the host now, with the host's chests the ground shows, and the window's work
// counts from here, so the other players see a client's move at once, as they see the host's. The
// host does it with the puppet and gives the chests back at once (what was put down goes into
// them, or into the game's own box by the puppet), so every player sees the chests as they are.
void ClientInventoryManager::SendOpenWindowChange(const std::set<int>& changedAppearances)
{
    if (!openedWindow || closingWindow || inTown || takeTrunkComing)
    {
        return;
    }
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    int truckId = -1;
    if (!truck.IsValid() || !truck.GetId(truckId) ||
        (!std::exchange(openWindowDragged, false) && !changedAppearances.contains(truckId)))
    {
        return;
    }
    const std::optional<WindowState> now = ReadWindowState(truck, true);
    if (!now)
    {
        return;
    }
    NetworkProtocol::InventoryChange change = DiffWindow(*openedWindow, *now);
    if (change.trunk.empty() && change.slots.empty() && change.trunkIn.empty() && change.trunkOut.empty() &&
        change.trunkCells.empty())
    {
        return;  // moved about on the ground, or nothing
    }
    for (const int chestId : now->groundChestIds)
    {
        if (const std::optional<std::int32_t> hostId = chests.FindServerChestId(chestId);
            hostId && change.chestIds.size() < NetworkProtocol::MaximumReplacedChests)
        {
            change.chestIds.push_back(*hostId);
        }
    }
    change.windowOpen = true;
    if (SendChange(change, "a move in the open inventory window"))
    {
        openedWindow = *now;
        openWindowMoved = true;
    }
}

std::optional<NetworkProtocol::InventoryChange> ClientInventoryManager::FindSlotTrunkMove(const WindowState& from,
                                                                                   const WindowState& to) const
{
    NetworkProtocol::InventoryChange change = DiffWindow(from, to);
    if (change.trunk.empty() && change.slots.empty() && change.trunkIn.empty() && change.trunkOut.empty() &&
        change.trunkCells.empty())
    {
        return std::nullopt;
    }
    // nothing made up and nothing left over: the ground had no part in it
    std::map<std::string, std::int32_t> trunk;
    for (const NetworkProtocol::InventoryItem& item : from.trunk)
    {
        trunk[std::string(EnginePrototype::GetName(item.prototypeId))] += item.amount;
    }
    std::map<std::string, std::int32_t> trunkChange;
    for (const NetworkProtocol::InventoryItem& item : change.trunk)
    {
        trunkChange[std::string(EnginePrototype::GetName(item.prototypeId))] += item.amount;
    }
    const InventoryCheck check = CheckInventoryChange({}, trunk, from.slots, trunkChange, change.slots);
    if (!check.valid || !check.ground.empty())
    {
        return std::nullopt;
    }
    return change;
}

// client (game thread): out of a town, an item dragged in the own truck's open inventory window
// is read at the next tick (SendOpenWindowChange). In a town: an item dragged between the own
// truck's slots and its trunk (no trade: the shop's and the exchange window's deals go to the
// host as deals) is a move the host does on the puppet, as the inventory window's are. No drag in the exchange
// window is one, not even between the own truck's slots and trunk: the window's step tells the host each of them,
// and the host does it in its own exchange window; a second report of it would be checked against the moved
// truck, refused, and its undo would take the gun from under the window.
void ClientInventoryManager::OnItemDragged(const ItemDraggedEvent& event)
{
    if (!listener.IsBlocking())
    {
        return;  // the host has no player; a client that is not connected: its own game
    }
    if (!inTown && openedWindow && event.stage == EngineProtocolWorkshopServiceStage_After)
    {
        openWindowDragged = true;
        return;
    }
    if (!inTown || tradeWindowOpen || event.trade != EngineProtocolItemTrade_None)
    {
        beforeDrag.reset();
        return;
    }
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    if (event.stage == EngineProtocolWorkshopServiceStage_Before)
    {
        beforeDrag = truck.IsValid() ? ReadWindowState(truck, false) : std::nullopt;
        return;
    }
    const std::optional<WindowState> before = std::exchange(beforeDrag, std::nullopt);
    const std::optional<WindowState> after = before && truck.IsValid() ? ReadWindowState(truck, false) : std::nullopt;
    if (!after)
    {
        return;
    }
    if (std::optional<NetworkProtocol::InventoryChange> change = FindSlotTrunkMove(*before, *after))
    {
        townMoves.push_back(std::move(*change));
    }
}

void ClientInventoryManager::SendTownMoves()
{
    if (takeTrunkComing)
    {
        return;
    }
    for (const NetworkProtocol::InventoryChange& change : std::exchange(townMoves, {}))
    {
        SendChange(change, "a move in a town's window");
    }
}

// client: each closed window's work to the host (what changed, and the host's chests it had).
void ClientInventoryManager::SendWindowChanges()
{
    if (takeTrunkComing)
    {
        return;
    }
    for (const ClosedWindow& window : std::exchange(closedWindows, {}))
    {
        NetworkProtocol::InventoryChange change = DiffWindow(window.opened, window.closing);
        for (const int chestId : window.closing.groundChestIds)
        {
            if (const std::optional<std::int32_t> hostId = chests.FindServerChestId(chestId);
                hostId && change.chestIds.size() < NetworkProtocol::MaximumReplacedChests)
            {
                change.chestIds.push_back(*hostId);
            }
        }
        if (change.chestIds.empty() && change.trunk.empty() && change.slots.empty() && change.trunkIn.empty() &&
            change.trunkOut.empty() && change.trunkCells.empty() && !window.movedWhileOpen)
        {
            continue;  // looked, did nothing
        }
        SendChange(change, "the inventory window's work");
    }
}

void ClientInventoryManager::CompareTrunkCount(std::int32_t serverCount, std::string_view after)
{
    if (!syncInspector || serverCount < 0 || clientSession.HasPendingTownDeals() || clientSession.HasPendingInventoryChanges() ||
        clientSession.GetOwnInventory() || clientSession.IsTakeUnderway() || openWindowDragged || !townMoves.empty() ||
        !closedWindows.empty())
    {
        return;
    }
    const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk =
        Read(WrappedPlayerVehicle::Find().GetEngineVehicle());
    if (trunk && CountItems(*trunk) != serverCount)
    {
        syncInspector->ReportDesync(DesyncReport::TrunkCountDiffers(after, serverCount, CountItems(*trunk), ListItems(*trunk)));
    }
}

// client: refused by the host: the slots go back (the trunk comes as the host's, OwnInventory).
void ClientInventoryManager::ApplyWindowResults()
{
    if (EngineGame::IsDraggingItem())
    {
        return;  // a refusal puts the slots back, which a dragged cell may name: after the drag
    }
    const std::vector<NetworkProtocol::InventoryChangeResult> results = clientSession.TakeInventoryChangeResults();
    for (const NetworkProtocol::InventoryChangeResult& result : results)
    {
        if (result.accepted)
        {
            Log::Write("inventory: the host did the inventory window's work");
            if (&result == &results.back())  // this game's trunk has all of them done
            {
                CompareTrunkCount(result.trunkCount, "the inventory window's work");
            }
            continue;
        }
        Log::Write("inventory: the host refused the inventory window's work; the trunk, {} slot(s) and the chests "
                   "go back to the host's",
                   result.slots.size());
        if (syncInspector)
        {
            syncInspector->ReportDesync(DesyncReport::ServerRefused("the inventory window's work, which this game did"));
        }
        const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
        VehicleAppearance appearance;
        if (result.slots.empty() || !truck.IsValid() || !truck.ReadAppearance(appearance))
        {
            continue;
        }
        SetSlots(appearance, result.slots);
        truck.ApplyAppearance(appearance, "own truck (slots back to the host's)");
        RebaseOpenWindow(truck);
        truckWindowsStale = true;
    }
}

// client (game thread): the own truck's trunk is the host's: a script of this game (a talk's result, a quest's
// script, a level's trigger) changes it in the host's game, which gives this one its trunk; here it does not change
// it. The blocked call answers "done", so the script goes on as in the host's game.
EventResult ClientInventoryManager::OnItemsChange(const RepositoryItemsChangeEvent& event)
{
    if (event.stage != EngineProtocolWorkshopServiceStage_Before || !listener.IsBlocking())
    {
        return EventResult::Continue;
    }
    // the own truck without Lua: this runs inside the script's own Lua call
    const EngineVehicle* const vehicle = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId());
    const void* const cargo = vehicle != nullptr ? static_cast<const void*>(vehicle->GetCargoRepository()) : nullptr;
    if (vehicle == nullptr ||
        (event.vehicle != static_cast<const void*>(vehicle) && (cargo == nullptr || event.repository != cargo)))
    {
        return EventResult::Continue;
    }
    static constexpr const char* kinds[] = {"adding", "removing", "adding"};
    Log::Write("inventory: a script's {} of {} '{}' (object {}) in this truck's trunk is not done here: the host's "
               "trunk comes", kinds[std::clamp(event.kind, 0, 2)], event.amount, event.prototypeName, event.objectId);
    if (event.kind == EngineProtocolRepositoryItemsChangeKind_AddObject && event.objectId >= 0)
    {
        scriptObjects.push_back(event.objectId);
    }
    return EventResult::Block;
}

void ClientInventoryManager::RemoveScriptObjects()
{
    for (const std::int32_t objectId : std::exchange(scriptObjects, {}))
    {
        const EngineObject* const object = EngineObject::Find(objectId);
        if (object != nullptr && object->GetParentRepository() == nullptr)
        {
            LuaGame::GetObjectById(objectId).Remove();
        }
    }
}

// client: what the host put back is no move of this player's: an open window counts on from it.
void ClientInventoryManager::RebaseOpenWindow(const WrappedPlayerVehicle& truck)
{
    if (!openedWindow || closingWindow)
    {
        return;
    }
    if (std::optional<WindowState> now = ReadWindowState(truck, false))
    {
        openedWindow = std::move(*now);
    }
}

// client: before the frame draws them; a drag going on keeps them as they are until it ends
void ClientInventoryManager::RefreshTruckWindows()
{
    if (!truckWindowsStale)
    {
        return;
    }
    EngineVehicle* const vehicle = WrappedPlayerVehicle::Find().GetEngineVehicle();
    truckWindowsStale = vehicle != nullptr && !vehicle->RefreshInventoryWindows();
}

void ClientInventoryManager::SetSlots(VehicleAppearance& appearance, const std::vector<VehicleAppearance::Part>& slots)
{
    for (const VehicleAppearance::Part& slot : slots)
    {
        if (GadgetSlotIndex(slot.slotName))
        {
            continue;  // the cabin's gadgets come with the host's trunk (OwnInventory)
        }
        std::erase_if(appearance.parts,
                      [&slot](const VehicleAppearance::Part& part) { return part.slotName == slot.slotName; });
        if (!slot.prototypeName.empty())
        {
            appearance.parts.push_back(slot);
        }
    }
}

void ClientInventoryManager::ForgetAll()
{
    inTown = false;
    tradeWindowOpen = false;
    ownInventorySince = -1.0;
    openedWindow.reset();
    closingWindow.reset();
    closedWindows.clear();
    beforeDrag.reset();
    townMoves.clear();
    scriptObjects.clear();
    builtGadgets.clear();
    takeTrunkComing = false;
    takePressed = false;
    openWindowMoved = false;
    openWindowDragged = false;
    truckWindowsStale = false;
}

void ClientInventoryManager::UpdateRole([[maybe_unused]] const VehiclesManager& vehiclesManager,
                                        const std::set<int>& changedAppearances, double now)
{
    listener.SetBlocking(started && session.IsConnected());
    RemoveScriptObjects();
    UpdateTakingClient();
    UpdateOwnInventory(now);
    SendOpenWindowChange(changedAppearances);
    SendTownMoves();
    SendWindowChanges();
    SendTakePress();
    ApplyWindowResults();
    RefreshTruckWindows();
}
