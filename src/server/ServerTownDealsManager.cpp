// ServerTownDealsManager.cpp

#include "server/ServerTownDealsManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "data/VehiclePrototypes.h"
#include "server/TownDealCheck.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "multiplayer/MainPlayerBorrower.h"
#include "objects/EngineGun.h"
#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <functional>
#include <map>
#include <ranges>
#include <set>
#include <string_view>

namespace
{
    using ItemTrade = TownDealsManager::ItemTrade;

    // the condition a sold part fetches its price in: what the client's game had, no better than
    // the puppet's part's while it is still that one (the puppet's appearance, or the whole
    // puppet after a truck trade, can follow the client's before the deal comes)
    float SoldCondition(const EngineVehicle& puppet, const NetworkProtocol::TownDealAmount& amount)
    {
        const float reported = std::clamp(amount.amount, 0.0f, 1.0f);
        if (!amount.slotName.empty() && puppet.GetPartPrototypeId(amount.slotName) == amount.soldPrototypeId)
        {
            if (const std::optional<EngineVehicle::PartHealth> part = puppet.GetPartHealth(amount.slotName);
                part && part->maximum > 0.0f)
            {
                return std::min(std::clamp(part->health / part->maximum, 0.0f, 1.0f), reported);
            }
        }
        return reported;
    }

    std::optional<EngineProtocolArticle> FindArticle(const EngineTown& town, std::int32_t prototypeId)
    {
        for (const EngineProtocolArticle& article : town.GetArticles())
        {
            if (article.prototypeId == prototypeId)
            {
                return article;
            }
        }
        return std::nullopt;
    }

    // a done skin deal puts the skin on the client's puppet as the skin window puts its chosen
    // skin on the truck (the vehicle's own skin of it, EngineVehicle::SetWorkshopSkin); the others'
    // copies follow the puppet's. The window's buy itself is not run: it reads its chooser and needs
    // the window shown, and all it does besides is take skin-price, which the deal's check takes. (A
    // repair, refuel or recharge is the workshop's own service on the puppet; a cabin, basket or
    // truck deal the game's own exchange with the host's copy of the window; a gun the game's own
    // drag: TradeSlotPart.)
    void ApplyToPuppet(ServerSession& session, PlayerId playerId, const WrappedPlayerVehicle& puppet,
                       const NetworkProtocol::TownDeal& deal)
    {
        if (deal.kind != NetworkProtocol::TownDealKind::Skin)
        {
            return;
        }
        EngineVehicle* const vehicle = puppet.GetEngineVehicle();
        if (vehicle == nullptr || !vehicle->SetWorkshopSkin(deal.skin))
        {
            Log::Write("workshop: player {}'s skin {} cannot be put on its puppet", playerId, deal.skin);
            return;
        }
        ServerVehiclesManager::SharePuppetAppearance(session, playerId, puppet);
    }

    // what a service list's item of the deal serves on the puppet: Repair the hull (its "CHASSIS":
    // the truck itself) or a part, Refuel the truck, Recharge the gun of that weapon index; null
    // when the puppet has none
    const EngineObject* FindServiceTarget(const NetworkProtocol::TownDeal& deal, const WrappedPlayerVehicle& puppet,
                                          const NetworkProtocol::TownDealAmount& amount)
    {
        EngineVehicle* const vehicle = puppet.GetEngineVehicle();
        switch (deal.kind)
        {
        case NetworkProtocol::TownDealKind::Repair:
            return amount.slotName == VehiclePrototypes::ChassisSlot ? vehicle : vehicle->GetPart(amount.slotName);
        case NetworkProtocol::TownDealKind::Refuel:
            return vehicle;
        case NetworkProtocol::TownDealKind::Recharge:
        {
            const std::vector<EngineGun*> weapons = puppet.GetWeapons();
            return amount.weaponIndex >= 0 && static_cast<std::size_t>(amount.weaponIndex) < weapons.size()
                       ? weapons[static_cast<std::size_t>(amount.weaponIndex)]
                       : nullptr;
        }
        default:
            return nullptr;
        }
    }

    EngineProtocolWorkshopService ServiceOf(NetworkProtocol::TownDealKind kind)
    {
        switch (kind)
        {
        case NetworkProtocol::TownDealKind::Refuel:
            return EngineProtocolWorkshopService_Refuel;
        case NetworkProtocol::TownDealKind::Recharge:
            return EngineProtocolWorkshopService_Recharge;
        case NetworkProtocol::TownDealKind::Skin:
            return EngineProtocolWorkshopService_Skin;
        default:
            return EngineProtocolWorkshopService_Repair;
        }
    }

    // the objects an Item sale names (the server's that the client's sold ones are, TownDeal::soldObjectIds) are
    // the puppet's trunk's, each once, one for each amount, of the amount's prototype. False (reason) otherwise.
    bool CheckSoldObjectIds(const EngineVehicle& vehicle, const std::vector<std::int32_t>& soldIds,
                            const std::vector<NetworkProtocol::TownDealAmount>& amounts, std::string& reason)
    {
        if (soldIds.size() != amounts.size())
        {
            reason = std::format("it names {} object(s) for {} item(s) sold", soldIds.size(), amounts.size());
            return false;
        }
        std::set<std::int32_t> inTrunk;
        for (const auto& [objectId, prototypeId] : InventoryManager::ReadTrunkObjects(&vehicle))
        {
            inTrunk.insert(objectId);
        }
        for (std::size_t index = 0; index < soldIds.size(); ++index)
        {
            const std::int32_t objectId = soldIds[index];
            const EngineObject* const object = inTrunk.erase(objectId) != 0 ? EngineObject::Find(objectId) : nullptr;
            if (object == nullptr)
            {
                reason = std::format("object {} is not in its puppet's trunk (or named twice)", objectId);
                return false;
            }
            if (object->GetPrototypeId() != amounts[index].soldPrototypeId)
            {
                reason = std::format("object {} is of prototype {}, its game's of {}", objectId, object->GetPrototypeId(),
                                     amounts[index].soldPrototypeId);
                return false;
            }
        }
        return true;
    }

