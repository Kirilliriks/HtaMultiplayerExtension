// ClientInventoryManager.h
//
// A client's part of its trunk (InventoryManager): it reports none of its own; it takes the server's
// (OwnInventory) and asks the server for every change.
// Taking chests ("take" by chests): its game takes nothing itself (InventoryListener blocks it); the
// server takes them with its puppet and tells it what it got (kinds into the trunk, guns onto slots),
// which its truck is then given; nothing taken: its inventory window opens.
// The inventory window: its game does what its player drags (it is the game's own window), but the
// server decides: from its opening to its closing (InventoryListener) the client notes what went into
// or out of the trunk and which gun slots changed, with the chests whose items the window's ground
// had, and sends that (RequestInventoryChange). Every move goes at once, while the window is still
// open: after each item dragged (ItemDraggedEvent) or slot changed (VehicleAppearanceEvent), counted
// from the last one sent (windowOpen), so the others see a gun taken from a chest onto a slot as they
// see the server's; the closing sends what is left, if any.

#pragma once

#include "client/ClientChestsManager.h"
#include "client/ClientSession.h"
#include "multiplayer/InventoryManager.h"

#include <string_view>

class WrappedPlayerVehicle;

class ClientInventoryManager final : public InventoryManager
{
public:
    ClientInventoryManager(ClientSession& session, const ClientChestsManager& chests)
        : InventoryManager(session), clientSession(session), chests(chests)
    {
    }

    // Its own truck's inventory window is open, or its work not sent yet.
    bool IsWindowOpen() const { return openedWindow.has_value() || !closedWindows.empty(); }
    // While its truck is in a town (or the server has not answered its town deals yet), its inventory windows are
    // the town's trade (not sent: TownDealsManager sends each deal).
    void SetInTown(bool newInTown)
    {
        inTown = newInTown;
        tradeWindowOpen = tradeWindowOpen && inTown;  // no exchange window outside a town, whatever closed it
    }
    // While the own truck's workshop exchange window is open, every drag in it is the window's move
    // (WorkshopServiceListener's trade window steps, which TownDealsManager sends), not a move of the inventory's.
    void SetTradeWindowOpen(bool open) { tradeWindowOpen = open; }
    // The server's count against this truck's trunk, after a result (serverCount -1: none). Only with nothing on its
    // way, in either direction: until then the two trunks differ by what is coming.
    void CompareTrunkCount(std::int32_t serverCount, std::string_view after);
    // The own truck's slots or trunk were changed here outside the game's windows (an undone deal): the windows that
    // show them make their cells anew, at once (before the frame draws).
    void ShowTruckAgain()
    {
        truckWindowsStale = true;
        RefreshTruckWindows();
    }

    void ForgetAll() override;

private:
    // the own truck as the inventory window saw it
    struct WindowState
    {
        std::vector<NetworkProtocol::InventoryItem> trunk;
        std::map<std::string, std::string> slots;  // gun and gadget slots (GadgetSlotName) and their part
        std::map<std::string, std::int32_t> slotObjects;  // ... and its object
        std::vector<int> groundChestIds;           // closing: this game's chests the ground had
        TrunkObjects trunkObjects;                 // the trunk's item objects
        std::vector<NetworkProtocol::TrunkCell> trunkCells;  // ... at their cells, by object id
    };
    struct ClosedWindow
    {
        WindowState opened;
        WindowState closing;
        bool movedWhileOpen = false;  // its moves went to the server while it was open (its chests are due)
    };

