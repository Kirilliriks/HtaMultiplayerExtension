// ChestsManager.h
//
// The loot chests in co-op: a dying vehicle's (its cargo and guns by chance) and the scripts'
// boxes (EngineRepository::GetOverflowChestPrototype: the items the scripts give in a box, a full
// truck's overflow). The drop is random and the scripts name their boxes at random, so every game would have its
// own; the server's are the chests of the game: it sends them (ServerChestsManager), and a client keeps copies of
// them and no chest of its own (ClientChestsManager). Both games listen to the chests (ChestsListener).

#pragma once

#include "listeners/ChestsListener.h"
#include "multiplayer/Session.h"

#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

class ChestsManager
{
public:
    explicit ChestsManager(Session& session) : session(session) {}
    virtual ~ChestsManager() = default;

    // Listens to the chests. False when it cannot: then every game has its own chests.
    bool Start();
    // Once a tick, before the server's scene events are applied.
    void Update(double now);
    // A level is being loaded, or another session starts.
    virtual void ForgetAll();

    // Counted since the last call, for the status line: the server: chest changes sent; a client: the server's
    // chests made or changed here, and chests of this game's own not kept (drops blocked, boxes removed).
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeAppliedCount() { return std::exchange(appliedCount, 0); }
    unsigned TakeBlockedCount() { return listener.TakeBlockedCount() + std::exchange(removedOwnCount, 0); }
    // See ChestsListener::SetKeepsGunsFunction.
    void SetKeepsGunsFunction(std::function<bool(int vehicleId)> function)
    {
        listener.SetKeepsGunsFunction(std::move(function));
    }

protected:
    // an item in a chest (EngineObject::GetChestId)
    struct Item
    {
        int objectId = -1;
        std::string prototypeName;
    };

    virtual void UpdateRole(double now) = 0;
    // The items in these chests (EngineObject::GetChestId), by chest.
    static std::map<int, std::vector<Item>> ReadItems(const std::set<int>& chestIds);

    Session& session;
    bool started = false;
    ChestsListener listener;
    unsigned sentCount = 0;
    unsigned appliedCount = 0;
    unsigned removedOwnCount = 0;
};
