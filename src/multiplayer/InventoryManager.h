// InventoryManager.h
//
// What the players' trucks carry in co-op (the trunk: EngineVehicle::GetCargoRepository - wares,
// ammunition, guns not mounted). A client's trunk is the server's (the server is the authority, the
// client decides nothing): its puppet's trunk in the server's game. The client never reports its own;
// every change is a request the server does with the puppet (the "take", the inventory window, a
// town's deals) and the client's game then does too (or undoes, refused): ServerInventoryManager,
// ClientInventoryManager. Both games listen to the "take" and the inventory window
// (InventoryListener); what each does with them is its class's.

#pragma once

#include "multiplayer/VehiclesManager.h"
#include "listeners/InventoryListener.h"
#include "multiplayer/Session.h"
#include "network/NetworkProtocol.h"

#include <cstdint>
#include <map>
#include <memory>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class EngineRepository;
class EngineVehicle;
class WrappedVehicle;

class SyncInspector;

class InventoryManager
{
public:
    explicit InventoryManager(Session& session) : session(session) {}
    virtual ~InventoryManager() = default;

    // Listens to the "take". False when it cannot: then a client takes chests in its own game.
    bool Start();

    // While one lives, a trunk change through the scripts' functions is the mod's own (SetTrunk, a reward the
    // server gives a puppet), not a script's (RepositoryItemsChangeEvent: OnItemsChange is not asked).
    class OwnTrunkChangeScope
    {
    public:
        OwnTrunkChangeScope() { ++ownTrunkChanges; }
        ~OwnTrunkChangeScope() { --ownTrunkChanges; }
        OwnTrunkChangeScope(const OwnTrunkChangeScope&) = delete;
        OwnTrunkChangeScope& operator=(const OwnTrunkChangeScope&) = delete;
    };

    // Once a tick (after the puppets are synchronized), while the session runs. changedAppearances: the vehicles
    // whose parts or skin changed since the last tick (AppearanceListener).
    void Update(const VehiclesManager& vehiclesManager, const std::set<int>& changedAppearances, double now);

    // A level is being loaded, or another session starts.
    virtual void ForgetAll() {}

    // A truck's trunk, by prototype id (sorted; empty when it has none); nothing when it cannot be
    // read.
    static std::optional<std::vector<NetworkProtocol::InventoryItem>> Read(const EngineVehicle* vehicle);
    // A repository's items, the same way.
    static std::vector<NetworkProtocol::InventoryItem> ReadRepository(const EngineRepository& repository);
    // Every item out of the truck's trunk and out of the game (EngineRepository::RemoveItems: EngineProtocol removes
    // an object it takes out). True when the trunk is empty (or there is none).
    static bool EmptyTrunk(EngineVehicle& vehicle);
    // A truck's trunk's item objects in its order: object id, prototype id.
    using TrunkObjects = std::vector<std::pair<std::int32_t, std::int32_t>>;
    static TrunkObjects ReadTrunkObjects(const EngineVehicle* vehicle);
    // The objects of after not in before, by kinds (those above 0, in their order: at most that amount of each
    // prototype, in after's order): what a trade put into a trunk.
    static std::vector<std::int32_t> FindEnteredObjects(const TrunkObjects& before, const TrunkObjects& after,
                                                        const std::vector<NetworkProtocol::InventoryItem>& kinds);
    // Count more of that prototype in the truck's trunk (below 0: fewer). False when it cannot be done (then the
    // trunk is as it was).
    static bool ChangeTrunk(const WrappedVehicle& truck, std::int32_t prototypeId, std::int32_t count);
    // Makes the truck's trunk hold wanted (prototype name -> amount): what it has too much of
    // goes first (room for the rest); fits: only what fits is added. What could not be done
    // (prototype name -> the difference left).
    static std::map<std::string, std::int32_t> SetTrunk(const WrappedVehicle& truck,
                                                         const std::map<std::string, std::int32_t>& wanted,
                                                         unsigned& changes);

    // A client: its "take" presses sent to the server; the server: the clients' presses it took for.
    unsigned TakeTakeCount() { return std::exchange(takeCount, 0); }
    // The server: saved trunks given back; a client: the server's trunks taken (status line).
    unsigned TakeGivenCount() { return std::exchange(givenCount, 0); }
    // A client: its inventory windows sent to the server; the server: the clients' windows it did (status line).
    unsigned TakeWindowChangeCount() { return std::exchange(windowChangeCount, 0); }
    // The server: the client puppets' items added or removed since the last call (status line).
    unsigned TakeAppliedCount() { return std::exchange(appliedCount, 0); }

    // a truck gets its trunk with its Basket part: what is given waits this long for it
    static constexpr double TrunkWaitSeconds = 3.0;

    // Told of what this system catches differing from the server's (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }

protected:
    // Update's part of the role.
    virtual void UpdateRole(const VehiclesManager& vehiclesManager, const std::set<int>& changedAppearances,
                            double now) = 0;
    // The listener's inventory window and dragged items (game thread): a client's own truck's.
    virtual void OnInventoryWindow([[maybe_unused]] const InventoryWindowEvent& event) {}
    virtual void OnItemDragged([[maybe_unused]] const ItemDraggedEvent& event) {}
    // A script's change of a trunk (game thread; not the mod's own: OwnTrunkChangeScope); Block blocks it before.
    virtual EventResult OnItemsChange([[maybe_unused]] const RepositoryItemsChangeEvent& event)
    {
        return EventResult::Continue;
    }
    // A trunk's number of items, and its list for the log.
    static std::int32_t CountItems(const std::vector<NetworkProtocol::InventoryItem>& items);
    static std::string ListItems(const std::vector<NetworkProtocol::InventoryItem>& items);

    Session& session;
    std::shared_ptr<SyncInspector> syncInspector;
    bool started = false;
    InventoryListener listener;
    unsigned takeCount = 0;
    unsigned givenCount = 0;
    unsigned windowChangeCount = 0;
    unsigned appliedCount = 0;

private:
    static inline int ownTrunkChanges = 0;  // OwnTrunkChangeScope (game thread)
};
