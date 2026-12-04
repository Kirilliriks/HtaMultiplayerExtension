// TownPricesManager.cpp

#include "multiplayer/TownPricesManager.h"

#include "objects/EngineGame.h"

#include <algorithm>
#include <vector>

bool TownPricesManager::Start()
{
    if (!RegisterListener<&TownPricesManager::OnTownPricesRecorded>())
    {
        return false;
    }
    session.SetTownPricesHandler([this](PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices)
                                 { Take(playerId, townPrices); });
    return true;
}

void TownPricesManager::OnTownPricesRecorded(const TownPricesRecordedEvent& event)
{
    if (event.levelName == nullptr || event.townName == nullptr || event.prices == nullptr)
    {
        return;
    }
    NetworkProtocol::TownPricesPacket townPrices;
    townPrices.levelName = event.levelName;
    townPrices.townName = event.townName;
    const auto count = static_cast<std::size_t>(std::clamp(event.count, 0, static_cast<std::int32_t>(NetworkProtocol::MaximumTownPrices)));
    for (std::size_t index = 0; index < count; ++index)
    {
        townPrices.prices.push_back({event.prices[index].prototypeId, event.prices[index].buy, event.prices[index].sell});
    }
    OnOwnPrices(townPrices);
}

bool TownPricesManager::Keep(const NetworkProtocol::TownPricesPacket& townPrices)
{
    std::vector<EngineProtocolTownPrice> prices;
    for (const NetworkProtocol::TownPrice& price : townPrices.prices)
    {
        prices.push_back({price.prototypeId, price.buy, price.sell});
    }
    return EngineGame::SetTownPrices(townPrices.levelName, townPrices.townName, prices);
}
