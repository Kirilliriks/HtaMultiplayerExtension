// PrototypeRedirectionMap.cpp

#include "network/PrototypeRedirectionMap.h"

#include <algorithm>
#include <format>
#include <unordered_map>
#include <utility>
#include <variant>

namespace
{
    // Names are compared exactly: the game has both a gun "tank01" and a vehicle "Tank01".
    std::vector<std::int32_t> MakeRedirection(const std::vector<std::string>& from, const std::vector<std::string>& to)
    {
        std::unordered_map<std::string_view, std::int32_t> idsByName;
        idsByName.reserve(to.size());
        for (std::size_t id = 0; id < to.size(); ++id)
        {
            idsByName.emplace(to[id], static_cast<std::int32_t>(id));
        }
        std::vector<std::int32_t> redirection;
        redirection.reserve(from.size());
        for (const std::string& name : from)
        {
            const auto found = idsByName.find(name);
            redirection.push_back(found != idsByName.end() ? found->second : -1);
        }
        return redirection;
    }
}

void PrototypeRedirectionMap::Build(std::vector<std::string> newServerNames, std::vector<std::string> newLocalNames,
                                    LogFunction newLog)
{
    Clear();
    log = std::move(newLog);
    if (newServerNames == newLocalNames)
    {
        log(std::format("prototypes: the host's list is this game's ({} prototypes): nothing to redirect", newLocalNames.size()));
        return;
    }
    serverNames = std::move(newServerNames);
    localNames = std::move(newLocalNames);
    serverToLocal = MakeRedirection(serverNames, localNames);
    localToServer = MakeRedirection(localNames, serverNames);
    active = true;
    std::size_t redirected = 0;
    for (std::size_t id = 0; id < serverToLocal.size(); ++id)
    {
        if (serverToLocal[id] < 0)
        {
            log(std::format("prototypes: the host's '{}' (id {}) is not in this game: nothing to redirect it to", serverNames[id], id));
        }
        else if (serverToLocal[id] != static_cast<std::int32_t>(id))
        {
            ++redirected;
        }
    }
    for (std::size_t id = 0; id < localToServer.size(); ++id)
    {
        if (localToServer[id] < 0)
        {
            log(std::format("prototypes: this game's '{}' (id {}) is not in the host's list: nothing to redirect it to", localNames[id], id));
        }
    }
    log(std::format("prototypes: the host has {}, this game {}: {} of the host's ids redirected", serverNames.size(),
                    localNames.size(), redirected));
}

void PrototypeRedirectionMap::Clear()
{
    active = false;
    serverNames.clear();
    localNames.clear();
    serverToLocal.clear();
    localToServer.clear();
    loggedServerIds.clear();
    loggedLocalIds.clear();
}

std::int32_t PrototypeRedirectionMap::ServerToLocal(std::int32_t hostId)
{
    if (hostId < 0)
    {
        return hostId;  // -1: "nothing" in the messages
    }
    const auto index = static_cast<std::size_t>(hostId);
    const std::int32_t localId = index < serverToLocal.size() ? serverToLocal[index] : -1;
    if (localId < 0 && loggedServerIds.insert(hostId).second)
    {
        log(std::format("prototypes: the host sent id {} ('{}'), which has nothing here: dropped", hostId,
                        index < serverNames.size() ? serverNames[index] : std::string("not in its list")));
    }
    return localId;
}

std::int32_t PrototypeRedirectionMap::LocalToServer(std::int32_t localId)
{
    if (localId < 0)
    {
        return localId;
    }
    const auto index = static_cast<std::size_t>(localId);
    const std::int32_t hostId = index < localToServer.size() ? localToServer[index] : -1;
    if (hostId >= 0)
    {
        return hostId;
    }
    if (loggedLocalIds.insert(localId).second)
    {
        log(std::format("prototypes: id {} ('{}') of this game has nothing at the host: it will refuse it", localId,
                        index < localNames.size() ? localNames[index] : std::string("not in the list")));
    }
    return static_cast<std::int32_t>(serverNames.size());  // past the host's list: no prototype there
}

void PrototypeRedirectionMap::ToLocal(NetworkProtocol::Message& message)
{
    const auto redirect = [this](auto& items)
    {
        std::erase_if(items, [this](auto& item)
        {
            item.prototypeId = ServerToLocal(item.prototypeId);
            return item.prototypeId < 0;
        });
    };
    if (auto* const inventory = std::get_if<NetworkProtocol::OwnInventoryPacket>(&message))
    {
        redirect(inventory->inventory);
        redirect(inventory->objects);
    }
    else if (auto* const taken = std::get_if<NetworkProtocol::TakeChestsResultPacket>(&message))
    {
        redirect(taken->takeResult.items);
        std::erase_if(taken->takeResult.pickedUpPrototypeIds, [this](std::int32_t& prototypeId)
        {
            prototypeId = ServerToLocal(prototypeId);
            return prototypeId < 0;
        });
    }
    else if (auto* const townPrices = std::get_if<NetworkProtocol::TownPricesPacket>(&message))
    {
        redirect(townPrices->prices);
    }
    else if (auto* const scene = std::get_if<NetworkProtocol::SceneEventPacket>(&message))
    {
        if (auto* const articles = std::get_if<SceneEvents::TownArticles>(&scene->sceneEvent))
        {
            redirect(articles->townArticles.articles);
        }
    }
}

void PrototypeRedirectionMap::ToServer(NetworkProtocol::TownDeal& deal)
{
    for (NetworkProtocol::TownDealAmount& amount : deal.amounts)
    {
        amount.soldPrototypeId = LocalToServer(amount.soldPrototypeId);
        amount.boughtPrototypeId = LocalToServer(amount.boughtPrototypeId);
    }
    deal.windowPrototypeId = LocalToServer(deal.windowPrototypeId);
    for (NetworkProtocol::TradeWindowMove& move : deal.moves)
    {
        move.prototypeId = LocalToServer(move.prototypeId);
    }
}

std::optional<NetworkProtocol::Message> PrototypeRedirectionMap::ToServer(const NetworkProtocol::Message& message)
{
    using namespace NetworkProtocol;
    const bool carriesDeal = std::holds_alternative<TownDealPacket>(message) ||
                             std::holds_alternative<TradeWindowOpenPacket>(message) ||
                             std::holds_alternative<TradeWindowMovePacket>(message) ||
                             std::holds_alternative<TradeWindowCancelPacket>(message) ||
                             std::holds_alternative<TradeWindowDealPacket>(message);
    if (!carriesDeal && !std::holds_alternative<InventoryChangePacket>(message) &&
        !std::holds_alternative<TownPricesPacket>(message))
    {
        return std::nullopt;
    }
    Message redirected = message;
    if (auto* const townPrices = std::get_if<TownPricesPacket>(&redirected))
    {
        for (TownPrice& price : townPrices->prices)
        {
            price.prototypeId = LocalToServer(price.prototypeId);
        }
        return redirected;
    }
    if (auto* const change = std::get_if<InventoryChangePacket>(&redirected))
    {
        for (InventoryItem& item : change->inventoryChange.trunk)
        {
            item.prototypeId = LocalToServer(item.prototypeId);
        }
        return redirected;
    }
    std::visit(
        [this](auto& packet)
        {
            if constexpr (requires { packet.townDeal; })
            {
                ToServer(packet.townDeal);
            }
        },
        redirected);
    return redirected;
}
