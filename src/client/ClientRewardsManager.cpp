// ClientRewardsManager.cpp

#include "client/ClientRewardsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"

void ClientRewardsManager::StartRole()
{
    clientSession.SetRewardHandler([](std::int32_t money) {
        // the server's dialogs and quests pay through dialoghelpers.lua AddPlayerMoney, which shows
        // the money's fading line before it adds the money: the same line here
        if (money != 0)
        {
            EngineGame::AddFadingMessageById(money > 0 ? "fm_player_add_money" : "fm_player_give_money",
                                             {money > 0 ? money : -money});
        }
        const bool added = LuaGame::AddPlayerMoney(money);
        Log::Write("rewards: {} money from the host{}", money, added ? "" : " could not be added");
    });
}

const StoryWalker* ClientRewardsManager::FindWalker(PlayerId speakerId) const
{
    return storyManager->FindStory(speakerId != NetworkProtocol::UnassignedPlayerId ? speakerId : session.GetLocalPlayerId());
}

bool ClientRewardsManager::DecideMoney(int amount, bool before)
{
    if (depth == 0)
    {
        return true;  // a level script's money: every game runs the script for its own player
    }
    // the server's reward comes instead (or its payment, taken from the server's copy of the money)
    if (before)
    {
        Log::Write("rewards: the own talk's {} money is the host's to give", amount);
    }
    return false;
}
