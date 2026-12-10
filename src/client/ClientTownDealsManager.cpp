// ClientTownDealsManager.cpp

#include "client/ClientTownDealsManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "data/VehiclePrototypes.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <cmath>
#include <cstdlib>
#include <format>
#include <map>
#include <ranges>
#include <set>
#include <string_view>

namespace
{
    constexpr float SmallestAmount = 0.01f;  // less: nothing gained (float noise)

    // a slot's condition before the deal (1 when not known)
    float ConditionIn(const WorkshopServiceListener::TruckState& state, const std::string& slotName)
    {
        const auto part = state.partCondition.find(slotName);
        return part != state.partCondition.end() ? part->second : 1.0f;
    }

    // a slot's prototype or object id (-1: an empty slot)
    std::int32_t PrototypeIn(const std::map<std::string, std::int32_t>& parts, const std::string& slotName)
    {
        const auto part = parts.find(slotName);
        return part != parts.end() ? part->second : -1;
    }
}

std::optional<ClientTownDealsManager::PendingDeal> ClientTownDealsManager::MakeDeal(const WorkshopServiceListener::Service& service,
                                                                        const std::string& townName)
{
    PendingDeal made;
    NetworkProtocol::TownDeal& deal = made.deal;
    deal.townName = townName;
    const WorkshopServiceListener::TruckState& before = service.before;
    const WorkshopServiceListener::TruckState& after = service.after;
    if (before.money >= 0 && after.money >= 0)
    {
        deal.price = before.money - after.money;
    }
    if (service.dragTrade >= 0)
    {
        const bool buys = service.dragTrade == EngineProtocolItemTrade_PlayerBuys;
        const std::int32_t prototypeId = service.itemPrototypeId;
        if (prototypeId < 0)
        {
            return std::nullopt;
        }
        // a gun dragged onto a slot of the truck or off one (the money moved)
        const WorkshopServiceListener::TruckState& withGun = buys ? after : before;
        const WorkshopServiceListener::TruckState& withoutGun = buys ? before : after;
        const bool paid = before.money >= 0 && after.money >= 0 && (buys ? deal.price > 0 : deal.price < 0);
        for (const auto& [slotName, partPrototypeId] : withGun.partPrototypes)
        {
            if (paid && partPrototypeId == prototypeId && PrototypeIn(withoutGun.partPrototypes, slotName) != prototypeId &&
                slotName.size() <= NetworkProtocol::MaximumSlotNameLength)
            {
                deal.kind = NetworkProtocol::TownDealKind::Gun;
                const float condition = buys ? 1.0f : std::max(ConditionIn(before, slotName), SmallestCondition);
                deal.amounts.push_back({slotName, -1, condition, buys ? -1 : prototypeId, buys ? prototypeId : -1});
                return made;
            }
        }
        // items into the trunk or out of it (the trunk has more or fewer of them)
        const std::int32_t change = AmountIn(after.trunk, prototypeId) - AmountIn(before.trunk, prototypeId);
        if (buys ? change <= 0 : change >= 0)
        {
            return std::nullopt;  // the game did not trade it (the money did not last, ...)
        }
        deal.kind = NetworkProtocol::TownDealKind::Item;
        const float condition = buys ? 1.0f : std::clamp(service.itemCondition, SmallestCondition, 1.0f);
        const auto count = std::min<std::size_t>(static_cast<std::size_t>(std::abs(change)),
                                                 NetworkProtocol::MaximumTownDealAmounts);
        for (std::size_t index = 0; index < count; ++index)
        {
            deal.amounts.push_back(
                {{}, static_cast<std::int32_t>(index), condition, buys ? -1 : prototypeId, buys ? prototypeId : -1});
        }
        return made;
    }
    switch (service.service)
    {
    case EngineProtocolWorkshopService_Repair:
        deal.kind = NetworkProtocol::TownDealKind::Repair;
        deal.wholeTruck = service.targetObjectId < 0;
        for (const auto& [slotName, health] : after.partHealth)
        {
            const auto was = before.partHealth.find(slotName);
            if (was != before.partHealth.end() && health - was->second >= SmallestAmount)
            {
                deal.amounts.push_back({slotName, -1, health - was->second});
            }
        }
        break;
    case EngineProtocolWorkshopService_Refuel:
        deal.kind = NetworkProtocol::TownDealKind::Refuel;
        deal.wholeTruck = service.targetObjectId < 0;
        if (before.fuel >= 0.0f && after.fuel - before.fuel >= SmallestAmount)
        {
            deal.amounts.push_back({{}, -1, after.fuel - before.fuel});
        }
        break;
    case EngineProtocolWorkshopService_Recharge:
        deal.kind = NetworkProtocol::TownDealKind::Recharge;
        deal.wholeTruck = service.targetObjectId < 0;
        for (std::size_t index = 0; index < after.weapons.size() && index < before.weapons.size(); ++index)
        {
            const std::int32_t charge =
                std::max(after.weapons[index].shellsInCharge - before.weapons[index].shellsInCharge, 0);
            const std::int32_t pool = std::max(after.weapons[index].shellsInPool - before.weapons[index].shellsInPool, 0);
            if (charge + pool > 0)
            {
                const auto weaponIndex = static_cast<std::int32_t>(index);
                deal.amounts.push_back({{}, weaponIndex, static_cast<float>(charge + pool)});
                made.shells.push_back({weaponIndex, charge, pool});
            }
        }
        break;
    case EngineProtocolWorkshopService_Skin:
        deal.kind = NetworkProtocol::TownDealKind::Skin;
        if (after.paidSkin >= 0 && after.paidSkin <= NetworkProtocol::MaximumSkin && after.paidSkin != before.paidSkin)
        {
            deal.skin = after.paidSkin;
            deal.amounts.push_back({{}, -1, 1.0f});
            made.previousSkin = before.paidSkin;
        }
        break;
    }
    if (deal.amounts.empty())
    {
        return std::nullopt;
    }
    return made;
}

