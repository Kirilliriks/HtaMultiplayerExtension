// TownDealsManager.h
//
// Every deal a client's player makes in a town, checked by the server as it happens (the server
// decides, the client cannot cheat with it; a deal the server refuses is undone in the client's
// game). The town's window is the client's own game's (its shop with the server's stock and
// prices: TownShopsManager), so its player deals there as in single player; each deal then goes to
// the server (ClientTownDealsManager), which does it with the client's puppet by the game's own
// shop, workshop and exchange window (ServerTownDealsManager). Both games hear the workshops'
// services and the exchange window's steps (WorkshopServiceListener); what each role does with
// them is its class's. The server has no player of its own: nothing deals in its game but the
// clients' puppets.

#pragma once

#include "multiplayer/InventoryManager.h"
#include "multiplayer/TownShopsManager.h"
#include "multiplayer/TownStoragesManager.h"
#include "multiplayer/VehiclesManager.h"
#include "listeners/WorkshopServiceListener.h"
#include "multiplayer/Session.h"
#include "network/NetworkProtocol.h"

#include <cstdint>
#include <functional>
#include <map>
#include <memory>
#include <optional>
#include <utility>
#include <vector>

class SyncInspector;

class TownDealsManager
{
public:
    explicit TownDealsManager(Session& session) : session(session) {}
    virtual ~TownDealsManager() = default;

    // Listens to the workshops' services and the shops' trade; the server does the clients' deals as they arrive.
    // The others stay (they outlive this). False when it cannot: then a client's deals in a town are its own.
    bool Start(VehiclesManager& vehiclesManager);

    // Once a tick (after TownsManager). takeBackHealing: a client's, the truck's own health a refused repair gave is
    // taken back from what it reports as healing.
    void Update(const std::function<void(float health)>& takeBackHealing);

    // A level is being loaded, or another session starts.
    virtual void ForgetAll();

    // A client: its deals sent; the server: the clients' deals done and refused (status line).
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeDoneCount() { return std::exchange(doneCount, 0); }
    unsigned TakeRefusedCount() { return std::exchange(refusedCount, 0); }

    // Told of what this system catches differing from the server's (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }

    // What both roles read of a deal.
    static constexpr float SmallestCondition = 0.01f;  // a sold part's condition sent (an amount is above 0)
    static const char* KindName(NetworkProtocol::TownDealKind kind);
    // Item: its items' prototype and whether they were bought (else sold)
    struct ItemTrade
    {
        std::int32_t prototypeId = -1;
        bool bought = false;
    };
    // nothing: not items of one prototype, all bought or all sold
    static std::optional<ItemTrade> ReadItemTrade(const std::vector<NetworkProtocol::TownDealAmount>& amounts);
    static std::int32_t AmountIn(const std::map<std::int32_t, std::int32_t>& trunk, std::int32_t prototypeId);

protected:
    // Start's part of the role, once the listener runs.
    virtual void StartRole() {}
    // A step of this game's exchange window (WorkshopServiceListener).
    virtual void OnTradeWindowStep([[maybe_unused]] WorkshopServiceListener::TradeWindowStep step) {}
    // Update's part while the session runs.
    virtual void UpdateRole(const std::function<void(float)>& takeBackHealing) = 0;

    Session& session;
    std::shared_ptr<SyncInspector> syncInspector;
    bool started = false;
    VehiclesManager* vehiclesManager = nullptr;
    WorkshopServiceListener listener;
    unsigned sentCount = 0;
    unsigned doneCount = 0;
    unsigned refusedCount = 0;
};
