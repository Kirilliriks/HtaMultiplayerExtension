// ChestsListener.h
//
// The loot chests of the level (class Chest: a box whose children are the items in it), for
// ChestsManager, from their creation (ObjectCreatedEvent: a dying vehicle's, a script's box, a full
// truck's overflow, the mod's own copies) to their removal (ObjectRemovedEvent: taken, vanished);
// a level load (LevelLoadedEvent) ends them all. Blocking (a co-op client): a dying vehicle drops
// no chest in this game (VehicleDropChestEvent); its chests are the host's.
// The chests this game makes while not blocking (the host's, single player) are watched
// (EnginePhysicObject::WatchMoves): PhysicsObjectMovedEvent after every update in which one moved
// and when it came to rest; the last of each per tick is kept.
// A chest's items are the objects that lie in its repository (or on the ground of an inventory window that shows
// the chest): one enters or leaves as its repository changes (ObjectRepositoryChangedEvent) or as it is removed.

#pragma once

#include "listeners/BodyMove.h"
#include "listeners/EngineListener.h"
#include "math/MathTypes.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

class ChestsListener : public EngineListener
{
public:
    // A chest's body moved (or came to rest) in an update of the game.
    using Move = BodyMove;

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }
    // Not blocking: asked at each dying vehicle's drop, by its object id, inside the vehicle's death (before any of
    // its parts breaks off: the vehicle is whole); true: its guns stay on it, only its cargo can go into the chest.
    void SetKeepsGunsFunction(std::function<bool(int vehicleId)> function) { keepsGuns = std::move(function); }
    bool IsBlocking() const { return blocking; }

    // The chests created while this is set are the mod's own (ChestsManager's copies of the host's).
    void SetCreatingOwn(bool creating) { creatingOwn = creating; }

    // The chests created since the last call that are not the mod's own, in their order (their
    // items are added right after the creation: read them on the next tick).
    std::vector<int> TakeCreated() { return std::exchange(created, {}); }
    // The chests removed since the last call.
    std::vector<int> TakeRemoved() { return std::exchange(removed, {}); }
    // The watched chests' last moves since the last call, by object id.
    std::map<int, Move> TakeMoves() { return std::exchange(moves, {}); }
    // blocking: the drops this game did not make since the last call.
    unsigned TakeBlockedCount() { return std::exchange(blockedCount, 0); }

    // Since the last call an item may have entered or left a chest: an object was put into a repository or taken
    // out of one, or an object of a chest was removed.
    bool TakeItemsChanged() { return std::exchange(itemsChanged, false); }

    // The chests of the level now (object ids).
    const std::set<int>& GetChests() const { return chests; }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);
    void OnObjectRemoved(const ObjectRemovedEvent& event);
    void OnObjectRepositoryChanged(const ObjectRepositoryChangedEvent& event);
    EventResult OnVehicleDropChest(VehicleDropChestEvent& event);
    void OnPhysicsObjectMoved(const PhysicsObjectMovedEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    std::set<int> chests;
    std::vector<int> created;
    std::vector<int> removed;
    std::map<int, Move> moves;
    bool itemsChanged = false;
    bool blocking = false;
    std::function<bool(int)> keepsGuns;
    bool creatingOwn = false;
    unsigned blockedCount = 0;
};