// The truck as it would be without the deal (the money is the host's result).
void ClientTownDealsManager::Undo(const PendingDeal& pending, const std::function<void(float)>& takeBackHealing)
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    EngineVehicle* const vehicle = truck.GetEngineVehicle();
    if (vehicle == nullptr)
    {
        Log::Write("workshop: this truck cannot be read: its {} is not undone", KindName(pending.deal.kind));
        return;
    }
    switch (pending.deal.kind)
    {
    case NetworkProtocol::TownDealKind::Repair:
        for (const NetworkProtocol::TownDealAmount& amount : pending.deal.amounts)
        {
            if (amount.slotName == VehiclePrototypes::ChassisSlot)
            {
                takeBackHealing(amount.amount);  // its health follows the host's again
            }
            else if (const std::optional<EngineVehicle::PartHealth> part = vehicle->GetPartHealth(amount.slotName))
            {
                vehicle->SetPartHealth(amount.slotName, std::max(part->health - amount.amount, 0.0f));
            }
        }
        break;
    case NetworkProtocol::TownDealKind::Refuel:
        if (const std::optional<float> fuel = vehicle->GetFuel(); fuel && !pending.deal.amounts.empty())
        {
            vehicle->SetFuel(std::max(*fuel - pending.deal.amounts.front().amount, 0.0f));
        }
        break;
    case NetworkProtocol::TownDealKind::Recharge:
    {
        const std::vector<EngineGun*> weapons = truck.GetWeapons();
        for (const ShellsGiven& given : pending.shells)
        {
            if (given.weaponIndex >= 0 && static_cast<std::size_t>(given.weaponIndex) < weapons.size())
            {
                EngineGun* const gun = weapons[static_cast<std::size_t>(given.weaponIndex)];
                gun->SetShellsInCharge(std::max(gun->GetShellsInCharge() - given.charge, 0));
                gun->SetShellsInPool(std::max(gun->GetShellsInPool() - given.pool, 0));
            }
        }
        break;
    }
    case NetworkProtocol::TownDealKind::WindowDeal:
        // the truck it had (the host then gives its parts and trunk as the puppet has them; a
        // cabin's or basket's deal: those alone)
        if (pending.deal.windowKind == NetworkProtocol::TownDealKind::Truck && !UndoTruck(pending, truck))
        {
            Log::Write("workshop: the truck it had cannot be had again: {}", LuaScript::GetLastError());
        }
        break;
    case NetworkProtocol::TownDealKind::WindowOpen:
    case NetworkProtocol::TownDealKind::WindowMove:
    case NetworkProtocol::TownDealKind::WindowCancel:
    case NetworkProtocol::TownDealKind::Cabin:
    case NetworkProtocol::TownDealKind::Basket:
    case NetworkProtocol::TownDealKind::Truck:
        break;  // the host's copy of the window differs; its deal is refused then
    case NetworkProtocol::TownDealKind::Gun:
        for (const NetworkProtocol::TownDealAmount& amount : pending.deal.amounts)
        {
            const int present = vehicle->GetPartPrototypeId(amount.slotName);
            bool undone = false;
            if (amount.boughtPrototypeId >= 0)
            {
                // the bought gun goes again (one it took the place of stays where the game put it)
                undone = present == amount.boughtPrototypeId && truck.RemovePart(amount.slotName);
            }
            else if (present < 0)
            {
                // the sold one comes back, a new gun in the condition it was sold in
                const std::string_view name = EnginePrototype::GetName(amount.soldPrototypeId);
                undone = !name.empty() && truck.SetNewPart(amount.slotName, name);
                if (const std::optional<EngineVehicle::PartHealth> part = vehicle->GetPartHealth(amount.slotName);
                    undone && part)
                {
                    vehicle->SetPartHealth(amount.slotName, part->maximum * std::clamp(amount.amount, 0.0f, 1.0f));
                }
            }
            if (!undone)
            {
                Log::Write("workshop: this truck's gun in {} cannot be {} (there now: prototype {})", amount.slotName,
                           amount.boughtPrototypeId >= 0 ? "taken off again" : "put back", present);
            }
        }
        break;
    case NetworkProtocol::TownDealKind::Item:
        // a bought item leaves the trunk, a sold one comes back to it (a new one)
        if (const std::optional<ItemTrade> item = ReadItemTrade(pending.deal.amounts);
            !item || !InventoryManager::ChangeTrunk(
                         truck, item->prototypeId,
                         static_cast<std::int32_t>(pending.deal.amounts.size()) * (item->bought ? -1 : 1)))
        {
            Log::Write("workshop: this truck's {} of {} item(s) cannot be undone in its trunk", KindName(pending.deal.kind),
                       pending.deal.amounts.size());
        }
        break;
    case NetworkProtocol::TownDealKind::Skin:
        if (pending.previousSkin < 0 || !vehicle->SetWorkshopSkin(pending.previousSkin))
        {
            Log::Write("workshop: this truck's skin {} cannot be taken back (paid before: {})", pending.deal.skin,
                       pending.previousSkin);
        }
        break;
    }
    // a bought item or gun gone again: the shop page's truck window names it
    inventory.ShowTruckAgain();
}

