// WorkshopServiceListener.h
//
// A town workshop's services to this player's own truck (WorkshopServiceEvent: a repair, fuel,
// ammunition or a skin the player pays for; ItemDraggedEvent: an item dragged between the town
// shop's window and the player's, or a ware bought from the shop's list), for
// TownDealsManager: the truck and the money as they were just before and just after each one
// (read in the event: the game does it in between), noted for the next tick.
// The exchange window (TradeWindowEvent: a cabin, basket or truck for the player's truck) is told
// step by step as it happens (TradeWindowHandler): its opening, each change of its two trucks as
// the moves that made it (a gun or gadget from a slot onto a slot or into a trunk, items between
// the trunks), its deal (WorkshopTradeEvent brackets it: the deal's own exchange is no move) or
// its cancel.

#pragma once

#include "listeners/EngineListener.h"
#include "network/VehicleAppearance.h"
#include "network/VehicleSnapshot.h"

#include "network/NetworkProtocol.h"

#include <array>
#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class WrappedPlayerVehicle;

class WorkshopServiceListener : public EngineListener
{
public:
    // What a workshop's service changes.
    struct TruckState
    {
        std::int32_t money = -1;                  // -1: not known
        std::map<std::string, float> partHealth;  // by slot (VehiclePrototypes::ChassisSlot: the truck's own health)
        std::map<std::string, float> partCondition;  // by slot: health / maximum (0 .. 1)
        float fuel = -1.0f;                       // -1: not known
        std::vector<WeaponAmmunition> weapons;    // WrappedVehicle::GetWeapons order
        std::int32_t paidSkin = -1;               // Skin: the skin window's paid skin (-1: none)
        std::map<std::string, std::int32_t> partPrototypes;  // by slot, the parts there are
        std::map<std::string, std::int32_t> partObjectIds;   // ... and their objects (a trade swaps them)
        std::int32_t vehicleObjectId = -1;        // the truck itself (a truck trade gives another)
        std::string vehiclePrototype;             // the truck's own prototype (empty: not known)
        std::int32_t vehiclePrototypeId = -1;     // ... its id (-1: not known)
        std::map<std::int32_t, std::int32_t> trunk;  // prototype id -> amount (empty: none, or not known)
        struct TrunkObject
        {
            std::int32_t prototypeId = -1;
            float condition = 1.0f;  // its health share (0 .. 1)
        };
        std::map<std::int32_t, TrunkObject> trunkObjects;  // the trunk's item objects, by object id
        std::string serializedTruck;              // a trade's: the truck as it was, serialized (what an undo puts back)
    };

    struct Service
    {
        EngineProtocolWorkshopService service = EngineProtocolWorkshopService_Repair;
        int targetObjectId = -1;  // a list's item: the part or gun; -1: the whole truck
        int dragTrade = -1;       // an item dragged into or out of a shop's window (EngineProtocolItemTrade:
                                  // targetObjectId the item), else -1
        std::int32_t itemPrototypeId = -1;  // the dragged item's prototype (-1: not known)
        float itemCondition = 1.0f;         // ... its health share (0 .. 1)
        TruckState before;
        TruckState after;
    };

    // The exchange window's two trucks as a step of it leaves them: the guns and gadgets on their
    // slots (not the body parts) and their trunks' item objects.
    struct WindowTruck
    {
        std::map<std::string, std::pair<std::int32_t, std::int32_t>> slots;  // slot -> its object, its prototype
        std::map<std::int32_t, std::int32_t> trunk;                           // object -> prototype
    };
    using WindowTrucks = std::array<WindowTruck, 2>;  // by NetworkProtocol::TradeWindowSide

    // One step of the exchange window of the player's truck.
    struct TradeWindowStep
    {
        EngineProtocolTradeWindowStage stage = EngineProtocolTradeWindowStage_Opened;
        EngineProtocolWorkshopTradeKind kind = EngineProtocolWorkshopTradeKind_Cabin;
        std::int32_t tradeObjectId = -1;     // Opened: the part (cabin, basket) or truck for sale
        std::int32_t tradePrototypeId = -1;  // ... its prototype
        std::vector<NetworkProtocol::TradeWindowMove> moves;  // Changed: what moved since the last step
        bool dealt = false;                  // Closing: after the deal (else the cancel)
        std::int32_t price = -1;             // ... what the deal cost (below 0: the player got money)
        std::int32_t skin = -1;              // ... a truck's: the bought truck's skin
        std::optional<TruckState> before;    // ... the own truck just before the deal
    };
    using TradeWindowHandler = std::function<void(TradeWindowStep step)>;

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start()
    {
        return RegisterListener<&WorkshopServiceListener::OnWorkshopService>() &&
               RegisterListener<&WorkshopServiceListener::OnWorkshopTrade>() &&
               RegisterListener<&WorkshopServiceListener::OnItemDragged>() &&
               RegisterListener<&WorkshopServiceListener::OnTradeWindow>();
    }

    // Gets each step of the exchange window as it happens (game thread).
    void SetTradeWindowHandler(TradeWindowHandler handler) { tradeWindowHandler = std::move(handler); }

    // The services done since the last call, in their order.
    std::vector<Service> TakeServices() { return std::exchange(services, {}); }

    void ForgetAll()
    {
        services.clear();
        started.reset();
        windowTrucks.reset();
        dealing = false;
        dealBefore.reset();
    }

    // The own truck now (also what an undo writes back to).
    static std::optional<TruckState> Read(const WrappedPlayerVehicle& truck);

    // The moves that lead from one state of the window's trucks to the next: each object that is
    // elsewhere (the window moves the very objects), in an order the other game can repeat: slots
    // freed first, the trunks' items last; an object gone or new is left out (unexplained: how many).
    static std::vector<NetworkProtocol::TradeWindowMove> FindMoves(const WindowTrucks& from, const WindowTrucks& to,
                                                                   unsigned& unexplained);

private:
    void OnWorkshopService(const WorkshopServiceEvent& event);
    void OnWorkshopTrade(const WorkshopTradeEvent& event);
    void OnItemDragged(const ItemDraggedEvent& event);
    void OnTradeWindow(const TradeWindowEvent& event);
    static std::optional<WindowTruck> ReadWindowTruck(std::int32_t vehicleObjectId);
    void Note(const Service& service, EngineProtocolWorkshopServiceStage stage, std::int32_t vehicleObjectId);

    std::optional<Service> started;  // game thread: its Before came
    std::vector<Service> services;   // game thread
    TradeWindowHandler tradeWindowHandler;
    std::optional<WindowTrucks> windowTrucks;  // the open window's trucks as the last step left them
    bool dealing = false;                      // between the deal's Before and After
    std::optional<TruckState> dealBefore;      // ... the own truck at its Before
};