    // an Item deal on the puppet as the client's shop window made it, each item itself: the
    // sold ones leave its trunk for the town (EngineTown::SellItem: a ware into the shop's stock,
    // anything else into the town's storage), bought wares are made into its trunk as the shop
    // window makes them and leave the shop's stock (EngineTown::SellWares), bought items of the
    // town's storage (storageObjectIds) move from there into its trunk. False (reason) when one is
    // not done; what was done is undone where it can be (a ware sold is in the stock: its article
    // is the caller's to set back).
    bool TradeItems(EngineTown& town, const WrappedPlayerVehicle& puppet, const ItemTrade& item, std::int32_t count,
                    const std::vector<std::int32_t>& soldObjectIds, const std::vector<std::int32_t>& storageObjectIds,
                    std::string& reason)
    {
        EngineVehicle* const vehicle = puppet.GetEngineVehicle();
        EngineRepository* const cargo = vehicle != nullptr ? vehicle->GetCargoRepository() : nullptr;
        if (cargo == nullptr)
        {
            reason = "its puppet has no trunk";
            return false;
        }
        if (!item.bought)
        {
            const std::vector<std::int32_t>& soldIds = soldObjectIds;  // checked: CheckSoldObjectIds
            // a ware the town takes is deleted into the shop's stock (the items of one deal are of one prototype)
            const bool ware = EnginePrototype::IsKindOf(item.prototypeId, EngineClasses::Ware);
            for (std::size_t index = 0; index < soldIds.size(); ++index)
            {
                const EngineObject* const object = EngineObject::Find(soldIds[index]);
                if (object == nullptr || !town.SellItem(*object))
                {
                    // the ones sold before come back: a ware made again into the trunk as the shop window makes a
                    // bought one (the caller sets the stock back), anything else out of the town's storage
                    if (ware && index > 0 &&
                        !InventoryManager::ChangeTrunk(puppet, item.prototypeId, static_cast<std::int32_t>(index)))
                    {
                        Log::Write("workshop: {} ware(s) of prototype {} sold before a refused one cannot be made again",
                                   index, item.prototypeId);
                    }
                    for (std::size_t back = 0; back < index && !ware; ++back)
                    {
                        if (EngineObject::Find(soldIds[back]) != nullptr)
                        {
                            cargo->MoveObjectIn(soldIds[back]);  // out of the town's storage again
                        }
                    }
                    reason = std::format("the town did not take object {}", soldIds[index]);
                    return false;
                }
            }
            return true;
        }
        if (EnginePrototype::IsKindOf(item.prototypeId, EngineClasses::Ware))
        {
            if (!InventoryManager::ChangeTrunk(puppet, item.prototypeId, count))
            {
                reason = "its puppet's trunk does not take it";
                return false;
            }
            if (!town.SellWares(item.prototypeId, count))
            {
                InventoryManager::ChangeTrunk(puppet, item.prototypeId, -count);
                reason = "the shop's stock is lower";
                return false;
            }
            return true;
        }
        std::vector<std::pair<std::int32_t, EngineRepository*>> moved;  // the object, its storage
        for (const std::int32_t objectId : storageObjectIds)
        {
            const EngineObject* const object = EngineObject::Find(objectId);
            EngineRepository* const storage = object != nullptr ? object->GetParentRepository() : nullptr;
            if (storage == nullptr || !cargo->MoveObjectIn(objectId))
            {
                for (const auto& [movedId, from] : moved)
                {
                    from->MoveObjectIn(movedId);
                }
                reason = std::format("object {} of the town's storage does not go into its puppet's trunk", objectId);
                return false;
            }
            moved.emplace_back(objectId, storage);
        }
        return true;
    }

    // one move of a client's exchange window on the host's copy: player is the puppet,
    // workshop the try-on truck or the truck for sale; the very object moves as the slot and trunk
    // windows move it - a slot's part, or the trunk's object the client's own one is (findServer:
    // ObjectPair) - and moved is the host's object it moved, for the client's to be paired with.
    // False when it cannot be done (nothing moved).
    bool ApplyTradeWindowMove(EngineVehicle& player, EngineVehicle& workshop, const NetworkProtocol::TradeWindowMove& move,
                              const std::function<std::optional<std::int32_t>(std::int32_t)>& findServer,
                              std::int32_t& moved)
    {
        EngineVehicle& from = move.fromSide == NetworkProtocol::TradeWindowSide::Player ? player : workshop;
        EngineVehicle& to = move.toSide == NetworkProtocol::TradeWindowSide::Player ? player : workshop;
        // the engine's SetPart takes any slot name: only a slot the truck has, for that part (the game's check)
        if (!move.toSlot.empty() && !to.PartFitsSlot(move.toSlot, move.prototypeId))
        {
            Log::Write("workshop: truck {} has no slot '{}' for prototype {}", to.GetId(), move.toSlot, move.prototypeId);
            return false;
        }
        if (!move.fromSlot.empty())
        {
            const EngineObject* const part = from.GetPart(move.fromSlot);
            if (part == nullptr || part->GetPrototypeId() != move.prototypeId)
            {
                return false;
            }
            moved = part->GetId();
            if (!move.toSlot.empty())
            {
                return from.MoveSlotPart(move.fromSlot, to, move.toSlot);
            }
            EngineRepository* const cargo = to.GetCargoRepository();
            return cargo != nullptr && from.TakeSlotPart(move.fromSlot, *cargo).has_value();
        }
        EngineRepository* const fromCargo = from.GetCargoRepository();
        const std::optional<std::int32_t> objectId = findServer(move.objectId);
        const EngineObject* const object = objectId ? EngineObject::Find(*objectId) : nullptr;
        if (fromCargo == nullptr || object == nullptr || object->GetPrototypeId() != move.prototypeId ||
            object->GetParentRepository() != fromCargo)
        {
            return false;
        }
        moved = *objectId;
        if (!move.toSlot.empty())
        {
            return to.PutSlotPart(move.toSlot, *fromCargo, *objectId);
        }
        EngineRepository* const toCargo = to.GetCargoRepository();
        return toCargo != nullptr && toCargo->MoveObjectIn(*objectId);
    }

