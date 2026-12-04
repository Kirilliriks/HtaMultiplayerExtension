// ClientRewardsManager.h
//
// A client's rewards (RewardsManager): the server's money rewards are added as they come (with the game's own fading
// line), its items come in its trunk (ClientInventoryManager); what its own talk's results would give or take in its
// game does not count - its money does not change, its trunk does not either (ClientInventoryManager blocks the
// scripts' changes of it).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/RewardsManager.h"

class ClientRewardsManager final : public RewardsManager
{
public:
    explicit ClientRewardsManager(ClientSession& session) : RewardsManager(session), clientSession(session) {}

private:
    void StartRole() override;
    bool DecideMoney(int amount, bool before) override;
    const StoryWalker* FindWalker(PlayerId speakerId) const override;
    // the own talk's items are the server's to give: its trunk never got them
    void Process([[maybe_unused]] const Story& story) override {}

    ClientSession& clientSession;
};
