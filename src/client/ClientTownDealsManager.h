// ClientTownDealsManager.h
//
// A client's part of its town deals (TownDealsManager): a workshop's service to its truck
// (WorkshopServiceListener: a repair, fuel, ammunition or a skin, a gun or an item dragged into or
// out of the shop's window, a ware bought from its list; with the truck, its trunk and the money
// just before and after it) becomes a TownDeal - how much health of which part, fuel, shells of
// which gun, which skin, which gun or how many of which item it got or gave, and in which town
// (TownsManager's) - sent at once; the exchange window (a cabin, basket or truck for the player's
// truck) goes step by step as it happens: its opening, each move between its two trucks, its cancel
// or its deal (what the client's game paid). While any waits, the money is not reported (the server
// decides it), and from the town's entry until the last result its inventory windows are the town's
// (InventoryManager::SetInTown; the trunk is the server's anyway). The result: the money the server
// gives (LuaGame::SetPlayerMoney; less what deals still waiting cost here); refused, the deal is
// undone: the parts lose that health (the truck's own health is the server's anyway: its healing is
// taken back), the fuel and the shells go again, the skin window gets the skin paid before
// (EngineVehicle::SetWorkshopSkin), a truck traded comes back (the server then gives the truck's
// parts and trunk as its puppet has them), a bought item leaves the trunk and a sold one comes back
// to it.

#pragma once

#include "client/ClientInventoryManager.h"
#include "client/ClientSession.h"
#include "client/ClientTownShopsManager.h"
#include "client/ClientTownStoragesManager.h"
#include "client/ClientTownsManager.h"
#include "multiplayer/TownDealsManager.h"

#include <deque>
#include <optional>
#include <string>
#include <vector>

class WrappedPlayerVehicle;

class ClientTownDealsManager final : public TownDealsManager
{
public:
    ClientTownDealsManager(ClientSession& session, ClientInventoryManager& inventory, ClientTownStoragesManager& storages,
                           const ClientTownsManager& towns, ClientTownShopsManager& shops)
        : TownDealsManager(session), clientSession(session), inventory(inventory), storages(storages), towns(towns),
          shops(shops)
    {
    }

    void ForgetAll() override
    {
        TownDealsManager::ForgetAll();
        pending.clear();
    }

private:
    // a weapon's shells a recharge gave (what an undo takes again)
    struct ShellsGiven
    {
        std::int32_t weaponIndex = -1;
        std::int32_t charge = 0;
        std::int32_t pool = 0;
    };

    // a deal or window step sent, its result not come yet
    struct PendingDeal
    {
        NetworkProtocol::TownDeal deal;
        std::vector<ShellsGiven> shells;
        std::int32_t previousSkin = -1;  // Skin: the paid one before (what an undo puts back)
        std::string truckBefore;  // a truck's WindowDeal: the truck it had, serialized (what an undo puts back)
    };

    // its UpdateRole applies the shops' articles once no trade waits for its answer
    void StartRole() override { shops.HoldForTrades(); }
    void UpdateRole(const std::function<void(float)>& takeBackHealing) override;
    void OnTradeWindowStep(WorkshopServiceListener::TradeWindowStep step) override { SendTradeWindowStep(std::move(step)); }
    // a step of its exchange window, sent at once
    void SendTradeWindowStep(WorkshopServiceListener::TradeWindowStep step);
    // What the service gave the truck (nothing: it gave nothing, e.g. too little money).
    static std::optional<PendingDeal> MakeDeal(const WorkshopServiceListener::Service& service,
                                               const std::string& townName);
    // The objects the service bought from the town's storages (a truck, a cabin or basket, a gun
    // or item dragged out of the shop): their ids in this game.
    static std::vector<std::int32_t> FindBoughtObjects(const WorkshopServiceListener::Service& service,
                                                       const NetworkProtocol::TownDeal& deal);
    void Undo(const PendingDeal& pending, const std::function<void(float)>& takeBackHealing);
    // Truck: the truck it had again, in this one's place; false when it cannot be made.
    static bool UndoTruck(const PendingDeal& pending, const WrappedPlayerVehicle& truck);

    ClientSession& clientSession;
    ClientInventoryManager& inventory;  // its trunk (the town's trade, the counts)
    ClientTownStoragesManager& storages;  // the server's objects its storages' copies are
    const ClientTownsManager& towns;  // the town its own truck is in
    ClientTownShopsManager& shops;  // the server's articles wait while a trade waits for its answer
    std::deque<PendingDeal> pending;  // in the order sent (the results come in it)
};
