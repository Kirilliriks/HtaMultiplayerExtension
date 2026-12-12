// ServerInventoryManager.cpp

#include "server/ServerInventoryManager.h"

#include "server/ServerVehiclesManager.h"
#include "data/VehiclePrototypes.h"
#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "multiplayer/InventoryCheck.h"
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

std::vector<NetworkProtocol::SerializedItem> ServerInventoryManager::SerializeTrunkObjects(const EngineVehicle* vehicle)
{
    std::vector<NetworkProtocol::SerializedItem> objects;
    const auto serialize = [&objects](std::int32_t objectId, std::int32_t gadgetSlot, std::int32_t column = -1,
                                      std::int32_t row = -1)
    {
        const EngineObject* const object = EngineObject::Find(objectId);
        if (object == nullptr)
        {
            return;
        }
        const std::optional<std::string> text = object->SaveXml();
        std::vector<std::uint8_t> serialized = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
        if (serialized.empty() || serialized.size() > NetworkProtocol::MaximumSerializedPartBytes)
        {
            // still named: the client makes a trunk item of its prototype and pairs it
            Log::Write("inventory: item {} of prototype {} is sent without its state ({})", objectId,
                       object->GetPrototypeId(), serialized.empty() ? "not serialized" : "too large");
            serialized.clear();
        }
        objects.push_back({object->GetPrototypeId(), std::move(serialized), objectId, gadgetSlot, column, row});
    };
    const EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
    if (cargo != nullptr)
    {
        for (const EngineRepositoryItem& item : cargo->GetItems())
        {
            if (item.kind == EngineRepositoryItem::Kind::Object)
            {
                serialize(item.objectId, -1, item.column, item.row);
            }
        }
    }
    if (vehicle != nullptr)
    {
        for (const auto& [slot, objectId] : vehicle->GetGadgets())
        {
            serialize(objectId, slot);
        }
    }
    return objects;
}

std::optional<std::vector<SavedItem>> ServerInventoryManager::GetKnownInventory(PlayerId playerId) const
{
    const auto trunk = known.find(playerId);
    if (trunk == known.end())
    {
        return std::nullopt;
    }
    std::vector<SavedItem> inventory;
    for (const NetworkProtocol::InventoryItem& item : trunk->second)
    {
        if (const std::string_view name = EnginePrototype::GetName(item.prototypeId); !name.empty())
        {
            inventory.push_back({std::string(name), item.amount});
        }
    }
    return inventory;
}

void ServerInventoryManager::Forget(PlayerId playerId)
{
    pendingGives.erase(playerId);
    pendingRewards.erase(playerId);
    known.erase(playerId);
    puppetIds.erase(playerId);
    destroyedPuppets.erase(playerId);
    clientObjects.erase(playerId);
}

std::optional<std::int32_t> ServerInventoryManager::FindServerObject(PlayerId playerId, std::int32_t objectId) const
{
    const auto client = clientObjects.find(playerId);
    if (client == clientObjects.end())
    {
        return std::nullopt;
    }
    const auto found = client->second.find(objectId);
    return found != client->second.end() ? std::optional<std::int32_t>(found->second) : std::nullopt;
}

// A pair stays while the server's object is there: a request the client made before a newer trunk was in its truck
// still names its objects of then.
void ServerInventoryManager::PairObjects(PlayerId playerId, const std::vector<NetworkProtocol::ObjectPair>& objects)
{
    std::map<std::int32_t, std::int32_t>& pairs = clientObjects[playerId];
    std::erase_if(pairs, [](const auto& pair) { return EngineObject::Find(pair.second) == nullptr; });
    for (const NetworkProtocol::ObjectPair& pair : objects)
    {
        pairs[pair.objectId] = pair.serverObjectId;
    }
}

// a destroyed truck's trunk is gone; a puppet made of its spawn's serialized truck carries
// that truck's own trunk; any other new puppet (a new truck bought, a puppet made again) carries
// what the player had.
void ServerInventoryManager::GiveNewPuppets(const VehiclesManager& vehiclesManager, double now)
{
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        int puppetId = -1;
        if (puppet == nullptr || !puppet->IsValid() || !puppet->GetId(puppetId))
        {
            continue;
        }
        float health = 1.0f;
        if (session.IsPlayerDestroyed(playerId) && puppet->GetHealth(health) && health <= 0.0f)
        {
            destroyedPuppets[playerId] = puppetId;  // its wreck
        }
        const auto given = puppetIds.find(playerId);
        if (given != puppetIds.end() && given->second == puppetId)
        {
            continue;
        }
        const auto destroyed = destroyedPuppets.find(playerId);
        const bool lost = given != puppetIds.end() && destroyed != destroyedPuppets.end() &&
                          destroyed->second == given->second;
        destroyedPuppets.erase(playerId);
        puppetIds[playerId] = puppetId;
        if (puppet->IsSerialized())
        {
            // its trunk is the serialized truck's in both games, but the client's objects are its own: the host's
            // trunk makes their pairs (the client's window names its objects by them)
            pendingGives.erase(playerId);
            GiveServerTrunk(playerId, *puppet);
            Log::Write("inventory: player {}'s new puppet {} keeps the trunk of its serialized truck; given to it for its "
                       "objects' pairs", playerId, puppetId);
            continue;
        }
        std::vector<SavedItem> inventory;
        if (const auto trunk = known.find(playerId); trunk != known.end() && !lost)
        {
            for (const NetworkProtocol::InventoryItem& item : trunk->second)
            {
                if (const std::string_view name = EnginePrototype::GetName(item.prototypeId); !name.empty())
                {
                    inventory.push_back({std::string(name), item.amount});
                }
            }
        }
        Log::Write("inventory: player {}'s new puppet {} gets {}", playerId, puppetId,
                   lost ? "no trunk (its truck was destroyed)"
                        : std::format("the trunk it had ({} kind(s))", inventory.size()));
        pendingGives[playerId] = {std::move(inventory), now};
    }
}

