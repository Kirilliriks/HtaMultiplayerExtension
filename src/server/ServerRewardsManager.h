// ServerRewardsManager.h
//
// The server's rewards (RewardsManager): the story's scripts run in its game, for its level's truck or the story
// teller's puppet standing in. What they give while one runs (PlayerMoneyChangeEvent; the item objects put into that
// truck's trunk or into a box by it) every member of the walker gets: the money as a reward (PlayerReward), the very
// item objects - the member whose puppet the truck is keeps those the script gave, every other gets a copy of each
// (its serialization: affixes, condition) as the game gives a truck an item object (EngineVehicle::AddObject: what
// does not fit goes into the game's box by the puppet) - and its trunk. What a client's talk takes (the money a reply
// costs, the cargo it hands over) the talking client pays alone, and a truck it was taken from gets its very objects
// back. The server is no player: the level's own truck keeps nothing of it.

#pragma once

#include "multiplayer/RewardsManager.h"
#include "server/ServerInventoryManager.h"
#include "server/ServerSession.h"

class ServerRewardsManager final : public RewardsManager
{
public:
    ServerRewardsManager(ServerSession& session, ServerInventoryManager& inventory)
        : RewardsManager(session), serverSession(session), inventory(inventory)
    {
    }

private:
    void StartRole() override;
    bool DecideMoney(int amount, bool before) override;
    // no speaker (a level script's or a quest's reward): the server's level is the caravan's story
    const StoryWalker* FindWalker(PlayerId speakerId) const override;
    void Process(const Story& story) override;
    bool KeepsTrunkObjects() const override { return true; }

    ServerSession& serverSession;
    ServerInventoryManager& inventory;
};