bool ClientTownDealsManager::UndoTruck(const PendingDeal& pending, const WrappedPlayerVehicle& truck)
{
    Vector3 position;
    Quaternion rotation;
    if (pending.truckBefore.empty() || !truck.GetPosition(position) || !truck.GetRotation(rotation))
    {
        return false;
    }
    // the very truck it had (its parts, guns, affixes, health), as TakePlace makes the own truck
    LuaVehicle created;
    int objectId = -1;
    {
        // the own truck, not a world vehicle
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        // made again as the game loads a saved truck: its guns' own fields carry its gadgets' changes already, which a
        // plain load would put on them again
        objectId = EngineObject::LoadSavedXml(pending.truckBefore);
        created = objectId >= 0 ? LuaGame::GivePlayerVehicle(LuaGame::GetObjectById(objectId)) : LuaVehicle();
    }
    if (!created.IsValid())
    {
        if (objectId >= 0)
        {
            LuaGame::GetObjectById(objectId).Remove();
        }
        return false;
    }
    // the rotation first: the game puts a vehicle on the ground as it is turned
    created.SetRotation(rotation);
    created.SetPositionOnGround(position);
    std::string prototypeName;
    WrappedVehicle(created).GetPrototypeName(prototypeName);
    Log::Write("workshop: the truck '{}' is had again, as it was before the deal", prototypeName);
    return true;
}

