// WorkshopServiceListener.cpp

#include "listeners/WorkshopServiceListener.h"

#include "data/VehiclePrototypes.h"
#include "multiplayer/InventoryManager.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EngineRepository.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <set>

std::optional<WorkshopServiceListener::TruckState> WorkshopServiceListener::Read(const WrappedPlayerVehicle& truck)
{
    EngineVehicle* const vehicle = truck.GetEngineVehicle();
    if (vehicle == nullptr)
    {
        return std::nullopt;
    }
    TruckState state;
    int money = 0;
    if (LuaGame::GetPlayerMoney(money))
    {
        state.money = money;
    }
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        if (const std::optional<EngineVehicle::PartHealth> part = vehicle->GetPartHealth(slotName))
        {
            state.partHealth[slotName] = part->health;
            state.partCondition[slotName] =
                part->maximum > 0.0f ? std::clamp(part->health / part->maximum, 0.0f, 1.0f) : 1.0f;
        }
    }
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        if (const EngineObject* const part = vehicle->GetPart(slotName))
        {
            state.partPrototypes[slotName] = part->GetPrototypeId();
            state.partObjectIds[slotName] = part->GetId();
        }
    }
    truck.GetPrototypeName(state.vehiclePrototype);
    state.vehiclePrototypeId = vehicle->GetPrototypeId();
    state.vehicleObjectId = vehicle->GetId();
    if (const std::optional<std::vector<NetworkProtocol::InventoryItem>> trunk = InventoryManager::Read(vehicle))
    {
        for (const NetworkProtocol::InventoryItem& item : *trunk)
        {
            state.trunk[item.prototypeId] += item.amount;
        }
    }
    if (const EngineRepository* const cargo = vehicle->GetCargoRepository())
    {
        for (const EngineRepositoryItem& item : cargo->GetItems())
        {
            if (const EngineObject* const object =
                    item.kind == EngineRepositoryItem::Kind::Object ? EngineObject::Find(item.objectId) : nullptr)
            {
                state.trunkObjects[item.objectId] = {object->GetPrototypeId(), object->GetItemCondition()};
            }
        }
    }
    state.fuel = vehicle->GetFuel().value_or(-1.0f);
    for (const EngineGun* const gun : truck.GetWeapons())
    {
        state.weapons.push_back({gun->GetShellsInCharge(), gun->GetShellsInPool()});
    }
    return state;
}

void WorkshopServiceListener::OnWorkshopService(const WorkshopServiceEvent& event)
{
    Service service;
    service.service = event.service;
    service.targetObjectId = event.targetObjectId;
    service.before.paidSkin = event.skin;
    Note(service, event.stage, event.vehicleObjectId);
}

// The deal's own exchange changes the window's trucks: no moves of the player (the window's
// Closing tells the deal).
void WorkshopServiceListener::OnWorkshopTrade(const WorkshopTradeEvent& event)
{
    dealing = event.stage == EngineProtocolWorkshopServiceStage_Before;
    dealBefore.reset();
    if (dealing && event.vehicleObjectId >= 0 && event.vehicleObjectId == EngineGame::GetOwnPlayerVehicleId())
    {
        const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
        dealBefore = Read(truck);
        if (const EngineVehicle* const vehicle = dealBefore ? truck.GetEngineVehicle() : nullptr)
        {
            dealBefore->serializedTruck = vehicle->SaveXml().value_or(std::string());
        }
    }
}

std::optional<WorkshopServiceListener::WindowTruck> WorkshopServiceListener::ReadWindowTruck(std::int32_t vehicleObjectId)
{
    const EngineVehicle* const vehicle = EngineVehicle::Find(vehicleObjectId);
    if (vehicle == nullptr || !InventoryManager::Read(vehicle))
    {
        return std::nullopt;
    }
    WindowTruck truck;
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        const EngineObject* const part =
            std::ranges::find(VehiclePrototypes::BodySlotNames, slotName) == VehiclePrototypes::BodySlotNames.end()
                ? vehicle->GetPart(slotName)
                : nullptr;
        if (part != nullptr)
        {
            truck.slots[slotName] = {part->GetId(), part->GetPrototypeId()};
        }
    }
    for (const auto& [objectId, prototypeId] : InventoryManager::ReadTrunkObjects(vehicle))
    {
        truck.trunk[objectId] = prototypeId;
    }
    return truck;
}