// a new puppet gets the trunk its player had (once the puppet has a trunk, or
// TrunkWaitSeconds passed), then the client's truck what the puppet then has.
void ServerInventoryManager::GivePendingTrunks(const VehiclesManager& vehiclesManager,
                                         double now)
{
    const std::vector<PlayerId> playing = session.GetPlayerIds();
    for (auto pending = pendingGives.begin(); pending != pendingGives.end();)
    {
        const PlayerId playerId = pending->first;
        if (std::ranges::find(playing, playerId) == playing.end())
        {
            pending = pendingGives.erase(pending);  // it left before
            continue;
        }
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
        if (vehicle == nullptr || (vehicle->GetCargoRepository() == nullptr && now - pending->second.since < TrunkWaitSeconds))
        {
            ++pending;
            continue;
        }
        std::map<std::string, std::int32_t> wanted;
        for (const SavedItem& item : pending->second.inventory)
        {
            wanted[item.prototypeName] += item.amount;
        }
        unsigned changes = 0;
        const std::map<std::string, std::int32_t> notGiven = SetTrunk(*puppet, wanted, changes);
        appliedCount += changes;
        std::string list;
        for (const auto& [name, difference] : notGiven)
        {
            list += std::format("{}'{}' {:+}", list.empty() ? "" : ", ", name, difference);
        }
        GiveServerTrunk(playerId, *puppet);
        ++givenCount;
        Log::Write("inventory: player {} gets its saved trunk back: {} kind(s){}{}", playerId, known[playerId].size(),
                   list.empty() ? "" : "; not given: ", list);
        pending = pendingGives.erase(pending);
    }
}

// each client's press is taken with its puppet, in the order they came.
void ServerInventoryManager::TakeForClients(const VehiclesManager& vehiclesManager)
{
    std::vector<TakeChestsRequest> later;
    for (const TakeChestsRequest& request : std::exchange(waitingTakes, {}))
    {
        // The player's inventory window work that waits came before the press: it goes first (ChangeForClients, this
        // update or a later one). The game's take fills the puppet's ground anew, which drops what a window with no
        // chest still holds on it until its closing change puts it into a box.
        if (std::ranges::any_of(waitingChanges, [&request](const InventoryChangeRequest& change)
                                { return change.playerId == request.playerId; }))
        {
            later.push_back(request);
            continue;
        }
        NetworkProtocol::TakeChestsResult result;
        bool gadgetsTaken = false;  // the game's take puts a gadget into a free gadget slot of the cabin
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(request.playerId);
        if (playersWithoutInventory.contains(request.playerId))
        {
            Log::Write("inventory: player {}'s take refused: its truck is a ghost", request.playerId);
        }
        else if (puppet != nullptr && puppet->IsValid())
        {
            const EngineVehicle* const vehicle = puppet->GetEngineVehicle();
            const std::map<std::int32_t, std::int32_t> gadgets = vehicle != nullptr ? vehicle->GetGadgets()
                                                                                     : std::map<std::int32_t, std::int32_t>();
            result = TakeWithPuppet(*puppet);
            gadgetsTaken = vehicle != nullptr && vehicle->GetGadgets() != gadgets;
            ++takeCount;
            if (!result.parts.empty())
            {
                ServerVehiclesManager::SharePuppetAppearance(serverSession, request.playerId, *puppet);
            }
            Log::Write("inventory: player {} took {} kind(s) and {} gun(s){}", request.playerId, result.items.size(),
                       result.parts.size(), result.openInventory ? " (nothing: its inventory window opens)" : "");
        }
        serverSession.AnswerTakeChests(request, result);
        if ((!result.items.empty() || gadgetsTaken) && puppet != nullptr && puppet->IsValid())
        {
            // after the answer (it comes first): the taken item objects as they are, their affixes, and the gadgets
            GiveServerTrunk(request.playerId, *puppet);
        }
    }
    waitingTakes = std::move(later);
}