    const char* SideName(NetworkProtocol::TradeWindowSide side)
    {
        return side == NetworkProtocol::TradeWindowSide::Player ? "player's" : "workshop's";
    }
}

void ServerTownDealsManager::StartRole()
{
    serverSession.SetTownDealHandler([this](const TownDealRequest& request) { OnTownDeal(request); });
}

void ServerTownDealsManager::ForgetAll()
{
    TownDealsManager::ForgetAll();
    tradeSessions.clear();  // (a level's try-on trucks go with it)
}

void ServerTownDealsManager::OnTownDeal(const TownDealRequest& request)
{
    using Kind = NetworkProtocol::TownDealKind;
    const Kind kind = request.deal.kind;
    NetworkProtocol::TownDealResult result;
    switch (kind)
    {
    case Kind::WindowOpen:
        result = OpenTradeWindow(request);
        break;
    case Kind::WindowMove:
        result = MoveInTradeWindow(request);
        break;
    case Kind::WindowCancel:
        result = CancelTradeWindow(request);
        break;
    case Kind::WindowDeal:
        result = DealTradeWindow(request);
        break;
    default:
        result = CheckDeal(request, *vehiclesManager);
        if (!result.accepted && kind == Kind::Item)
        {
            shops.ResendTown(request.deal.townName);  // its copy of the stock changed in its own game
        }
        if (!result.accepted && (kind == Kind::Item || kind == Kind::Gun))
        {
            storages.ResendTown(request.deal.townName);  // ... and its copy of the storages
        }
        if (const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(request.playerId);
            puppet != nullptr && puppet->IsValid())
        {
            if (result.accepted)
            {
                result.trunkCount = inventory.ReadTrunkCount(request.playerId, puppet->GetEngineVehicle());
            }
            // an Item refused: the client's undo makes a new item of what it sold, which is none of the host's
            // objects (and a refused sale may be one its trunk named wrong): it gets the puppet's trunk, before the
            // answer (the client takes a trunk once no deal of its waits)
            else if (kind == Kind::Item)
            {
                inventory.GiveServerTrunk(request.playerId, *puppet);
            }
        }
        break;
    }
    // the server's record of the trunk after the deal or window step, done (or undone) in both games
    if (const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(request.playerId);
        puppet != nullptr && puppet->IsValid())
    {
        inventory.RecordTrunk(request.playerId, *puppet);
    }
    ++(result.accepted ? doneCount : refusedCount);
    serverSession.AnswerTownDeal(request, result);
}

std::optional<ServerTownDealsManager::StorageTrade> ServerTownDealsManager::CheckStorageTrade(const TownDealRequest& request,
                                                                                  const EngineTown& town,
                                                                                  std::string& reason)
{
    using Kind = NetworkProtocol::TownDealKind;
    using StorageKind = EngineTown::StorageKind;
    const NetworkProtocol::TownDeal& deal = request.deal;
    StorageTrade trade;
    std::set<std::int32_t> taken;
    const auto take = [&](StorageKind kind, std::int32_t prototypeId)
    {
        const std::optional<std::int32_t> objectId =
            ServerTownStoragesManager::FindStorageObject(town, kind, prototypeId, deal.storageObjectIds, taken);
        if (!objectId)
        {
            reason = std::format("prototype {} is not in the town's storage", prototypeId);
            return false;
        }
        taken.insert(*objectId);
        trade.takenObjectIds.push_back(*objectId);
        return true;
    };
    for (const NetworkProtocol::TownDealAmount& amount : deal.amounts)
    {
        if (deal.kind == Kind::Gun || deal.kind == Kind::Item)
        {
            if (amount.boughtPrototypeId >= 0 && !(deal.kind == Kind::Item &&
                                                   EnginePrototype::IsKindOf(amount.boughtPrototypeId, EngineClasses::Ware)))
            {
                if (!take(StorageKind::ByPrototype, amount.boughtPrototypeId))
                {
                    return std::nullopt;
                }
            }
        }
    }
    return trade;
}

// a gun bought onto or sold from a slot of the puppet by the game's own drag (as the client's
// shop and slot windows did it): the very gun of the town's storage goes onto the slot, or the
// puppet's own gun goes into the storage (repaired and loaded full, as the shop keeps it). Its
// affixes and condition stay the object's.
bool ServerTownDealsManager::TradeSlotPart(const TownDealRequest& request, EngineTown& town,
                                     const WrappedPlayerVehicle& puppet, const StorageTrade& storageTrade,
                                     std::string& reason)
{
    EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    const NetworkProtocol::TownDealAmount* const gun =
        request.deal.amounts.size() == 1 ? &request.deal.amounts.front() : nullptr;
    if (vehicle == nullptr || gun == nullptr)
    {
        reason = vehicle == nullptr ? "no puppet" : "not one gun";
        return false;
    }
    if (gun->boughtPrototypeId >= 0)
    {
        EngineObject* const part = storageTrade.takenObjectIds.size() == 1
                                       ? EngineObject::Find(storageTrade.takenObjectIds.front())
                                       : nullptr;
        if (part == nullptr || !town.BuyVehicleSlotPart(*vehicle, gun->slotName, *part))
        {
            reason = part == nullptr ? "it bought no gun of the town's storage"
                                     : std::format("its puppet's slot '{}' did not take the town's gun", gun->slotName);
            return false;
        }
        Log::Write("workshop: player {}'s gun bought onto '{}' by the game's drag: object {}", request.playerId,
                   gun->slotName, part->GetId());
        return true;
    }
    if (vehicle->GetPartPrototypeId(gun->slotName) != gun->soldPrototypeId)
    {
        reason = std::format("its puppet has no gun of prototype {} on '{}'", gun->soldPrototypeId, gun->slotName);
        return false;
    }
    const std::optional<std::int32_t> sold = town.SellVehicleSlotPart(*vehicle, gun->slotName);
    if (!sold)
    {
        reason = std::format("the town did not take its puppet's gun on '{}'", gun->slotName);
        return false;
    }
    Log::Write("workshop: player {}'s gun on '{}' sold by the game's drag: object {}", request.playerId, gun->slotName,
               *sold);
    return true;
}

