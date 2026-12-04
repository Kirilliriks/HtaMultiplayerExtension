// ClientChestsManager.h
//
// A client's chests (ChestsManager): while connected its dying vehicles drop nothing (ChestsListener blocks the drop),
// and every chest of its own (its scripts' boxes, which it runs as the server's, a full truck's overflow) is removed
// with its items; it keeps a copy of each of the server's (Apply) - the same prototype, place and items - which is
// where the server's is (a PhysicsPuppetController each: the server's moves, interpolated; this game's physics does
// not move it). Its own truck's boxes are the server's too, and come as copies. It tells the server nothing about its
// chests.

#pragma once

#include "client/ClientSession.h"
#include "client/PhysicsCopies.h"
#include "multiplayer/ChestsManager.h"
#include "network/packets/SceneEventPackets.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <vector>

class ClientChestsManager final : public ChestsManager
{
public:
    explicit ClientChestsManager(ClientSession& session) : ChestsManager(session), clientSession(session) {}

    // A scene event of the server's chests (Chests, PresentChests). While an item is dragged in the own open inventory
    // window it waits (with the ones after it) for the drag to end.
    void Apply(const SceneEvent& sceneEvent);
    // The server's object id of this game's copy (nothing: not a copy).
    std::optional<std::int32_t> FindServerChestId(int copyId) const { return physicsCopies.FindServerId(copyId); }
    // The server's item object this game's item (of a chest copy, or taken from one) was made of (nothing: none).
    std::optional<std::int32_t> FindServerItemId(int itemId) const
    {
        const auto built = builtItems.find(itemId);
        return built != builtItems.end() ? std::optional<std::int32_t>(built->second.serverObjectId) : std::nullopt;
    }

    void ForgetAll() override;

private:
    void UpdateRole(double now) override;
    void UpdateClient(double now);
    void ApplyEvent(const SceneEvent& sceneEvent);
    // the event changes what the own open inventory window shows: a chest on its ground, or a chest new here (it may
    // lie near the truck)
    bool ChangesOwnWindow(const SceneEvent& sceneEvent) const;
    // this game's own new chests are removed (its scripts' boxes, a full truck's overflow, a closed ground's loose
    // items: the server makes the chests, and they come as copies)
    void RemoveOwnCreated();
    // The own truck's open inventory window has the items of the chests near it on its ground
    // (EngineVehicle::GetGroundRepository: out of the chests' own repositories). Before anything changes those chests
    // (the server's copies here), the ground closes as the window's closing closes it (EngineVehicle::CloseGround: the
    // chests get back what is theirs, what lay loose goes into the first of them or a new chest by the truck - removed
    // here at once, the server's comes as a copy), and afterwards the window fills again with the chests as they are
    // (FillOwnWindow). False: no own window is open, or its ground could not close (then nothing is to be filled).
    // True at once while the ground is still closed for a fill not done yet.
    bool CloseOwnWindowGround();
    // The fill waits for the frame's deletion pass when objects were removed (EngineGame::IsRemovingObjects: until
    // then they lie in their chests, and a ground filled with them would list them past their deletion), and for a
    // drag to end; Update does it then.
    void FillOwnWindow();
    void FillOwnWindowWhenReady();
    static bool IsOwnWindowGroundEmpty();
    // The chests (this game's object ids) on the own truck's open inventory window's ground; none while it is closed.
    static std::vector<std::int32_t> GetOwnWindowChestIds();
    // An item is being dragged while the own inventory window is open: its ground must stay as it is until the drag
    // ends (the dragged item's window refers to it).
    static bool IsOwnWindowDragging();
    void ApplyChest(const SceneChest& serverChest);
    int CreateCopy(const SceneChest& serverChest);
    void MatchItems(int chestId, const std::vector<SceneChestItem>& serverItems);
    static void RemoveWithItems(int chestId);

    ClientSession& clientSession;
    bool ownWindowFilling = false;  // the own window's ground closed, its fill not done yet
    PhysicsCopies physicsCopies;  // the server's chests' copies here
    // an item made of the server's -> its serialization (empty: made of its prototype) and the server's object
    struct BuiltItem
    {
        std::vector<std::uint8_t> serialized;
        std::int32_t serverObjectId = -1;
    };
    std::map<int, BuiltItem> builtItems;
    std::set<std::int32_t> serverPresent;          // the server's chests so far (PresentChests)
    std::vector<SceneEvent> waitingEvents;       // Apply during a drag in the own inventory window
};