// What the puppet's "take" changed: its trunk (more of a kind) and its slots (a gun put on).
NetworkProtocol::TakeChestsResult ServerInventoryManager::TakeWithPuppet(const WrappedPlayerVehicle& puppet)
{
    NetworkProtocol::TakeChestsResult result;
    EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    const std::optional<std::vector<NetworkProtocol::InventoryItem>> before = Read(vehicle);
    VehicleAppearance appearanceBefore;
    const bool readBefore = puppet.ReadAppearance(appearanceBefore);
    int groundCount = 0;
    std::vector<int> takenIds;
    const int taken = vehicle != nullptr ? vehicle->TakeFromChests(&groundCount, &takenIds) : -1;
    if (taken <= 0 || !before)
    {
        result.openInventory = taken == 0;
        return result;
    }
    if (const std::optional<std::vector<NetworkProtocol::InventoryItem>> after = Read(vehicle))
    {
        std::map<std::int32_t, std::int32_t> added;
        for (const NetworkProtocol::InventoryItem& item : *after)
        {
            added[item.prototypeId] += item.amount;
        }
        for (const NetworkProtocol::InventoryItem& item : *before)
        {
            added[item.prototypeId] -= item.amount;
        }
        for (const auto& [prototypeId, amount] : added)
        {
            if (amount > 0 && result.items.size() < NetworkProtocol::MaximumTakenItems)
            {
                result.items.push_back({prototypeId, amount});
            }
        }
    }
    if (VehicleAppearance appearanceAfter; readBefore && puppet.ReadAppearance(appearanceAfter))
    {
        for (const VehicleAppearance::Part& part : appearanceAfter.parts)
        {
            if (std::ranges::find(appearanceBefore.parts, part) == appearanceBefore.parts.end() &&
                result.parts.size() < NetworkProtocol::MaximumTakenParts)
            {
                result.parts.push_back(part);
            }
        }
    }
    // what the game's own take shows of it, shown in the client's game (ApplyTakeResult)
    for (const int objectId : takenIds)
    {
        const EngineObject* const item = EngineObject::Find(objectId);
        if (item != nullptr && result.pickedUpPrototypeIds.size() < NetworkProtocol::MaximumPickedUpItems)
        {
            result.pickedUpPrototypeIds.push_back(item->GetPrototypeId());
        }
    }
    result.itemsLeft = groundCount != taken;
    return result;
}

std::int32_t ServerInventoryManager::ReadTrunkCount(PlayerId playerId, const EngineVehicle* puppet) const
{
    const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk = syncInspector ? Read(puppet) : std::nullopt;
    if (!trunk)
    {
        return -1;
    }
    Log::Write("inventory: player {}'s trunk on the host: {}", playerId, ListItems(*trunk));
    return CountItems(*trunk);
}

// each client's inventory window work, done with its puppet in the order it came: a move
// in its open window as it is made, the rest when it closes.
void ServerInventoryManager::ChangeForClients(const VehiclesManager& vehiclesManager)
{
    std::vector<InventoryChangeRequest> later;
    for (InventoryChangeRequest& request : std::exchange(waitingChanges, {}))
    {
        // the ground fills as the game's window does, which lists objects removed this frame: the change waits for the
        // frame's deletion pass (a player's later changes after it, in their order)
        if (!later.empty() || (!request.change.chestIds.empty() && EngineGame::IsRemovingObjects()))
        {
            later.push_back(std::move(request));
            continue;
        }
        NetworkProtocol::InventoryChangeResult result;
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(request.playerId);
        const bool hasPuppet = puppet != nullptr && puppet->IsValid();
        // the trunk this server gave it is not in its truck yet: the change was made on the trunk before it, and
        // that trunk, on its way, is this server's after the change too
        const bool trunkOnItsWay = serverSession.IsGivingInventory(request.playerId);
        if (playersWithoutInventory.contains(request.playerId))
        {
            Log::Write("inventory: player {}'s inventory window refused: its truck is a ghost", request.playerId);
        }
        else if (trunkOnItsWay && hasPuppet)
        {
            Log::Write("inventory: player {}'s inventory window refused: the trunk given to it is not in its truck yet",
                       request.playerId);
            VehicleAppearance appearance;
            puppet->ReadAppearance(appearance);
            for (const VehicleAppearance::Part& slot : request.change.slots)  // its slots go back to the puppet's
            {
                const auto part = std::ranges::find(appearance.parts, slot.slotName, &VehicleAppearance::Part::slotName);
                result.slots.push_back({slot.slotName, part != appearance.parts.end() ? part->prototypeName : std::string()});
            }
        }
        else if (hasPuppet)
        {
            result = ChangeWithPuppet(request.playerId, *puppet, request.change);
            if (result.accepted && !request.change.slots.empty())
            {
                ServerVehiclesManager::SharePuppetAppearance(serverSession, request.playerId, *puppet);
            }
        }
        else
        {
            Log::Write("inventory: player {}'s inventory window refused: no puppet", request.playerId);
        }
        // A window with no chest on its ground keeps what was put down on it until it closes, as
        // the game's window does: the box comes with the closing. With chests, what is left goes
        // back to them after each move, so every player sees them as they are.
        const bool holdGround = result.accepted && request.change.windowOpen && request.change.chestIds.empty();
        if (!holdGround && !CloseWindowGround(request.playerId, hasPuppet ? puppet : nullptr, result.accepted))
        {
            result.accepted = false;  // what it put down is back in its trunk: its game gets the trunk and the chests
        }
        if (!result.accepted || !request.change.windowOpen)
        {
            // refused: its copies changed in its own game; closed: its game gave its window's ground
            // back its own way (what it put down went into its first chest), the host's is the one
            chests.ResendChests(request.change.chestIds);
        }
        if (hasPuppet && result.accepted && !ArrangeTrunk(request.playerId, *puppet, request.change.trunkCells))
        {
            GiveServerTrunk(request.playerId, *puppet);  // its trunk's layout as the host could make it
        }
        else if (hasPuppet && !result.accepted && !trunkOnItsWay)
        {
            GiveServerTrunk(request.playerId, *puppet);  // its trunk as the host has it
        }
        else if (hasPuppet)
        {
            RecordTrunk(request.playerId, *puppet);  // the window's moves, made in both games
        }
        if (result.accepted && hasPuppet)
        {
            result.trunkCount = ReadTrunkCount(request.playerId, puppet->GetEngineVehicle());
        }
        ++windowChangeCount;
        serverSession.AnswerInventoryChange(request, result);
    }
    waitingChanges = std::move(later);
}