NetworkProtocol::TownDealResult ServerTownDealsManager::Refuse(const TownDealRequest& request, std::string_view reason) const
{
    Log::Write("workshop: player {}'s {} in '{}' refused: {}", request.playerId, KindName(request.deal.kind),
               request.deal.townName, reason);
    return {false, serverSession.GetPlayerMoney(request.playerId).value_or(-1)};
}

NetworkProtocol::TownDealResult ServerTownDealsManager::Accept(const TownDealRequest& request, std::optional<std::int32_t> moneyBefore,
                                                               const TownDealCheck& check)
{
    serverSession.SetPlayerMoney(request.playerId, check.money);
    Log::Write("workshop: player {}'s {} in '{}' done for {} (its game: {}), money {} -> {}", request.playerId,
               KindName(request.deal.kind), request.deal.townName, check.price, request.deal.price, moneyBefore.value_or(-1),
               check.money);
    return {true, check.money, check.price};
}

// The parts common to every deal (its puppet, its town), then the deal's own check: a workshop's service, a gun on a
// slot, items of the trunk or the shop, or what changes the truck's parts or look.
NetworkProtocol::TownDealResult ServerTownDealsManager::CheckDeal(const TownDealRequest& request,
                                                            VehiclesManager& vehiclesManager)
{
    using Kind = NetworkProtocol::TownDealKind;
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(request.playerId);
    EngineTown* const town = EngineTown::FindByName(request.deal.townName);
    const EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    if (vehicle == nullptr || town == nullptr)
    {
        return Refuse(request, vehicle == nullptr ? "no puppet" : "no such town here");
    }
    if (inTown && !inTown(request.playerId, request.deal.townName))
    {
        return Refuse(request, "its truck is not in that town");
    }
    switch (request.deal.kind)
    {
    case Kind::Repair:
    case Kind::Refuel:
    case Kind::Recharge:
        return ServePuppet(request, *town, *puppet);
    case Kind::Cabin:
    case Kind::Basket:
    case Kind::Truck:
        return Refuse(request, "the exchange window's trades come as its steps");
    case Kind::Gun:
        return CheckGunDeal(request, *town, *puppet);
    case Kind::Item:
        return CheckItemDeal(request, *town, *puppet);
    default:
        return CheckPartDeal(request, *town, *puppet);
    }
}

// A gun bought onto a slot or sold off it: the game's own drag between the shop and the slot (the gun object itself
// moves), priced as the town's trade window prices it.
NetworkProtocol::TownDealResult ServerTownDealsManager::CheckGunDeal(const TownDealRequest& request, EngineTown& town,
                                                                     const WrappedPlayerVehicle& puppet)
{
    const NetworkProtocol::TownDeal& deal = request.deal;
    const NetworkProtocol::TownDealAmount* const gun = deal.amounts.size() == 1 ? &deal.amounts.front() : nullptr;
    const std::int32_t gunPrototypeId = gun != nullptr ? std::max(gun->soldPrototypeId, gun->boughtPrototypeId) : -1;
    if (gun == nullptr || gun->slotName.empty() || (gun->soldPrototypeId >= 0) == (gun->boughtPrototypeId >= 0) ||
        !(EnginePrototype::IsKindOf(gunPrototypeId, EngineClasses::Gun) ||
          EnginePrototype::IsKindOf(gunPrototypeId, EngineClasses::CompoundGun)))
    {
        return Refuse(request, "it is not one gun bought or sold");
    }
    // a bought one lies in the town's storage (the client sees only copies of the host's)
    std::string reason;
    const std::optional<StorageTrade> storageTrade = CheckStorageTrade(request, town, reason);
    if (!storageTrade)
    {
        return Refuse(request, reason);
    }
    EngineVehicle& vehicle = *puppet.GetEngineVehicle();
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    const TownDealCheck check = CheckTownDeal(
        deal, money,
        [&](const NetworkProtocol::TownDealAmount& amount) -> std::optional<std::int32_t>
        {
            // the gun itself (its affixes, its condition): a bought one the storage's, a sold one the puppet's on
            // that slot
            const bool bought = amount.boughtPrototypeId >= 0;
            const EngineObject* const object =
                bought ? (storageTrade->takenObjectIds.empty() ? nullptr : EngineObject::Find(storageTrade->takenObjectIds.front()))
                       : vehicle.GetPart(amount.slotName);
            std::int32_t price = -1;
            if (object != nullptr && object->GetPrototypeId() == (bought ? amount.boughtPrototypeId : amount.soldPrototypeId))
            {
                price = town.GetObjectPrice(*object, bought);
            }
            if (price < 0)
            {
                // no such object here: its prototype's price (a sold one in the condition its game reported)
                price = bought ? town.GetItemPrice(amount.boughtPrototypeId, true)
                               : town.GetItemPrice(amount.soldPrototypeId, false, SoldCondition(vehicle, amount));
            }
            if (price < 0)
            {
                return std::nullopt;
            }
            return bought ? price : -price;
        });
    if (!check.valid)
    {
        return Refuse(request, check.reason);
    }
    if (!TradeSlotPart(request, town, puppet, *storageTrade, reason))
    {
        return Refuse(request, reason);
    }
    storages.RestockBought(town, storageTrade->takenObjectIds);
    const NetworkProtocol::TownDealResult result = Accept(request, money, check);
    // the gun as the server's game moved it: the client's slot follows the puppet's
    ServerVehiclesManager::SharePuppetAppearance(serverSession, request.playerId, puppet);
    return result;
}

