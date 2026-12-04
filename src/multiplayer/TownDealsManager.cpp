// TownDealsManager.cpp

#include "multiplayer/TownDealsManager.h"

#include <algorithm>

bool TownDealsManager::Start(VehiclesManager& newVehiclesManager)
{
    vehiclesManager = &newVehiclesManager;
    started = listener.Start();
    if (started)
    {
        listener.SetTradeWindowHandler([this](WorkshopServiceListener::TradeWindowStep step)
                                       { OnTradeWindowStep(std::move(step)); });
        StartRole();
    }
    return started;
}

void TownDealsManager::ForgetAll()
{
    listener.ForgetAll();
}

void TownDealsManager::Update(const std::function<void(float)>& takeBackHealing)
{
    if (!started || !session.IsStarted())
    {
        listener.TakeServices();  // alone, the game's own deals
        return;
    }
    UpdateRole(takeBackHealing);
}

const char* TownDealsManager::KindName(NetworkProtocol::TownDealKind kind)
{
    switch (kind)
    {
    case NetworkProtocol::TownDealKind::Repair:
        return "repair";
    case NetworkProtocol::TownDealKind::Refuel:
        return "fuel";
    case NetworkProtocol::TownDealKind::Recharge:
        return "ammunition";
    case NetworkProtocol::TownDealKind::Skin:
        return "skin";
    case NetworkProtocol::TownDealKind::Cabin:
        return "cabin trade";
    case NetworkProtocol::TownDealKind::Basket:
        return "basket trade";
    case NetworkProtocol::TownDealKind::Truck:
        return "truck trade";
    case NetworkProtocol::TownDealKind::Gun:
        return "gun deal";
    case NetworkProtocol::TownDealKind::Item:
        return "item trade";
    case NetworkProtocol::TownDealKind::WindowOpen:
        return "exchange window's opening";
    case NetworkProtocol::TownDealKind::WindowMove:
        return "exchange window's move";
    case NetworkProtocol::TownDealKind::WindowCancel:
        return "exchange window's cancel";
    case NetworkProtocol::TownDealKind::WindowDeal:
        return "exchange window's deal";
    }
    return "?";
}

// nothing: not items of one prototype, all bought or all sold
std::optional<TownDealsManager::ItemTrade> TownDealsManager::ReadItemTrade(const std::vector<NetworkProtocol::TownDealAmount>& amounts)
{
    if (amounts.empty())
    {
        return std::nullopt;
    }
    const bool bought = amounts.front().boughtPrototypeId >= 0;
    const std::int32_t prototypeId = bought ? amounts.front().boughtPrototypeId : amounts.front().soldPrototypeId;
    for (const NetworkProtocol::TownDealAmount& amount : amounts)
    {
        if (prototypeId < 0 || !amount.slotName.empty() ||
            (bought ? amount.soldPrototypeId : amount.boughtPrototypeId) >= 0 ||
            (bought ? amount.boughtPrototypeId : amount.soldPrototypeId) != prototypeId)
        {
            return std::nullopt;
        }
    }
    return ItemTrade{prototypeId, bought};
}

std::int32_t TownDealsManager::AmountIn(const std::map<std::int32_t, std::int32_t>& trunk, std::int32_t prototypeId)
{
    const auto item = trunk.find(prototypeId);
    return item != trunk.end() ? item->second : 0;
}