// after a move of a client's window with chests, a refused one and the closing, the puppet's
// ground goes back, as the game's window gives it back when it closes: the chests it opened get
// what is left of theirs, what was put down goes into them, or into a new chest by the puppet (the
// game's own box). Chests are never held between two moves: every player sees them as they are
// (the clients get their changes as any of the host's). A window with no chest holds what was put
// down until then (ChangeForClients).
bool ServerInventoryManager::CloseWindowGround(PlayerId playerId, const WrappedPlayerVehicle* puppet, bool accepted)
{
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    EngineRepository* const ground = vehicle != nullptr ? vehicle->GetGroundRepository() : nullptr;
    if (ground == nullptr)
    {
        return true;
    }
    const std::size_t kinds = ReadRepository(*ground).size();
    if (kinds == 0 && ground->GetChestIds().empty())
    {
        return true;  // nothing on it
    }
    const bool allBack = PutGroundBack(playerId, *vehicle, *ground);
    if (!accepted && kinds != 0)
    {
        Log::Write("inventory: player {}'s inventory window refused; its chests got their items back", playerId);
    }
    return allBack;
}

// The game's put-back (Repository::PutIntoChest, the window's closing): each chest takes back its own items, and
// what was put down goes into a new box at the free place nearest to the truck - only where the game finds one (none
// among other chests and trucks close around it). Without one those items stay on the ground, in no chest: the
// game's next fill clears the ground and they are lost, and a ground not empty is not filled again here (every
// later move of the window would be refused). They go back into the trunk they were put down from.
bool ServerInventoryManager::PutGroundBack(PlayerId playerId, EngineVehicle& vehicle, EngineRepository& ground)
{
    // An item the puppet's take moved from a chest keeps that chest as its parent, and the put-back boxes only items of
    // no chest or of a chest the ground lists: one put down away from its chest would stay on the ground. The
    // player's game holds its copy as one of no chest (made from the host's serialized item) and boxes it, so here it
    // is one of no chest too and goes where the player's game put it: into the ground's first chest, or a new box.
    ForgetUnlistedChests(ground);
    if (!vehicle.CloseGround())
    {
        Log::Write("inventory: player {}'s inventory window: its puppet's ground could not be put back", playerId);
        return false;
    }
    const std::vector<NetworkProtocol::InventoryItem> left = ReadRepository(ground);
    if (left.empty())
    {
        return true;
    }
    const bool allIn = MoveGroundIntoTrunk(vehicle, ground).empty();
    Log::Write("inventory: player {}'s inventory window: no free place for a box of what it put down: {} kind(s) back "
               "into its trunk{}", playerId, left.size(), allIn ? "" : ", some still on its ground (no room)");
    return false;
}

void ServerInventoryManager::ForgetUnlistedChests(EngineRepository& ground)
{
    const std::vector<std::int32_t> chestIds = ground.GetChestIds();
    for (const EngineRepositoryItem& item : ground.GetItems())
    {
        EngineObject* const object =
            item.kind == EngineRepositoryItem::Kind::Object ? EngineObject::Find(item.objectId) : nullptr;
        if (object != nullptr && std::ranges::find(chestIds, object->GetParentId()) == chestIds.end())
        {
            object->ForgetChest();  // (refused for an item of no chest)
        }
    }
}

std::vector<NetworkProtocol::InventoryItem> ServerInventoryManager::MoveGroundIntoTrunk(EngineVehicle& vehicle,
                                                                                    EngineRepository& ground)
{
    if (EngineRepository* const trunk = vehicle.GetCargoRepository())
    {
        for (const NetworkProtocol::InventoryItem& item : ReadRepository(ground))
        {
            ground.MoveItems(*trunk, item.prototypeId, item.amount);
        }
    }
    return ReadRepository(ground);
}

void ServerInventoryManager::TakeBackWindowGround(PlayerId playerId, const VehiclesManager& vehiclesManager,
                                                  bool giveTrunk)
{
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    EngineRepository* const ground = vehicle != nullptr ? vehicle->GetGroundRepository() : nullptr;
    // a ground with chests is given back after each move (ChangeForClients): only a window with none holds one
    if (ground == nullptr || !ground->GetChestIds().empty())
    {
        return;
    }
    const std::size_t kinds = ReadRepository(*ground).size();
    if (kinds == 0)
    {
        return;
    }
    bool boxed = false;
    if (!MoveGroundIntoTrunk(*vehicle, *ground).empty())
    {
        ForgetUnlistedChests(*ground);  // an item a take moved out of a chest goes into the box too (PutGroundBack)
        boxed = vehicle->CloseGround();
    }
    Log::Write("inventory: player {}'s open inventory window held {} kind(s) on its ground: back in its trunk{}", playerId,
               kinds, boxed ? ", what has no room there in a box by its puppet" : "");
    if (giveTrunk)
    {
        GiveServerTrunk(playerId, *puppet);
    }
    else
    {
        RecordTrunk(playerId, *puppet);
    }
}

std::optional<std::vector<NetworkProtocol::InventoryItem>> ServerInventoryManager::RecordTrunk(
    PlayerId playerId, const WrappedPlayerVehicle& puppet)
{
    std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk = Read(puppet.GetEngineVehicle());
    if (trunk)
    {
        known[playerId] = *trunk;
    }
    return trunk;
}