// Items of one prototype bought into the trunk or sold from it: the shop window's trade, each item itself. What is
// sold is in the puppet's trunk (the very objects its player sold), a ware bought in the shop's stock, another item
// bought in the town's storage.
NetworkProtocol::TownDealResult ServerTownDealsManager::CheckItemDeal(const TownDealRequest& request, EngineTown& town,
                                                                      const WrappedPlayerVehicle& puppet)
{
    const NetworkProtocol::TownDeal& deal = request.deal;
    EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    const std::optional<ItemTrade> item = ReadItemTrade(deal.amounts);
    if (!item || !InventoryManager::Read(vehicle))
    {
        return Refuse(request, !item ? "not items of one prototype bought or sold" : "its puppet's trunk cannot be read");
    }
    const auto count = static_cast<std::int32_t>(deal.amounts.size());
    std::vector<std::int32_t> soldIds;  // sold: the server's objects the client sold
    if (!item->bought)
    {
        // the very items its player sold: their affixes and condition are theirs, not their prototype's
        std::string soldReason;
        for (const std::int32_t clientObjectId : deal.soldObjectIds)
        {
            const std::optional<std::int32_t> hostId = inventory.FindServerObject(request.playerId, clientObjectId);
            if (!hostId)
            {
                soldReason = std::format("its object {} is none of the host's", clientObjectId);
                break;
            }
            soldIds.push_back(*hostId);
        }
        if (!soldReason.empty() || !CheckSoldObjectIds(*vehicle, soldIds, deal.amounts, soldReason))
        {
            const NetworkProtocol::TownDealResult refused = Refuse(request, soldReason);
            if (syncInspector)
            {
                syncInspector->ReportDesync(DesyncReport::TruckObjectNotAsServer(request.playerId, soldReason));
            }
            return refused;
        }
    }
    else if (deal.boughtObjectIds.size() != deal.amounts.size())
    {
        return Refuse(request, std::format("it names {} object(s) for {} item(s) bought", deal.boughtObjectIds.size(),
                                           deal.amounts.size()));
    }
    std::optional<EngineProtocolArticle> articleBefore;  // a ware's stock before the trade (put back when it fails)
    if (EnginePrototype::IsKindOf(item->prototypeId, EngineClasses::Ware))
    {
        if (!item->bought)
        {
            town.GetWarePrice(item->prototypeId, false);  // a sale makes its article, as the game's does
        }
        articleBefore = FindArticle(town, item->prototypeId);
        if (item->bought && (!articleBefore || articleBefore->amount < count))
        {
            return Refuse(request, std::format("it bought {} of ware {}, the shop has {}", count, item->prototypeId,
                                               articleBefore ? articleBefore->amount : 0));
        }
    }
    std::string reason;
    const std::optional<StorageTrade> storageTrade = CheckStorageTrade(request, town, reason);
    if (!storageTrade)
    {
        return Refuse(request, reason);
    }
    // The objects it trades, in order (sold: the puppet's trunk's; bought: the storage's; a ware bought off the shop's
    // list has none). The shop window prices a drag of items once, as its GiveItem does: the first one's price at the
    // stock as it is (an object by itself, else a ware by its article) times their count.
    const std::vector<std::int32_t>& pricedObjectIds = item->bought ? storageTrade->takenObjectIds : soldIds;
    std::optional<std::int32_t> itemPrice;  // each item's (below 0: what the player gets)
    const EngineObject* const first = pricedObjectIds.empty() ? nullptr : EngineObject::Find(pricedObjectIds.front());
    const float condition = item->bought ? 1.0f : std::clamp(deal.amounts.front().amount, SmallestCondition, 1.0f);
    if (const std::int32_t price = first != nullptr ? town.GetObjectPrice(*first, item->bought)
                                                    : town.GetItemPrice(item->prototypeId, item->bought, condition);
        price >= 0)
    {
        itemPrice = item->bought ? price : -price;
    }
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    const TownDealCheck check = CheckTownDeal(deal, money, [&](const NetworkProtocol::TownDealAmount&) { return itemPrice; });
    if (!check.valid)
    {
        return Refuse(request, check.reason);
    }
    const InventoryManager::TrunkObjects trunkBefore =
        item->bought ? InventoryManager::ReadTrunkObjects(vehicle) : InventoryManager::TrunkObjects{};
    if (!TradeItems(town, puppet, *item, count, soldIds, storageTrade->takenObjectIds, reason))
    {
        if (articleBefore)
        {
            town.SetArticle(*articleBefore);  // the stock as it was
        }
        return Refuse(request, reason);
    }
    if (articleBefore)
    {
        shops.SendChanges(deal.townName);  // the ware's stock now, before the answer
    }
    if (item->bought)
    {
        storages.RestockBought(town, storageTrade->takenObjectIds);
    }
    const NetworkProtocol::TownDealResult result = Accept(request, money, check);
    if (item->bought)
    {
        // the client's bought objects are these: a storage's (the objects moved, their own ids), or the shop's new
        // wares (all alike, in the order they came)
        const std::vector<std::int32_t> entered =
            !storageTrade->takenObjectIds.empty()
                ? storageTrade->takenObjectIds
                : InventoryManager::FindEnteredObjects(trunkBefore, InventoryManager::ReadTrunkObjects(vehicle),
                                                       {{item->prototypeId, count}});
        if (entered.size() == deal.boughtObjectIds.size())
        {
            std::vector<NetworkProtocol::ObjectPair> pairs;
            for (std::size_t index = 0; index < entered.size(); ++index)
            {
                pairs.push_back({entered[index], deal.boughtObjectIds[index]});
            }
            inventory.PairObjects(request.playerId, pairs);
        }
        else
        {
            const std::string what =
                std::format("{} object(s) bought into its puppet's trunk for its {}", entered.size(), deal.boughtObjectIds.size());
            Log::Write("workshop: player {}'s {} in '{}': {}; it gets the puppet's trunk", request.playerId,
                       KindName(deal.kind), deal.townName, what);
            if (syncInspector)
            {
                syncInspector->ReportDesync(DesyncReport::TruckObjectNotAsServer(request.playerId, what));
            }
            inventory.GiveServerTrunk(request.playerId, puppet);
        }
    }
    return result;
}