std::vector<NetworkProtocol::TradeWindowMove> WorkshopServiceListener::FindMoves(const WindowTrucks& from,
                                                                                const WindowTrucks& to,
                                                                                unsigned& unexplained)
{
    using Side = NetworkProtocol::TradeWindowSide;
    struct Place
    {
        std::size_t side = 0;
        std::string slotName;  // empty: the trunk
        std::int32_t prototypeId = -1;
    };
    const auto places = [](const WindowTrucks& trucks)
    {
        std::map<std::int32_t, Place> placed;  // object -> where it is
        for (std::size_t side = 0; side < trucks.size(); ++side)
        {
            for (const auto& [slotName, part] : trucks[side].slots)
            {
                placed[part.first] = {side, slotName, part.second};
            }
            for (const auto& [objectId, prototypeId] : trucks[side].trunk)
            {
                placed[objectId] = {side, {}, prototypeId};
            }
        }
        return placed;
    };
    const std::map<std::int32_t, Place> before = places(from);
    const std::map<std::int32_t, Place> after = places(to);
    std::vector<NetworkProtocol::TradeWindowMove> intoTrunks;
    std::vector<NetworkProtocol::TradeWindowMove> betweenSlots;
    std::vector<NetworkProtocol::TradeWindowMove> ontoSlots;
    std::vector<NetworkProtocol::TradeWindowMove> betweenTrunks;
    for (const auto& [objectId, now] : after)
    {
        const auto was = before.find(objectId);
        if (was == before.end())
        {
            ++unexplained;
            continue;
        }
        if (was->second.side == now.side && was->second.slotName == now.slotName)
        {
            continue;
        }
        const NetworkProtocol::TradeWindowMove move{static_cast<Side>(was->second.side), was->second.slotName,
                                                    now.prototypeId, static_cast<Side>(now.side), now.slotName, objectId};
        if (!was->second.slotName.empty())
        {
            (now.slotName.empty() ? intoTrunks : betweenSlots).push_back(move);
        }
        else
        {
            (now.slotName.empty() ? betweenTrunks : ontoSlots).push_back(move);
        }
    }
    for (const auto& [objectId, was] : before)
    {
        if (!after.contains(objectId))
        {
            ++unexplained;
        }
    }
    std::vector<NetworkProtocol::TradeWindowMove> moves = std::move(intoTrunks);
    moves.insert(moves.end(), betweenSlots.begin(), betweenSlots.end());
    moves.insert(moves.end(), ontoSlots.begin(), ontoSlots.end());
    moves.insert(moves.end(), betweenTrunks.begin(), betweenTrunks.end());
    return moves;
}