bool ServerInventoryManager::ArrangeTrunk(PlayerId playerId, const WrappedPlayerVehicle& puppet,
                                          const std::vector<NetworkProtocol::TrunkCell>& cells) const
{
    EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
    if (cargo == nullptr || cells.empty())
    {
        return true;  // nothing to arrange (a client that tells no cells keeps the host's first free places)
    }
    std::vector<EngineProtocolRepositoryCell> asked;
    for (const NetworkProtocol::TrunkCell& cell : cells)
    {
        if (const std::optional<std::int32_t> objectId = FindServerObject(playerId, cell.objectId))
        {
            asked.push_back({*objectId, cell.column, cell.row});
        }
    }
    const int placed = cargo->ArrangeObjects(asked);
    if (placed == static_cast<int>(asked.size()) && asked.size() == cells.size())
    {
        return true;
    }
    Log::Write("inventory: player {}'s trunk: {} of its {} item(s) at the cells of its window ({} known here); it gets "
               "the host's layout", playerId, placed, cells.size(), asked.size());
    return false;
}

void ServerInventoryManager::GiveServerTrunk(PlayerId playerId, const WrappedPlayerVehicle& puppet)
{
    if (const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk = RecordTrunk(playerId, puppet))
    {
        serverSession.GiveInventory(playerId, *trunk, SerializeTrunkObjects(puppet.GetEngineVehicle()));
    }
}

// a reward goes into the puppet's trunk as the game gives one to the player's truck
// (vehicle:AddItemsToRepository, what the scripts' AddPlayerItemsWithBox does): what does not fit
// goes into the game's own box by the truck (a chest of the host's, so the clients get it as any).
bool ServerInventoryManager::GiveRewardObject(const VehiclesManager& vehiclesManager, PlayerId playerId,
                                              std::int32_t objectId)
{
    const EngineObject* const source = EngineObject::Find(objectId);
    const std::optional<std::string> text = source != nullptr ? source->SaveXml() : std::nullopt;
    if (!text)
    {
        return false;
    }
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    // a wreck's trunk goes with it, and a trunk still to be given replaces what is in it
    if (vehicle == nullptr || session.IsPlayerDestroyed(playerId) || pendingGives.contains(playerId))
    {
        pendingRewards[playerId].push_back(*text);
        Log::Write("inventory: player {} has no truck now: its copy of reward object {} waits for its next one", playerId,
                   objectId);
        return true;
    }
    return AddObjectCopy(*vehicle, *text);
}

bool ServerInventoryManager::AddObjectCopy(EngineVehicle& vehicle, const std::string& serialized)
{
    const int copy = EngineObject::LoadXml(serialized);
    if (copy < 0)
    {
        return false;
    }
    const OwnTrunkChangeScope own;
    if (!vehicle.AddObject(copy))
    {
        if (const LuaGameObject made = LuaGame::GetObjectById(copy); made.IsValid())
        {
            made.Remove();
        }
        return false;
    }
    ++appliedCount;
    return true;
}

void ServerInventoryManager::GivePendingRewards(const VehiclesManager& vehiclesManager)
{
    for (auto pending = pendingRewards.begin(); pending != pendingRewards.end();)
    {
        const PlayerId playerId = pending->first;
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
        if (vehicle == nullptr || session.IsPlayerDestroyed(playerId) || pendingGives.contains(playerId))
        {
            ++pending;
            continue;
        }
        std::size_t given = 0;
        for (const std::string& serialized : pending->second)
        {
            given += AddObjectCopy(*vehicle, serialized) ? 1 : 0;
        }
        Log::Write("inventory: player {}'s truck gets {} of the {} reward object(s) that waited for it", playerId, given,
                   pending->second.size());
        GiveServerTrunk(playerId, *puppet);
        pending = pendingRewards.erase(pending);
    }
}

// host (game thread): a script changed a trunk (a level's trigger giving the story teller's puppet items, a talk's or
// quest's result on the rewarded puppet before RewardsManager settles it): a client's game does not change its own,
// so the client whose puppet it was gets its trunk.
EventResult ServerInventoryManager::OnItemsChange(const RepositoryItemsChangeEvent& event)
{
    if (event.stage == EngineProtocolWorkshopServiceStage_After && event.done != 0)
    {
        scriptChanges.emplace_back(event.vehicle, event.repository);
    }
    return EventResult::Continue;
}

void ServerInventoryManager::GiveScriptChangedTrunks(const VehiclesManager& vehiclesManager)
{
    if (scriptChanges.empty())
    {
        return;
    }
    const std::vector<std::pair<const void*, const void*>> changes = std::exchange(scriptChanges, {});
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        const EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
        const void* const cargo = vehicle != nullptr ? static_cast<const void*>(vehicle->GetCargoRepository()) : nullptr;
        if (vehicle != nullptr &&
            std::ranges::any_of(changes, [&](const auto& change)
                                { return change.first == static_cast<const void*>(vehicle) ||
                                         (cargo != nullptr && change.second == cargo); }))
        {
            Log::Write("inventory: a script changed player {}'s puppet's trunk; the player gets it", playerId);
            GiveServerTrunk(playerId, *puppet);
        }
    }
}

