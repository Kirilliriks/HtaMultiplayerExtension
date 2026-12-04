// ServerTownPricesManager.cpp

#include "server/ServerTownPricesManager.h"

#include "multiplayer/StoryManager.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <vector>

void ServerTownPricesManager::Take(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices)
{
    const bool kept = Keep(townPrices);
    // the server's save keeps them; the walker's other members get them
    Log::Write("town prices: player {} left '{}': {} price(s){}", playerId, townPrices.townName, townPrices.prices.size(),
               kept ? "" : " (not kept by the host's game)");
    const StoryWalker* const story = storyManager->FindStory(playerId);
    if (story == nullptr)
    {
        return;
    }
    for (const PlayerId memberId : story->GetMembers())
    {
        if (memberId != playerId)
        {
            serverSession.SendTownPricesTo(memberId, townPrices);
        }
    }
}

void ServerTownPricesManager::SendAll(PlayerId playerId)
{
    int towns = 0;
    std::string levelName;
    std::string townName;
    std::vector<EngineProtocolTownPrice> prices;
    for (int index = 0; EngineGame::GetTownPrices(index, levelName, townName, prices); ++index)
    {
        NetworkProtocol::TownPricesPacket townPrices;
        townPrices.levelName = levelName;
        townPrices.townName = townName;
        for (std::size_t price = 0; price < prices.size() && price < NetworkProtocol::MaximumTownPrices; ++price)
        {
            townPrices.prices.push_back({prices[price].prototypeId, prices[price].buy, prices[price].sell});
        }
        serverSession.SendTownPricesTo(playerId, townPrices);
        ++towns;
    }
    if (towns > 0)
    {
        Log::Write("town prices: player {} gets {} town(s)' prices", playerId, towns);
    }
}