    void UpdateRole(const VehiclesManager& vehiclesManager, const std::set<int>& changedAppearances, double now) override;
    void OnInventoryWindow(const InventoryWindowEvent& event) override;
    void OnItemDragged(const ItemDraggedEvent& event) override;
    EventResult OnItemsChange(const RepositoryItemsChangeEvent& event) override;
    // the item objects scripts made for this truck's trunk, which it did not get: removed at the next tick
    void RemoveScriptObjects();
    void UpdateOwnInventory(double now);
    unsigned ApplyTrunkObjects(const WrappedPlayerVehicle& truck, const std::vector<NetworkProtocol::SerializedItem>& objects,
                               std::vector<NetworkProtocol::ObjectPair>& pairs);
    unsigned ApplyGadgets(const WrappedPlayerVehicle& truck, const std::vector<NetworkProtocol::SerializedItem>& objects,
                          std::vector<NetworkProtocol::ObjectPair>& pairs);
    // the trunk's objects at the host's cells (pairs: which own object each host object is); how many moved
    static unsigned ArrangeAsServer(const WrappedPlayerVehicle& truck,
                                    const std::vector<NetworkProtocol::SerializedItem>& objects,
                                    const std::vector<NetworkProtocol::ObjectPair>& pairs);
    void SendTownMoves();
    // a move between the slots and the trunk alone (the ground had no part in it); nothing: none,
    // or not such a move
    std::optional<NetworkProtocol::InventoryChange> FindSlotTrunkMove(const WindowState& from, const WindowState& to) const;
    static std::optional<WindowState> ReadWindowState(const WrappedVehicle& truck, bool withGround);
    // these slots get these parts (an empty prototype name: none)
    static void SetSlots(VehicleAppearance& appearance, const std::vector<VehicleAppearance::Part>& slots);
    void SendWindowChanges();
    void SendOpenWindowChange(const std::set<int>& changedAppearances);
    void RebaseOpenWindow(const WrappedPlayerVehicle& truck);
    // what changed from one state of the window to another (the trunk, the slots, the very objects; no chests)
    NetworkProtocol::InventoryChange DiffWindow(const WindowState& from, const WindowState& to) const;
    bool SendChange(const NetworkProtocol::InventoryChange& change, std::string_view what);
    void ApplyWindowResults();
    void UpdateTakingClient();
    void SendTakePress();
    void ApplyTakeResult(const NetworkProtocol::TakeChestsResult& result);
    // the inventory windows that show the own truck's slots and trunk, after the host's changed them
    void RefreshTruckWindows();

    ClientSession& clientSession;
    const ClientChestsManager& chests;  // the server's chests its copies are
    bool inTown = false;  // SetInTown
    bool tradeWindowOpen = false;  // SetTradeWindowOpen
    // the own trunk's item objects that are the server's (object id -> it): what each was made of (empty: of its
    // prototype) and the server's object it is (the server has the pair: OwnInventoryApplied)
    struct BuiltTrunkObject
    {
        std::vector<std::uint8_t> serialized;
        std::int32_t serverObjectId = -1;
    };
    std::map<std::int32_t, BuiltTrunkObject> builtTrunkObjects;
    std::map<std::int32_t, std::int32_t> builtGadgets;  // the cabin's gadgets that are the server's: object id -> its
    double ownInventorySince = -1.0;  // since when the server's inventory waits for the truck
    // the own truck's inventory window (game thread, from InventoryListener)
    std::optional<WindowState> openedWindow;
    std::optional<WindowState> closingWindow;
    std::vector<ClosedWindow> closedWindows;
    // in a town: the own truck before an item is dragged (no trade), and the moves made
    std::optional<WindowState> beforeDrag;
    std::vector<NetworkProtocol::InventoryChange> townMoves;
    std::vector<std::int32_t> scriptObjects;  // RemoveScriptObjects (game thread)
    bool takeTrunkComing = false;  // a take put items into the host's puppet: its trunk follows the answer
    bool takePressed = false;      // the take key was pressed; it goes to the host after the closed windows' work
    bool openWindowMoved = false;    // the open window's moves went to the server
    bool openWindowDragged = false;  // an item was dragged in the open window (game thread)
    // the host's trunk or slots were applied to the own truck: the windows that show them make their cells anew
    // (RefreshTruckWindows), else a cell may name an item removed here
    bool truckWindowsStale = false;
};