bool ServerInventoryManager::GiveReward(const VehiclesManager& vehiclesManager,
                                  PlayerId playerId, std::int32_t prototypeId, std::int32_t count)
{
    const OwnTrunkChangeScope own;
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    if (vehicle == nullptr)
    {
        return false;
    }
    bool changed = false;
    if (count > 0)
    {
        const std::string_view name = EnginePrototype::GetName(prototypeId);
        bool fits = false;
        if (name.empty() || !puppet->CanPlaceItems(name, count, fits))
        {
            return false;
        }
        bool placed = false;
        changed = puppet->AddItems(name, count, placed) && placed;
        if (changed && !fits)
        {
            Log::Write("inventory: player {}'s reward ({} of prototype {}) did not fit: the rest is in a box by its "
                       "puppet",
                       playerId, count, prototypeId);
        }
    }
    else
    {
        changed = ChangeTrunk(*puppet, prototypeId, count);
    }
    if (changed)
    {
        ++appliedCount;
    }
    GiveServerTrunk(playerId, *puppet);
    return changed;
}

NetworkProtocol::InventoryChangeResult ServerInventoryManager::ChangeWithPuppet(PlayerId playerId,
                                                                          const WrappedPlayerVehicle& puppet,
                                                                          const NetworkProtocol::InventoryChange& change)
{
    NetworkProtocol::InventoryChangeResult result;
    VehicleAppearance appearance;
    Vector3 position;
    EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    if (vehicle != nullptr && !change.chestIds.empty())
    {
        // what the window put down while it had no chest (held on the ground) goes into the game's
        // box first: the chests open onto an empty ground, as the window's own opening does
        if (const EngineRepository* const held = vehicle->GetGroundRepository();
            held != nullptr && held->GetChestIds().empty() && !ReadRepository(*held).empty())
        {
            Log::Write("inventory: player {}'s inventory window has chests now: what it put down goes into a box",
                       playerId);
            if (!PutGroundBack(playerId, *vehicle, *vehicle->GetGroundRepository()))
            {
                return result;  // refused: the client gets the host's trunk and chests
            }
        }
    }
    EngineRepository* const ground = vehicle != nullptr ? vehicle->GetGroundRepository() : nullptr;
    const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunkNow = Read(vehicle);
    if (!trunkNow || ground == nullptr || !puppet.ReadAppearance(appearance) || !puppet.GetPosition(position))
    {
        Log::Write("inventory: player {}'s inventory window refused: its puppet cannot be read", playerId);
        return result;
    }
    std::map<std::string, std::string> slots;
    for (const VehicleAppearance::Part& part : appearance.parts)
    {
        slots[part.slotName] = part.prototypeName;
    }
    for (const auto& [slot, objectId] : vehicle->GetGadgets())
    {
        if (const EngineObject* const gadget = EngineObject::Find(objectId))
        {
            slots[GadgetSlotName(slot)] = std::string(EnginePrototype::GetName(gadget->GetPrototypeId()));
        }
    }
    for (const VehicleAppearance::Part& slot : change.slots)  // a refusal puts these back
    {
        const auto part = slots.find(slot.slotName);
        result.slots.push_back({slot.slotName, part != slots.end() ? part->second : std::string()});
    }
    // the inventory window moves guns and gadgets: the truck's body (its chassis, cabin and basket) changes only in a
    // workshop's exchange window
    if (const auto body = std::ranges::find_if(change.slots, [](const VehicleAppearance::Part& slot)
                                               { return std::ranges::find(VehiclePrototypes::BodySlotNames, slot.slotName) !=
                                                        VehiclePrototypes::BodySlotNames.end(); });
        body != change.slots.end())
    {
        Log::Write("inventory: player {}'s inventory window refused: it changes the body slot '{}'", playerId,
                   body->slotName);
        return result;
    }
    // the window's ground: the puppet's filled as the game's window opening fills it (the chests the game finds near
    // it, by the truck's taking sphere: what the client's window found near its truck, where the puppet stands while
    // the window is open); they get back what is left right after the move (CloseWindowGround)
    std::size_t chestCount = 0;
    if (!change.chestIds.empty())
    {
        const std::vector<std::int32_t> near = vehicle->FillGround() ? ground->GetChestIds() : std::vector<std::int32_t>();
        chestCount = static_cast<std::size_t>(std::ranges::count_if(
            change.chestIds, [&near](std::int32_t chestId) { return std::ranges::find(near, chestId) != near.end(); }));
        if (chestCount != change.chestIds.size())
        {
            Log::Write("inventory: player {}'s inventory window: {} of its {} chest(s) are near its puppet ({} near it here)",
                       playerId, chestCount, change.chestIds.size(), near.size());
        }
    }
    bool known = true;  // every prototype id has a name here
    const auto byName = [&known](const std::vector<NetworkProtocol::InventoryItem>& items)
    {
        std::map<std::string, std::int32_t> names;
        for (const NetworkProtocol::InventoryItem& item : items)
        {
            const std::string_view name = EnginePrototype::GetName(item.prototypeId);
            known = known && !name.empty();
            if (!name.empty())
            {
                names[std::string(name)] += item.amount;
            }
        }
        return names;
    };
    const std::map<std::string, std::int32_t> trunk = byName(*trunkNow);
    const std::map<std::string, std::int32_t> trunkChange = byName(change.trunk);
    const std::map<std::string, std::int32_t> groundItems = byName(ReadRepository(*ground));
    InventoryCheck check;
    if (known)
    {
        check = CheckInventoryChange(groundItems, trunk, slots, trunkChange, change.slots);
    }
    else
    {
        check.reason = "an unknown prototype";
    }
    if (!check.valid)
    {
        Log::Write("inventory: player {}'s inventory window refused: {} ({} chest(s) near)", playerId, check.reason,
                   chestCount);
        return result;
    }
    std::vector<NetworkProtocol::ObjectPair> pairs;
    std::string moveReason;
    if (!MoveWithPuppet(*vehicle, *ground, clientObjects[playerId], change, pairs, moveReason))
    {
        Log::Write("inventory: player {}'s inventory window refused: {}", playerId, moveReason);
        if (syncInspector)
        {
            syncInspector->ReportDesync(DesyncReport::TruckObjectNotAsServer(playerId, moveReason));
        }
        return result;
    }
    PairObjects(playerId, pairs);
    unsigned changes = 0;
    for (const NetworkProtocol::InventoryItem& item : change.trunk)
    {
        changes += static_cast<unsigned>(std::abs(item.amount));
    }
    appliedCount += changes;
    result.accepted = true;
    result.slots.clear();
    Log::Write("inventory: player {}'s inventory window {}: {} trunk change(s), {} slot(s), {} chest(s) opened{}",
               playerId, change.windowOpen ? "move (still open)" : "done", changes, change.slots.size(), chestCount,
               check.ground.empty() ? std::string() : std::format(", {} kind(s) left on its ground", check.ground.size()));
    return result;
}