// A part's or the look's change the workshop prices as a service (a skin, a part on a slot), done on the puppet.
NetworkProtocol::TownDealResult ServerTownDealsManager::CheckPartDeal(const TownDealRequest& request, EngineTown& town,
                                                                      const WrappedPlayerVehicle& puppet)
{
    const NetworkProtocol::TownDeal& deal = request.deal;
    if (deal.kind == NetworkProtocol::TownDealKind::Skin && !WrappedVehicle::CanBuySkin(deal.skin))
    {
        return Refuse(request, std::format("skin {} is not one of this game's (extra-skins, its {} skins)", deal.skin,
                                           EngineVehicle::GetSkinCount()));
    }
    // what it bought lies in the town's storage (the client sees only copies of the host's)
    std::string reason;
    if (!CheckStorageTrade(request, town, reason))
    {
        return Refuse(request, reason);
    }
    EngineVehicle& vehicle = *puppet.GetEngineVehicle();
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    const TownDealCheck check = CheckTownDeal(
        deal, money,
        [&](const NetworkProtocol::TownDealAmount& amount) -> std::optional<std::int32_t>
        {
            const std::int32_t price = town.GetServicePrice(vehicle, ServiceOf(deal.kind), amount.amount, amount.slotName);
            return price >= 0 ? std::optional<std::int32_t>(price) : std::nullopt;
        });
    if (!check.valid)
    {
        return Refuse(request, check.reason);
    }
    const NetworkProtocol::TownDealResult result = Accept(request, money, check);
    ApplyToPuppet(serverSession, request.playerId, puppet, deal);
    return result;
}

// a client's repair, refuel or recharge is done by the town's workshop itself, on its puppet
// with its money (the main player borrowed for it; EngineTown::ServePlayerTruck): the game's own
// "all" button - Repair all the hull first, then each part; Refuel all; Recharge all each gun in
// order; each cut to the money - or its list's item of the one part, the truck's fuel or the gun
// the player picked, at its units, nothing when the money does not pay them. Its price is what the
// game took. The hull's health a repair gave is the client's own repair as its game reports it
// (counted, not added again); the fuel and shells are the puppet's, which the client's truck follows.
NetworkProtocol::TownDealResult ServerTownDealsManager::ServePuppet(const TownDealRequest& request, EngineTown& town,
                                                              const WrappedPlayerVehicle& puppet)
{
    const NetworkProtocol::TownDeal& deal = request.deal;
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    EngineVehicle& vehicle = *puppet.GetEngineVehicle();
    if (!money || *money < 0)
    {
        return Refuse(request, "its money is not known");
    }
    std::int32_t targetObjectId = -1;  // the whole truck
    std::int32_t units = 0;
    std::string what = "the whole truck";
    if (!deal.wholeTruck)
    {
        const NetworkProtocol::TownDealAmount* const amount = deal.amounts.size() == 1 ? &deal.amounts.front() : nullptr;
        const EngineObject* const target = amount != nullptr ? FindServiceTarget(deal, puppet, *amount) : nullptr;
        if (target == nullptr)
        {
            return Refuse(request, "not one part, gun or the fuel of its puppet");
        }
        targetObjectId = target->GetId();
        units = static_cast<std::int32_t>(std::lround(amount->amount));
        what = std::format("object {} ({} unit(s))", targetObjectId, units);
    }
    const float healthBefore = vehicle.GetHealth().value_or(0.0f);
    std::optional<std::int32_t> price;
    {
        // the workshop's routines take the player's truck and money: the client's, for this service
        const MainPlayerBorrower borrower(vehicle.GetId(), *money);
        if (borrower.IsBorrowed() && town.ServePlayerTruck(ServiceOf(deal.kind), targetObjectId, units) &&
            borrower.GetMoney() >= 0)
        {
            price = *money - borrower.GetMoney();
        }
    }
    if (!price || *price <= 0)
    {
        Log::Write("workshop: player {}'s {} of {} in '{}' refused: the workshop {} (its game took {})", request.playerId,
                   KindName(deal.kind), what, deal.townName, price ? "gave nothing for its money" : "cannot run here",
                   deal.price);
        // Its game offered what the puppet does not need: the client's own burning runs ahead of the
        // host's count by less than a step, which is sent only by steps. It takes the count again.
        serverSession.ResendPlayerHealth(request.playerId);
        return {false, *money};
    }
    if (const float healed = vehicle.GetHealth().value_or(healthBefore) - healthBefore; healed > 0.0f)
    {
        vehicles.ApproveHealing(request.playerId, healed);
    }
    serverSession.SetPlayerMoney(request.playerId, *money - *price);
    Log::Write("workshop: player {}'s {} of {} in '{}' done by the workshop for {} (its game: {}), money {} -> {}",
               request.playerId, KindName(deal.kind), what, deal.townName, *price, deal.price, *money, *money - *price);
    return {true, *money - *price, *price};
}