// Only the own truck's window; a window opened before (the handler came later) is not told.
void WorkshopServiceListener::OnTradeWindow(const TradeWindowEvent& event)
{
    if (event.stage == EngineProtocolTradeWindowStage_Opened)
    {
        Log::Write("workshop: the exchange window opened (kind {}, truck {}, the workshop's truck {}; own truck {})",
                   static_cast<int>(event.kind), event.vehicleObjectId, event.tradeVehicleObjectId,
                   EngineGame::GetOwnPlayerVehicleId());
    }
    if (!tradeWindowHandler || event.vehicleObjectId < 0 || event.vehicleObjectId != EngineGame::GetOwnPlayerVehicleId())
    {
        if (event.stage == EngineProtocolTradeWindowStage_Opened)
        {
            Log::Write("workshop: the exchange window is not the own truck's{}; the host is not told",
                       tradeWindowHandler ? "" : " (no handler)");
        }
        windowTrucks.reset();
        return;
    }
    TradeWindowStep step;
    step.stage = event.stage;
    step.kind = event.kind;
    switch (event.stage)
    {
    case EngineProtocolTradeWindowStage_Opened:
    {
        const EngineVehicle* const trade = EngineVehicle::Find(event.tradeVehicleObjectId);
        const std::string bodySlot(event.kind == EngineProtocolWorkshopTradeKind_Cabin ? VehiclePrototypes::CabinSlot
                                                                                       : VehiclePrototypes::BasketSlot);
        const EngineObject* const object = trade == nullptr                                   ? nullptr
                                           : event.kind == EngineProtocolWorkshopTradeKind_Vehicle ? trade
                                                                                                : trade->GetPart(bodySlot);
        std::optional<WindowTruck> player = ReadWindowTruck(event.vehicleObjectId);
        std::optional<WindowTruck> workshop = ReadWindowTruck(event.tradeVehicleObjectId);
        windowTrucks.reset();
        if (object == nullptr || !player || !workshop)
        {
            Log::Write("workshop: the exchange window's trucks ({}, {}) cannot be read; the host is not told",
                       event.vehicleObjectId, event.tradeVehicleObjectId);
            return;
        }
        windowTrucks = WindowTrucks{std::move(*player), std::move(*workshop)};
        step.tradeObjectId = object->GetId();
        step.tradePrototypeId = object->GetPrototypeId();
        break;
    }
    case EngineProtocolTradeWindowStage_Changed:
    {
        std::optional<WindowTruck> player = ReadWindowTruck(event.vehicleObjectId);
        std::optional<WindowTruck> workshop = ReadWindowTruck(event.tradeVehicleObjectId);
        if (!windowTrucks || dealing || !player || !workshop)
        {
            return;
        }
        WindowTrucks now{std::move(*player), std::move(*workshop)};
        unsigned unexplained = 0;
        step.moves = FindMoves(*windowTrucks, now, unexplained);
        windowTrucks = std::move(now);
        if (unexplained > 0)
        {
            Log::Write("workshop: {} change(s) of the exchange window's trucks are no move between them", unexplained);
        }
        if (step.moves.empty())
        {
            return;
        }
        break;
    }
    case EngineProtocolTradeWindowStage_Closing:
        if (!std::exchange(windowTrucks, std::nullopt))
        {
            return;
        }
        step.dealt = event.dealt != 0;
        if (step.dealt)
        {
            step.price = event.playerPrice >= 0 && event.workshopPrice >= 0 ? event.workshopPrice - event.playerPrice : -1;
            step.before = dealBefore;
            VehicleAppearance appearance;
            if (event.kind == EngineProtocolWorkshopTradeKind_Vehicle && WrappedPlayerVehicle::Find().ReadAppearance(appearance))
            {
                step.skin = appearance.skin;  // the bought truck is the player's now
            }
        }
        break;
    default:
        return;
    }
    tradeWindowHandler(std::move(step));
}

// only what goes into or out of a shop's window: the other drags trade nothing
void WorkshopServiceListener::OnItemDragged(const ItemDraggedEvent& event)
{
    if (event.trade == EngineProtocolItemTrade_None)
    {
        return;
    }
    Service service;
    service.targetObjectId = event.itemObjectId;
    service.dragTrade = event.trade;
    service.itemPrototypeId = event.prototypeId;
    service.itemCondition = event.condition;
    Note(service, event.stage, EngineGame::GetOwnPlayerVehicleId());
}

// Before: the truck now; After: the same service done, the truck now
void WorkshopServiceListener::Note(const Service& service, EngineProtocolWorkshopServiceStage stage,
                                   std::int32_t vehicleObjectId)
{
    if (vehicleObjectId < 0 || vehicleObjectId != EngineGame::GetOwnPlayerVehicleId())
    {
        started.reset();
        return;
    }
    std::optional<TruckState> state = Read(WrappedPlayerVehicle::Find());
    if (!state)
    {
        started.reset();
        return;
    }
    state->paidSkin = service.before.paidSkin;
    if (stage == EngineProtocolWorkshopServiceStage_Before)
    {
        started = service;
        started->before = std::move(*state);
    }
    else if (started && started->service == service.service && started->targetObjectId == service.targetObjectId &&
             started->dragTrade == service.dragTrade)
    {
        started->after = std::move(*state);
        services.push_back(std::move(*started));
        started.reset();
    }
}
