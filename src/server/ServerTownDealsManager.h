// ServerTownDealsManager.h
//
// The server's part of the clients' town deals (TownDealsManager):
//  - a repair, refuel or recharge is the town's workshop's own, done on the client's puppet
//    with the client's money (ServePuppet). Any other deal is priced by its own shop and workshop
//    of that town for the client's puppet (EngineTown::GetServicePrice / GetItemPrice; a gun or
//    item that is there - sold from the puppet, bought from the storage - by itself as the town's
//    trade window prices it, EngineTown::GetObjectPrice; an item sold must be in the puppet's
//    trunk, a ware bought in the shop's stock) and checked against the player's money as the
//    server keeps it (CheckTownDeal); a truck, cabin, basket, gun or item bought must lie in the
//    town's storage (TownStoragesManager: the client names the server's objects it bought copies
//    of). The game's own code then moves the objects themselves: a gun the shop and slot windows'
//    drag (TradeSlotPart), items the shop window's trade (TradeItems: a sold item leaves the trunk
//    for the town's stock or storage, a bought ware is made into the trunk and leaves the stock, a
//    bought storage item moves into the trunk); done, the money is the server's record (session
//    SetPlayerMoney), the puppet's truck health takes that much of the client's healing
//    (ServerVehiclesManager::ApproveHealing: unpaid healing is not added), its parts the repair, and the
//    client's trunk follows the puppet's. Refused items: the client gets the town's stock again
//    (TownShopsManager::ResendTown). Fuel and shells bought go to the puppet (the server counts
//    them; the client's truck follows its puppet's, see VehiclesManager).
//  - the exchange window: the server keeps a copy of each client's (TradeSession): its opening
//    puts the town's part on a try-on truck of the puppet's kind as the window does
//    (EngineVehicle::MakeTradeVehicle; a truck for sale is the town's own), each move moves the
//    same gun, gadget or items between the puppet and that truck (the slot windows' own moves), the
//    cancel gives the try-on truck up as the window does; a stand-in of the window opened with the
//    copy (EngineTradeWindow) lists the trucks as the window's opening does, and the deal is priced
//    by its own sums and done by the game's own deal with it (its opening list gives the trunk
//    items sold; ServerVehiclesManager::ExchangeTruck for a truck).
// Every deal and step is done as it arrives (the session's TownDealHandler), in the client's order.

#pragma once

#include "multiplayer/TownDealsManager.h"
#include "objects/EngineTradeWindow.h"
#include "server/ServerInventoryManager.h"
#include "server/ServerSession.h"
#include "server/ServerTownShopsManager.h"
#include "server/ServerTownStoragesManager.h"
#include "server/ServerVehiclesManager.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

class WrappedPlayerVehicle;
struct TownDealCheck;

class ServerTownDealsManager final : public TownDealsManager
{
public:
    ServerTownDealsManager(ServerSession& session, ServerInventoryManager& inventory, ServerVehiclesManager& vehicles,
                           ServerTownShopsManager& shops, ServerTownStoragesManager& storages)
        : TownDealsManager(session), serverSession(session), inventory(inventory), vehicles(vehicles), shops(shops),
          storages(storages)
    {
    }

    // The moves of that client's open exchange window undone, the try-on truck given up, the session forgotten;
    // resend: the client gets its parts and trunk as the puppet has them.
    void EndTradeSession(PlayerId playerId, bool resend);
    // That player's truck is in that town (ServerTownsManager::IsInTown): a deal or an exchange window is only the
    // town's the truck is in.
    void SetInTownFunction(std::function<bool(PlayerId playerId, const std::string& townName)> function)
    {
        inTown = std::move(function);
    }

    void ForgetAll() override;

private:
    // a client's exchange window as the server keeps it
    struct TradeSession
    {
        NetworkProtocol::TownDealKind kind = NetworkProtocol::TownDealKind::Cabin;
        std::string townName;
        std::int32_t puppetObjectId = -1;     // the puppet it is for (another: given up)
        std::int32_t tradeVehicleId = -1;     // the try-on truck (a cabin, basket) or the truck for sale
        std::int32_t storageObjectId = -1;    // the part or truck for sale, in the town's storage
        EngineTradeWindow window;  // the window's stand-in, its lists as the opening made them
        std::vector<NetworkProtocol::TradeWindowMove> applied;  // the moves made, in order (a cancel undoes them)
        unsigned failedMoves = 0;
    };
    // what the deal bought from the town's storages (their objects there, nothing when one is not there: refused)
    struct StorageTrade
    {
        std::vector<std::int32_t> takenObjectIds;
    };

    void StartRole() override;
    // the server has no player of its own: its game's services are the puppets' (done here)
    void UpdateRole([[maybe_unused]] const std::function<void(float)>& takeBackHealing) override { listener.TakeServices(); }
    // a client's deal or window step as it arrives
    void OnTownDeal(const TownDealRequest& request);
    NetworkProtocol::TownDealResult OpenTradeWindow(const TownDealRequest& request);
    NetworkProtocol::TownDealResult MoveInTradeWindow(const TownDealRequest& request);
    NetworkProtocol::TownDealResult CancelTradeWindow(const TownDealRequest& request);
    NetworkProtocol::TownDealResult DealTradeWindow(const TownDealRequest& request);
    // a client's repair, refuel or recharge done by the town's workshop on its puppet
    NetworkProtocol::TownDealResult ServePuppet(const TownDealRequest& request, EngineTown& town,
                                                const WrappedPlayerVehicle& puppet);
    NetworkProtocol::TownDealResult CheckDeal(const TownDealRequest& request, VehiclesManager& vehiclesManager);
    NetworkProtocol::TownDealResult CheckGunDeal(const TownDealRequest& request, EngineTown& town, const WrappedPlayerVehicle& puppet);
    NetworkProtocol::TownDealResult CheckItemDeal(const TownDealRequest& request, EngineTown& town, const WrappedPlayerVehicle& puppet);
    NetworkProtocol::TownDealResult CheckPartDeal(const TownDealRequest& request, EngineTown& town, const WrappedPlayerVehicle& puppet);
    // a deal refused (logged with why), the player's money as it is
    NetworkProtocol::TownDealResult Refuse(const TownDealRequest& request, std::string_view reason) const;
    // a deal done: the player's money as check left it (logged)
    NetworkProtocol::TownDealResult Accept(const TownDealRequest& request, std::optional<std::int32_t> moneyBefore,
                                           const TownDealCheck& check);
    static bool TradeSlotPart(const TownDealRequest& request, EngineTown& town, const WrappedPlayerVehicle& puppet,
                              const StorageTrade& storageTrade, std::string& reason);
    static std::optional<StorageTrade> CheckStorageTrade(const TownDealRequest& request, const EngineTown& town,
                                                         std::string& reason);

    ServerSession& serverSession;
    ServerInventoryManager& inventory;  // the puppets' trunks
    ServerVehiclesManager& vehicles;    // the puppets (a repair's healing, a truck's trade)
    ServerTownShopsManager& shops;      // the towns' shops (their stock sent again after a refusal)
    ServerTownStoragesManager& storages;  // the towns' storages (what a deal takes from them)
    std::function<bool(PlayerId, const std::string&)> inTown;
    std::map<PlayerId, TradeSession> tradeSessions;
};