NetworkProtocol::TownDealResult ServerTownDealsManager::OpenTradeWindow(const TownDealRequest& request)
{
    using Kind = NetworkProtocol::TownDealKind;
    const NetworkProtocol::TownDeal& deal = request.deal;
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);

    if (tradeSessions.contains(request.playerId))
    {
        Log::Write("workshop: player {}'s exchange window opened again; its last one is given up", request.playerId);
        EndTradeSession(request.playerId, true);
    }
    const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(request.playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    EngineTown* const town = EngineTown::FindByName(deal.townName);
    const bool truckTrade = deal.windowKind == Kind::Truck;
    // what another player's open window trades is that player's until it closes: a truck for sale stays in the
    // storage meanwhile, and a second window on it would deal the first player's truck after that deal
    std::set<std::int32_t> traded;
    for (const auto& [otherId, other] : tradeSessions)
    {
        traded.insert(other.storageObjectId);
    }

    const NetworkProtocol::TownDealResult refused{.accepted = false, .money = money.value_or(-1)};
    if (std::ranges::any_of(deal.storageObjectIds, [&traded](std::int32_t id) { return traded.contains(id); }))
    {
        Log::Write("workshop: player {}'s {} in '{}' refused: another player's exchange window trades it",
                   request.playerId, KindName(deal.kind), deal.townName);
        return refused;
    }
    // the part or truck for sale in the town's storage (the one the client named, else one of its prototype)
    const std::optional<std::int32_t> objectId =
        town != nullptr ? ServerTownStoragesManager::FindStorageObject(
                              *town, truckTrade ? EngineTown::StorageKind::Vehicles : EngineTown::StorageKind::CabinsAndBaskets,
                              deal.windowPrototypeId, deal.storageObjectIds, traded)
                        : std::nullopt;
    EngineObject* const object = objectId ? EngineObject::Find(*objectId) : nullptr;
    const bool truckInTown = town != nullptr && (!inTown || inTown(request.playerId, deal.townName));
    if (vehicle == nullptr || !truckInTown || object == nullptr)
    {
        Log::Write("workshop: player {}'s {} in '{}' refused: {}", request.playerId, KindName(deal.kind), deal.townName,
                   vehicle == nullptr ? "no puppet"
                   : town == nullptr  ? "no such town here"
                   : !truckInTown     ? std::string("its truck is not in that town")
                                      : std::format("prototype {} is not in the town's storage", deal.windowPrototypeId));
        return refused;
    }
    TradeSession trade;
    trade.kind = deal.windowKind;
    trade.townName = deal.townName;
    trade.puppetObjectId = vehicle->GetId();
    trade.storageObjectId = object->GetId();
    if (truckTrade)
    {
        if (EngineVehicle::Find(object->GetId()) == nullptr)
        {
            Log::Write("workshop: player {}'s {} refused: object {} is no truck", request.playerId, KindName(deal.kind),
                       object->GetId());
            return refused;
        }
        trade.tradeVehicleId = object->GetId();
    }
    else
    {
        // the try-on truck the window makes for the part: no world vehicle
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        const EngineVehicle* const tryOn = vehicle->MakeTradeVehicle(*object);
        if (tryOn == nullptr)
        {
            Log::Write("workshop: player {}'s {} refused: no try-on truck for object {}", request.playerId,
                       KindName(deal.kind), object->GetId());
            return refused;
        }
        trade.tradeVehicleId = tryOn->GetId();
    }
    // the window's stand-in: its lists as its opening makes them, the puppet the player's truck
    if (EngineVehicle* const tradeVehicle = EngineVehicle::Find(trade.tradeVehicleId))
    {
        trade.window = EngineTradeWindow::Open(*town, *vehicle, *object, *tradeVehicle);
    }
    if (!trade.window.IsOpen())
    {
        Log::Write("workshop: player {}'s {} refused: the exchange window's lists cannot be made for object {}",
                   request.playerId, KindName(deal.kind), object->GetId());
        if (!truckTrade)
        {
            EngineVehicle::DeleteTradeVehicle(trade.tradeVehicleId);
        }
        return refused;
    }
    Log::Write("workshop: player {}'s {} in '{}': object {} on truck {}", request.playerId, KindName(deal.kind),
               deal.townName, object->GetId(), trade.tradeVehicleId);
    tradeSessions[request.playerId] = std::move(trade);
    return {true, money.value_or(-1)};
}

