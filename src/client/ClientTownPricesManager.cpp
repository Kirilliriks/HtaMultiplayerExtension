// ClientTownPricesManager.cpp

#include "client/ClientTownPricesManager.h"

#include "logging/Log.h"

void ClientTownPricesManager::OnOwnPrices(const NetworkProtocol::TownPricesPacket& townPrices)
{
    if (clientSession.SendTownPrices(townPrices))
    {
        Log::Write("town prices: '{}' left, its {} price(s) sent to the host", townPrices.townName, townPrices.prices.size());
    }
}

void ClientTownPricesManager::Take([[maybe_unused]] PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices)
{
    const bool kept = Keep(townPrices);
    Log::Write("town prices: '{}' of '{}' ({} price(s)) {}", townPrices.townName, townPrices.levelName,
               townPrices.prices.size(), kept ? "kept for the map" : "not kept here");
}
