// ServerChestsManager.h
//
// The server's chests (ChestsManager): every chest its game creates (with the prototype names of the items in it),
// changes (comes to rest, items taken) or removes goes to the clients as a scene event (SceneManager's stream:
// numbered, acknowledged, in order with the scene scripts); when a client's truck spawns, it gets all of them
// (CollectChests). While a chest moves (the drop's throw, a truck pushes it) its every move goes to the clients at once
// (PhysicsMoves: after each update of its game in which it moved, nothing while it lies still), and its rest place as
// a change. A client's own truck's boxes are its too: its game makes them by the client's puppet (a take by chests and
// the inventory window: ServerInventoryManager; a story's rewards: ServerRewardsManager).
// An item leaving or entering a chest is told by ChestsListener (TakeItemsChanged): then the items' object ids are
// read (one walk of the objects for all chests), and only a chest whose ids changed is read and sent again.

#pragma once

#include "math/MathTypes.h"
#include "multiplayer/ChestsManager.h"
#include "network/packets/SceneEventPackets.h"
#include "server/ServerSession.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class ServerChestsManager final : public ChestsManager
{
public:
    explicit ServerChestsManager(ServerSession& session) : ChestsManager(session), serverSession(session) {}

    // All its chests, for a client whose truck spawns.
    std::vector<SceneChest> CollectChests();
    // Where a new chest goes instead when it is too close to a player's truck (nothing: it stays). The game puts a
    // box by the truck as its copy of it stands; the player's truck stands a little elsewhere in its own game and
    // lands on the box there.
    using ClearPlaceFunction = std::function<std::optional<Vector3>(const Vector3& position)>;
    void SetClearPlaceFunction(ClearPlaceFunction function) { clearPlace = std::move(function); }
    // These chests go to the clients again as they are (a client's copies were changed by its own game, e.g. an
    // inventory window the server refused).
    void ResendChests(const std::vector<std::int32_t>& chestIds);

    void ForgetAll() override;

private:
    // a chest as last sent
    struct SentChest
    {
        SceneChest chest;
        bool resend = false;  // sent again at the next check (ResendChests)
    };

    void UpdateRole(double now) override;
    void UpdateServer();
    void SendMoves(std::vector<SceneChest>& changes);
    // The chest as the server sends it; false when it is gone or not a top object (inside another).
    static bool ReadChest(int objectId, const std::map<int, std::vector<Item>>& items, SceneChest& chest);
    // The chest's items are the item objects (and prototypes) sent last.
    static bool SameItems(const std::vector<Item>& items, const std::vector<SceneChestItem>& sentItems);

    ServerSession& serverSession;
    ClearPlaceFunction clearPlace;
    std::map<int, SentChest> sent;  // by object id
    std::vector<int> createdBefore;  // made in the tick before: sent in this one
    bool itemsCheckDue = false;  // the chests' items are read at the next update (ResendChests)
};