// The moves in an order the trucks take them: one whose slot is still taken waits for the others.
NetworkProtocol::TownDealResult ServerTownDealsManager::MoveInTradeWindow(const TownDealRequest& request)
{
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    const auto found = tradeSessions.find(request.playerId);
    const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(request.playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    EngineVehicle* const workshop = found != tradeSessions.end() ? EngineVehicle::Find(found->second.tradeVehicleId) : nullptr;
    if (vehicle == nullptr || workshop == nullptr || vehicle->GetId() != found->second.puppetObjectId)
    {
        Log::Write("workshop: player {}'s {} refused: {}", request.playerId, KindName(request.deal.kind),
                   found == tradeSessions.end() ? "no exchange window open" : "its trucks are gone");
        if (found != tradeSessions.end())
        {
            ++found->second.failedMoves;
        }
        return {false, money.value_or(-1)};
    }
    const auto findServer = [this, &request](std::int32_t objectId)
    { return inventory.FindServerObject(request.playerId, objectId); };
    std::vector<NetworkProtocol::TradeWindowMove> left = request.deal.moves;
    for (bool moved = true; moved && !left.empty();)
    {
        moved = false;
        for (auto move = left.begin(); move != left.end();)
        {
            if (std::int32_t serverObjectId = -1; ApplyTradeWindowMove(*vehicle, *workshop, *move, findServer, serverObjectId))
            {
                inventory.PairObjects(request.playerId, {{serverObjectId, move->objectId}});
                found->second.applied.push_back(*move);
                move = left.erase(move);
                moved = true;
            }
            else
            {
                ++move;
            }
        }
    }
    for (const NetworkProtocol::TradeWindowMove& move : left)
    {
        Log::Write("workshop: player {}'s exchange window: its object {} of prototype {} from the {} {} to the {} {} "
                   "cannot be moved here",
                   request.playerId, move.objectId, move.prototypeId, SideName(move.fromSide),
                   move.fromSlot.empty() ? "trunk" : move.fromSlot, SideName(move.toSide),
                   move.toSlot.empty() ? "trunk" : move.toSlot);
    }
    found->second.failedMoves += static_cast<unsigned>(left.size());
    return {left.empty(), money.value_or(-1)};
}

NetworkProtocol::TownDealResult ServerTownDealsManager::CancelTradeWindow(const TownDealRequest& request)
{
    const auto found = tradeSessions.find(request.playerId);
    const bool differs = found != tradeSessions.end() && found->second.failedMoves > 0;
    Log::Write("workshop: player {}'s {}{}", request.playerId, KindName(request.deal.kind),
               found == tradeSessions.end() ? " (no exchange window open)"
               : differs ? "; its truck as the host has it goes to it (moves were not made here)"
                         : "");
    EndTradeSession(request.playerId, differs);
    return {true, serverSession.GetPlayerMoney(request.playerId).value_or(-1)};
}

// The game's own deal with the host's copy of the window, priced by the host; refused, the copy
// is given up and the client gets its truck as the puppet has it (and the town's storages).
NetworkProtocol::TownDealResult ServerTownDealsManager::DealTradeWindow(const TownDealRequest& request)
{
    using Kind = NetworkProtocol::TownDealKind;
    const NetworkProtocol::TownDeal& deal = request.deal;
    const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(request.playerId);
    const auto found = tradeSessions.find(request.playerId);
    const WrappedPlayerVehicle* puppet = vehiclesManager->FindPuppet(request.playerId);
    EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    EngineVehicle* const workshop = found != tradeSessions.end() ? EngineVehicle::Find(found->second.tradeVehicleId) : nullptr;
    EngineTown* const town = found != tradeSessions.end() ? EngineTown::FindByName(found->second.townName) : nullptr;
    std::string reason;
    if (found == tradeSessions.end())
    {
        reason = "no exchange window open";
    }
    else if (found->second.kind != deal.windowKind)
    {
        reason = std::format("its window is a {}", KindName(found->second.kind));
    }
    else if (vehicle == nullptr || workshop == nullptr || town == nullptr || vehicle->GetId() != found->second.puppetObjectId)
    {
        reason = "its trucks or town are gone";
    }
    else if (inTown && !inTown(request.playerId, found->second.townName))
    {
        reason = "its truck is not in that town";
    }
    else if (!money)
    {
        reason = "its money is not known";
    }
    const auto refuse = [&](const std::string& why)
    {
        Log::Write("workshop: player {}'s {} ({}) refused: {}", request.playerId, KindName(deal.kind),
                   KindName(deal.windowKind), why);
        const std::string townName = found != tradeSessions.end() ? found->second.townName : std::string();
        EndTradeSession(request.playerId, true);
        if (!townName.empty())
        {
            storages.ResendTown(townName);  // its copy of the storages changed in its own game
        }
        return NetworkProtocol::TownDealResult{false, money.value_or(-1)};
    };
    if (!reason.empty())
    {
        return refuse(reason);
    }
    const TradeSession& trade = found->second;
    const bool truckTrade = trade.kind == Kind::Truck;
    // the window's own price, with the trucks as the moves left them
    const std::optional<std::int32_t> serverPrice = trade.window.GetPrice(*vehicle);
    if (!serverPrice)
    {
        return refuse("an object of it has no price here");
    }
    const std::int32_t price = *serverPrice;
    if (*money < price)
    {
        return refuse(std::format("it costs {}, the player has {}", price, *money));
    }
    const std::string townName = trade.townName;
    if (truckTrade)
    {
        const std::string prototypeName(EnginePrototype::GetName(workshop->GetPrototypeId()));
        if (!vehicles.ExchangeTruck(request.playerId, *town, *workshop, trade.window))
        {
            return refuse("the game's truck deal did not do it");
        }
        tradeSessions.erase(found);
        puppet = vehiclesManager->FindPuppet(request.playerId);
        VehicleAppearance appearance;
        if (puppet != nullptr && puppet->ReadAppearance(appearance) && deal.skin >= 0 && deal.skin != appearance.skin)
        {
            appearance.skin = deal.skin;  // the colour the window gave it
            puppet->ApplyAppearance(appearance, std::format("player {}'s puppet (truck)", request.playerId));
        }
        if (puppet != nullptr)
        {
            ServerVehiclesManager::ReadPuppetAppearance(*puppet, appearance);  // its guns' own saves too
        }
        serverSession.SetPlayerTruck(request.playerId, prototypeName, appearance);  // (shares its appearance)
    }
    else
    {
        // the window's deal: the trunk items sold are those its opening listed and still there
        if (!trade.window.Deal(*town, *vehicle))
        {
            return refuse("the game's exchange did not do it");
        }
        const std::int32_t boughtId = trade.storageObjectId;
        tradeSessions.erase(found);  // (its try-on truck is gone with the exchange)
        storages.RestockBought(*town, {boughtId});
        ServerVehiclesManager::SharePuppetAppearance(serverSession, request.playerId, *puppet);
    }
    // the truck and its trunk as the host's game made them: the client's follow them
    if (puppet != nullptr)
    {
        inventory.GiveServerTrunk(request.playerId, *puppet);
    }
    serverSession.SetPlayerMoney(request.playerId, *money - price);
    Log::Write("workshop: player {}'s {} ({}) in '{}' done by the game's deal for {} (its window: {}), money {} -> {}",
               request.playerId, KindName(deal.kind), KindName(deal.windowKind), townName, price, deal.price, *money,
               *money - price);
    return {true, *money - price, price};
}

void ServerTownDealsManager::EndTradeSession(PlayerId playerId, bool resend)
{
    if (const auto found = tradeSessions.find(playerId); found != tradeSessions.end())
    {
        const TradeSession trade = std::move(found->second);
        tradeSessions.erase(found);
        // as the window's cancel: each truck gets back what was moved off it (the moves undone, last first)
        const WrappedPlayerVehicle* const owner = vehiclesManager->FindPuppet(playerId);
        EngineVehicle* const vehicle = owner != nullptr && owner->IsValid() ? owner->GetEngineVehicle() : nullptr;
        EngineVehicle* const workshop = EngineVehicle::Find(trade.tradeVehicleId);
        unsigned notUndone = 0;
        const auto findServer = [this, playerId](std::int32_t objectId) { return inventory.FindServerObject(playerId, objectId); };
        for (auto move = trade.applied.rbegin(); move != trade.applied.rend(); ++move)
        {
            const NetworkProtocol::TradeWindowMove back{move->toSide,   move->toSlot,   move->prototypeId,
                                                        move->fromSide, move->fromSlot, move->objectId};
            std::int32_t serverObjectId = -1;
            if (vehicle == nullptr || workshop == nullptr || vehicle->GetId() != trade.puppetObjectId ||
                !ApplyTradeWindowMove(*vehicle, *workshop, back, findServer, serverObjectId))
            {
                ++notUndone;
            }
        }
        if (notUndone > 0)
        {
            Log::Write("workshop: player {}'s exchange window: {} of its {} move(s) cannot be undone here", playerId,
                       notUndone, trade.applied.size());
            resend = true;
        }
        if (trade.kind != NetworkProtocol::TownDealKind::Truck && EngineVehicle::Find(trade.tradeVehicleId) != nullptr &&
            !EngineVehicle::DeleteTradeVehicle(trade.tradeVehicleId))
        {
            Log::Write("workshop: player {}'s try-on truck {} cannot be given up", playerId, trade.tradeVehicleId);
        }
    }
    const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(playerId);
    if (resend && puppet != nullptr)
    {
        ServerVehiclesManager::SharePuppetAppearance(serverSession, playerId, *puppet);
        inventory.GiveServerTrunk(playerId, *puppet);
    }
}
