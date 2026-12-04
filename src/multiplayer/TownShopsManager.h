// TownShopsManager.h
//
// The towns' shops in co-op. A town's shop (its Workshop) trades the town's wares (its articles):
// each has a stock and a price that the game works out from factors rolled for each game and from
// the stock, so every game would show its own prices and stock. The shops are the server's: it sends them
// (ServerTownShopsManager); a client writes them into its own towns' shops (ClientTownShopsManager).
// A client's trading changes its own stock until the server's: TownDealsManager has the server check
// each deal and trade the same; a refused one has the town's articles sent again (ResendTown).

#pragma once

#include "multiplayer/Session.h"

#include <memory>
#include <utility>

class SyncInspector;

class TownShopsManager
{
public:
    explicit TownShopsManager(Session& session) : session(session) {}
    virtual ~TownShopsManager() = default;

    // Registers the role's events. False when they are not available.
    virtual bool Start() { return true; }
    // Once a tick.
    void Update(double now);
    // A level is being loaded, or another session starts.
    virtual void ForgetAll() {}

    // Counted since the last call, for the status line: the server: articles sent; a client: the server's applied,
    // and the ones its own shop does not trade.
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeAppliedCount() { return std::exchange(appliedCount, 0); }
    unsigned TakeMissingCount() { return std::exchange(missingCount, 0); }

    // Told of what this system catches differing from the server's (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }

protected:
    virtual void UpdateRole([[maybe_unused]] double now) {}

    Session& session;
    std::shared_ptr<SyncInspector> syncInspector;
    unsigned sentCount = 0;
    unsigned appliedCount = 0;
    unsigned missingCount = 0;
};