void ClientTownDealsManager::UpdateRole(const std::function<void(float)>& takeBackHealing)
{
    for (const WorkshopServiceListener::Service& service : listener.TakeServices())
    {
        std::optional<PendingDeal> made = MakeDeal(service, towns.GetCurrentTown());
        if (!made)
        {
            continue;  // it gave nothing
        }
        // the host's objects whose copies it bought (the host takes those out of its storage)
        for (const std::int32_t objectId : FindBoughtObjects(service, made->deal))
        {
            if (const std::optional<std::int32_t> serverObjectId = storages.FindServerObjectId(objectId);
                serverObjectId && made->deal.storageObjectIds.size() < NetworkProtocol::MaximumDealStorageObjects)
            {
                made->deal.storageObjectIds.push_back(*serverObjectId);
            }
        }
        // a trade with the trunk: its own objects that left it (sold) or came into it (bought), the very ones (items
        // of one prototype differ: their affixes, their condition), each sold one's amount its condition; the host
        // finds its objects that are these
        if (made->deal.kind == NetworkProtocol::TownDealKind::Item)
        {
            const bool sells = service.dragTrade == EngineProtocolItemTrade_PlayerSells;
            const auto& from = sells ? service.before.trunkObjects : service.after.trunkObjects;
            const auto& to = sells ? service.after.trunkObjects : service.before.trunkObjects;
            std::vector<std::int32_t>& named = sells ? made->deal.soldObjectIds : made->deal.boughtObjectIds;
            for (const auto& [objectId, object] : from)
            {
                if (object.prototypeId != service.itemPrototypeId || to.contains(objectId) ||
                    named.size() >= made->deal.amounts.size())
                {
                    continue;
                }
                if (sells)
                {
                    made->deal.amounts[named.size()].amount = std::clamp(object.condition, SmallestCondition, 1.0f);
                }
                named.push_back(objectId);
            }
        }
        const NetworkProtocol::TownDeal& deal = made->deal;
        if (deal.townName.empty())
        {
            Log::Write("workshop: this truck's {} is undone: the host does not know it in a town", KindName(deal.kind));
            Undo(*made, takeBackHealing);
            continue;
        }
        // a skin is bought only when this game and the host's both have it and extra-skins allows it
        if (deal.kind == NetworkProtocol::TownDealKind::Skin && !WrappedVehicle::CanBuySkin(deal.skin))
        {
            Log::Write("workshop: this truck's skin {} is undone: not one this game may buy (extra-skins, its {} skins)",
                       deal.skin, EngineVehicle::GetSkinCount());
            Undo(*made, takeBackHealing);
            continue;
        }
        if (deal.amounts.size() > NetworkProtocol::MaximumTownDealAmounts || !clientSession.RequestTownDeal(deal))
        {
            Log::Write("workshop: this truck's {} in '{}' is undone: it cannot go to the host ({} amounts)",
                       KindName(deal.kind), deal.townName, deal.amounts.size());
            Undo(*made, takeBackHealing);
            continue;
        }
        ++sentCount;
        Log::Write("workshop: this truck's {} in '{}' ({} amount(s), {} money here); the host checks it",
                   KindName(deal.kind), deal.townName, deal.amounts.size(), deal.price);
        pending.push_back(std::move(*made));
    }
    // an undone deal removes what a dragged cell may name: the results wait for the drag's end
    const std::vector<NetworkProtocol::TownDealResult> results =
        EngineGame::IsDraggingItem() ? std::vector<NetworkProtocol::TownDealResult>() : clientSession.TakeTownDealResults();
    for (const NetworkProtocol::TownDealResult& result : results)
    {
        if (pending.empty())
        {
            Log::Write("workshop: a deal's result came, none waits for it");
            continue;
        }
        const PendingDeal deal = std::move(pending.front());
        pending.pop_front();
        if (!result.accepted)
        {
            Undo(deal, takeBackHealing);
            if (syncInspector)
            {
                syncInspector->ReportDesync(DesyncReport::ServerRefused(
                    std::format("this truck's {} in '{}', which this game did for {}", KindName(deal.deal.kind),
                                deal.deal.townName, deal.deal.price)));
            }
        }
        if (syncInspector && result.accepted && result.price && *result.price != deal.deal.price)
        {
            syncInspector->ReportDesync(DesyncReport::TownDealPriceDiffers(KindName(deal.deal.kind), deal.deal.townName,
                                                                           *result.price, deal.deal.price));
        }
        if (result.accepted && pending.empty())
        {
            inventory.CompareTrunkCount(result.trunkCount,
                                         std::format("this truck's {} in '{}'", KindName(deal.deal.kind), deal.deal.townName));
        }
        Log::Write("workshop: the host {} this truck's {} in '{}'; money {}", result.accepted ? "did" : "refused",
                   KindName(deal.deal.kind), deal.deal.townName, result.money);
        if (result.money < 0)
        {
            continue;
        }
        // what the deals still waiting took in this game stays taken until their results come
        std::int32_t money = result.money;
        for (const PendingDeal& waiting : pending)
        {
            money -= std::max(waiting.deal.price, 0);
        }
        money = std::max(money, 0);
        int ownMoney = -1;
        if (!LuaGame::GetPlayerMoney(ownMoney) || ownMoney != money)
        {
            // a refused deal's money comes back by this, and that refusal was reported itself
            if (syncInspector && result.accepted && ownMoney >= 0)
            {
                syncInspector->ReportDesync(DesyncReport::MoneyDiffers(money, ownMoney));
            }
            LuaGame::SetPlayerMoney(money);
        }
    }
    // the trunk is the host's to change while the truck trades (its reports would race the deals)
    inventory.SetInTown(!towns.GetCurrentTown().empty() || !pending.empty());
    if (!clientSession.HasPendingTownDeals())
    {
        shops.ApplyHeld();
    }
}