// the moves of the client's window, as the game's window makes them on the puppet, each item
// itself (its affixes, condition): the very objects the change names (the client's own through
// clientObjects, a chest item by the host's id, a part this change takes off a slot) move through the
// ground - the parts taken off the changed slots and what left the trunk go down, then what came into
// the trunk and onto the slots comes up from there -, each where the change says it is, and together
// of the kinds the change moved (CheckInventoryChange checked those). Not all done: the moves done so
// far are undone, false (reason). pairs: the client's objects the change showed (the parts taken off,
// what came up).
bool ServerInventoryManager::MoveWithPuppet(EngineVehicle& vehicle, EngineRepository& ground,
                                      const std::map<std::int32_t, std::int32_t>& clientObjects,
                                      const NetworkProtocol::InventoryChange& change,
                                      std::vector<NetworkProtocol::ObjectPair>& pairs, std::string& reason)
{
    EngineRepository* const cargo = vehicle.GetCargoRepository();
    if (cargo == nullptr || change.slotsTakenOff.size() != change.slots.size() ||
        change.slotsPutOn.size() != change.slots.size())
    {
        reason = cargo == nullptr ? "its puppet has no trunk" : "its slots' objects are not one for each slot";
        return false;
    }
    struct Move
    {
        enum class Kind
        {
            SlotOff,  // objectId from slotName to the ground
            SlotOn,   // objectId from the ground onto slotName
            Down,     // objectId from the trunk to the ground
            Up,       // ... from the ground into the trunk
        };
        Kind kind;
        std::string slotName;
        std::int32_t objectId = -1;
    };
    std::vector<Move> done;
    // a gun slot's part or a cabin's gadget (GadgetSlotName), through the ground
    const auto takeOff = [&vehicle, &ground](const std::string& slotName)
    {
        const std::optional<std::int32_t> gadgetSlot = GadgetSlotIndex(slotName);
        return gadgetSlot ? vehicle.TakeGadget(*gadgetSlot, &ground) : vehicle.TakeSlotPart(slotName, ground);
    };
    const auto putOn = [&vehicle, &ground](const std::string& slotName, std::int32_t objectId)
    {
        const std::optional<std::int32_t> gadgetSlot = GadgetSlotIndex(slotName);
        return gadgetSlot ? vehicle.PutGadget(*gadgetSlot, &ground, objectId)
                          : vehicle.PutSlotPart(slotName, ground, objectId);
    };
    const auto undo = [&]()
    {
        for (auto move = done.rbegin(); move != done.rend(); ++move)
        {
            bool undone = false;
            switch (move->kind)
            {
                case Move::Kind::SlotOff:
                    undone = putOn(move->slotName, move->objectId);
                    break;
                case Move::Kind::SlotOn:
                    undone = takeOff(move->slotName).has_value();
                    break;
                case Move::Kind::Down:
                    undone = cargo->MoveObjectIn(move->objectId);
                    break;
                case Move::Kind::Up:
                    undone = ground.MoveObjectIn(move->objectId);
                    break;
            }
            if (!undone)
            {
                Log::Write("inventory: a move of puppet {} could not be undone (slot '{}', object {})", vehicle.GetId(),
                           move->slotName, move->objectId);
            }
        }
        pairs.clear();
        return false;
    };
    std::map<std::int32_t, std::int32_t> takenOff;  // the client's part -> the host's, taken off by this change
    const auto find = [&](const NetworkProtocol::WindowObject& object) -> std::optional<std::int32_t>
    {
        if (object.serverChestItemId >= 0)
        {
            return object.serverChestItemId;
        }
        if (const auto part = takenOff.find(object.objectId); part != takenOff.end())
        {
            return part->second;
        }
        if (const auto known = clientObjects.find(object.objectId); known != clientObjects.end())
        {
            return known->second;
        }
        return std::nullopt;
    };
    const auto holds = [](const EngineRepository& repository, std::int32_t objectId)
    {
        return std::ranges::any_of(repository.GetItems(), [objectId](const EngineRepositoryItem& item)
                                   { return item.kind == EngineRepositoryItem::Kind::Object && item.objectId == objectId; });
    };
    const auto nameOf = [](std::int32_t objectId)
    {
        const EngineObject* const object = EngineObject::Find(objectId);
        return object != nullptr ? std::string(EnginePrototype::GetName(object->GetPrototypeId())) : std::string();
    };
    std::map<std::string, std::int32_t> moved;  // the trunk's kinds the named objects moved (the change's: trunk)
    // 1. the parts taken off the changed slots go down
    for (std::size_t index = 0; index < change.slots.size(); ++index)
    {
        const std::int32_t clientPart = change.slotsTakenOff[index].objectId;
        if (clientPart < 0)
        {
            continue;
        }
        const std::string& slotName = change.slots[index].slotName;
        const std::optional<std::int32_t> partId = takeOff(slotName);
        if (!partId)
        {
            reason = std::format("its slot '{}' has no part to take off", slotName);
            return undo();
        }
        done.push_back({Move::Kind::SlotOff, slotName, *partId});
        takenOff[clientPart] = *partId;
        pairs.push_back({*partId, clientPart});
    }
    // 2. what left the trunk goes down
    for (const NetworkProtocol::WindowObject& object : change.trunkOut)
    {
        const std::optional<std::int32_t> objectId = find(object);
        if (!objectId || !holds(*cargo, *objectId) || !ground.MoveObjectIn(*objectId))
        {
            reason = std::format("its trunk's object {} (here {}) is not in its puppet's trunk", object.objectId,
                                 objectId.value_or(-1));
            return undo();
        }
        done.push_back({Move::Kind::Down, {}, *objectId});
        --moved[nameOf(*objectId)];
    }
    // 3. what came into the trunk comes up
    for (const NetworkProtocol::WindowObject& object : change.trunkIn)
    {
        const std::optional<std::int32_t> objectId = find(object);
        if (!objectId || !holds(ground, *objectId) || !cargo->MoveObjectIn(*objectId))
        {
            reason = std::format("object {} (here {}) is not on its puppet's window ground, or its trunk has no room for it",
                                 object.objectId, objectId.value_or(-1));
            return undo();
        }
        done.push_back({Move::Kind::Up, {}, *objectId});
        ++moved[nameOf(*objectId)];
        pairs.push_back({*objectId, object.objectId});
    }
    // 4. the changed slots take their new parts
    for (std::size_t index = 0; index < change.slots.size(); ++index)
    {
        const NetworkProtocol::WindowObject& object = change.slotsPutOn[index];
        const VehicleAppearance::Part& slot = change.slots[index];
        const std::optional<std::int32_t> gadgetSlot = GadgetSlotIndex(slot.slotName);
        if (object.objectId < 0)
        {
            const bool held = gadgetSlot ? vehicle.GetGadgets().contains(*gadgetSlot) : vehicle.GetPart(slot.slotName) != nullptr;
            if (!slot.prototypeName.empty() && !held)
            {
                reason = std::format("its slot '{}' names no part for its '{}'", slot.slotName, slot.prototypeName);
                return undo();
            }
            continue;
        }
        const std::optional<std::int32_t> objectId = find(object);
        // the engine's SetPart takes any slot name: only a slot the truck has, for that part (the game's check; a
        // gadget's AddGadget checks its slot itself)
        const EngineObject* const part = objectId ? EngineObject::Find(*objectId) : nullptr;
        if (part != nullptr && !gadgetSlot && !vehicle.PartFitsSlot(slot.slotName, part->GetPrototypeId()))
        {
            reason = std::format("its truck has no slot '{}' for a '{}'", slot.slotName, slot.prototypeName);
            return undo();
        }
        if (!objectId || !holds(ground, *objectId) || nameOf(*objectId) != slot.prototypeName ||
            !putOn(slot.slotName, *objectId))
        {
            reason = std::format("object {} (here {}) is not a '{}' on its puppet's window ground for slot '{}'",
                                 object.objectId, objectId.value_or(-1), slot.prototypeName, slot.slotName);
            return undo();
        }
        done.push_back({Move::Kind::SlotOn, slot.slotName, *objectId});
        pairs.push_back({*objectId, object.objectId});
    }
    for (const NetworkProtocol::InventoryItem& item : change.trunk)
    {
        moved[std::string(EnginePrototype::GetName(item.prototypeId))] -= item.amount;
    }
    if (std::ranges::any_of(moved, [](const auto& kind) { return kind.second != 0; }))
    {
        reason = "the objects it names are not the kinds it moved";
        return undo();
    }
    return true;
}

void ServerInventoryManager::ForgetAll()
{
    pendingGives.clear();
    pendingRewards.clear();
    known.clear();
    puppetIds.clear();
    destroyedPuppets.clear();
    clientObjects.clear();
    scriptChanges.clear();
    waitingTakes.clear();
    waitingChanges.clear();
}

void ServerInventoryManager::UpdateRole(const VehiclesManager& vehiclesManager,
                                        [[maybe_unused]] const std::set<int>& changedAppearances, double now)
{
    std::ranges::move(serverSession.TakeTakeChestsRequests(), std::back_inserter(waitingTakes));
    std::ranges::move(serverSession.TakeInventoryChanges(), std::back_inserter(waitingChanges));
    if (!waitingTakes.empty() || !waitingChanges.empty())
    {
        TakeForClients(vehiclesManager);
        ChangeForClients(vehiclesManager);
    }
    GiveNewPuppets(vehiclesManager, now);
    GivePendingTrunks(vehiclesManager, now);
    GivePendingRewards(vehiclesManager);
    GiveScriptChangedTrunks(vehiclesManager);
}
