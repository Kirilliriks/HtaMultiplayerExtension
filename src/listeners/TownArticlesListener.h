// TownArticlesListener.h
//
// The towns whose shop changed a ware by the game's own doing (TownArticleChangedEvent: a stock regenerated, the
// shop made an article for a ware it had none of), for ServerTownShopsManager. A trade raises no such event: the
// one who trades knows of it.

#pragma once

#include "listeners/EngineListener.h"

#include <set>
#include <utility>

class TownArticlesListener : public EngineListener
{
public:
    // Registers the event. False when it is not available (logged by EngineProtocol).
    bool Start() { return RegisterListener<&TownArticlesListener::OnTownArticleChanged>(); }

    // The towns (object ids) with such a change since the last call.
    std::set<int> TakeChangedTowns() { return std::exchange(changedTowns, {}); }

private:
    void OnTownArticleChanged(const TownArticleChangedEvent& event) { changedTowns.insert(event.townObjectId); }

    // Game thread: the engine raises it in the level's update, and the mod reads it on its ticks.
    std::set<int> changedTowns;
};