std::vector<std::int32_t> ClientTownDealsManager::FindBoughtObjects(const WorkshopServiceListener::Service& service,
                                                              const NetworkProtocol::TownDeal& deal)
{
    using Kind = NetworkProtocol::TownDealKind;
    std::vector<std::int32_t> objectIds;
    if ((deal.kind == Kind::Gun || deal.kind == Kind::Item) && service.dragTrade == EngineProtocolItemTrade_PlayerBuys &&
        service.targetObjectId >= 0)
    {
        objectIds.push_back(service.targetObjectId);
    }
    return objectIds;
}

// client: each step goes at once (its moves in as few TradeWindowMoves as hold them); the deal
// keeps what an undo of a truck's needs.
void ClientTownDealsManager::SendTradeWindowStep(WorkshopServiceListener::TradeWindowStep step)
{
    using Kind = NetworkProtocol::TownDealKind;
    if (step.stage == EngineProtocolTradeWindowStage_Opened || step.stage == EngineProtocolTradeWindowStage_Closing)
    {
        storages.SetTradedObject(step.stage == EngineProtocolTradeWindowStage_Opened ? step.tradeObjectId : -1);
        inventory.SetTradeWindowOpen(step.stage == EngineProtocolTradeWindowStage_Opened);
    }
    if (!started || !session.IsStarted())
    {
        return;
    }
    const Kind windowKind = step.kind == EngineProtocolWorkshopTradeKind_Cabin    ? Kind::Cabin
                            : step.kind == EngineProtocolWorkshopTradeKind_Basket ? Kind::Basket
                                                                                  : Kind::Truck;
    std::vector<PendingDeal> steps;
    switch (step.stage)
    {
    case EngineProtocolTradeWindowStage_Opened:
    {
        PendingDeal& open = steps.emplace_back();
        open.deal.kind = Kind::WindowOpen;
        open.deal.windowKind = windowKind;
        open.deal.townName = towns.GetCurrentTown();
        open.deal.windowPrototypeId = step.tradePrototypeId;
        // the host's object this game's is a copy of (not known: the host finds one of its prototype)
        if (const std::optional<std::int32_t> serverObjectId = storages.FindServerObjectId(step.tradeObjectId))
        {
            open.deal.storageObjectIds.push_back(*serverObjectId);
        }
        if (open.deal.townName.empty())
        {
            Log::Write("workshop: the exchange window opened outside a town the host knows; its deal will be refused");
            return;
        }
        break;
    }
    case EngineProtocolTradeWindowStage_Changed:
        for (std::size_t first = 0; first < step.moves.size(); first += NetworkProtocol::MaximumTradeWindowMoves)
        {
            PendingDeal& move = steps.emplace_back();
            move.deal.kind = Kind::WindowMove;
            const std::size_t last = std::min(first + NetworkProtocol::MaximumTradeWindowMoves, step.moves.size());
            move.deal.moves.assign(step.moves.begin() + static_cast<std::ptrdiff_t>(first),
                                   step.moves.begin() + static_cast<std::ptrdiff_t>(last));
        }
        break;
    case EngineProtocolTradeWindowStage_Closing:
    {
        PendingDeal& close = steps.emplace_back();
        close.deal.kind = step.dealt ? Kind::WindowDeal : Kind::WindowCancel;
        if (step.dealt)
        {
            close.deal.windowKind = windowKind;
            close.deal.price = step.price;
            close.deal.skin = windowKind == Kind::Truck && step.skin >= 0 && step.skin <= NetworkProtocol::MaximumSkin
                                  ? step.skin
                                  : -1;
            if (step.before)
            {
                close.truckBefore = step.before->serializedTruck;
            }
        }
        break;
    }
    default:
        return;
    }
    for (PendingDeal& made : steps)
    {
        if (!clientSession.RequestTownDeal(made.deal))
        {
            Log::Write("workshop: this truck's {} cannot go to the host (too many wait)", KindName(made.deal.kind));
            if (made.deal.kind == Kind::WindowDeal)
            {
                Undo(made, [](float) {});
            }
            return;
        }
        ++sentCount;
        std::string moves;
        for (const NetworkProtocol::TradeWindowMove& move : made.deal.moves)
        {
            const auto side = [](NetworkProtocol::TradeWindowSide windowSide)
            { return windowSide == NetworkProtocol::TradeWindowSide::Player ? "own" : "workshop's"; };
            moves += std::format("; {} from {} '{}' to {} '{}'", EnginePrototype::GetName(move.prototypeId),
                                 side(move.fromSide), move.fromSlot, side(move.toSide), move.toSlot);
        }
        Log::Write("workshop: this truck's {} ({} move(s), {} money here{}); the host does it", KindName(made.deal.kind),
                   made.deal.moves.size(), made.deal.price, moves);
        pending.push_back(std::move(made));
    }
}
