// TownDealCheck.h
//
// The host's check of one deal a client's player made in a town (TownDeal: a workshop's repair,
// fuel, ammunition, skin or trade, a gun or items bought or sold at its shop): every amount priced
// by the host's own shop or workshop of that town for the client's puppet (price), their sum taken
// from the player's money as the host keeps it. Pure (no game), so it is tested on its own.

#pragma once

#include "network/NetworkProtocol.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <string>

struct TownDealCheck
{
    bool valid = false;
    std::string reason;     // why not (empty when valid)
    std::int32_t price = 0; // what the host asks for it (below 0: what the player gets)
    std::int32_t money = -1;  // the player's money after it (valid), else as it was
};

// The host's price of one amount of the deal (below 0: the player gets money, a sale); nothing
// when it has none (no such part or gun, no workshop).
using TownDealPrice = std::function<std::optional<std::int32_t>(const NetworkProtocol::TownDealAmount& amount)>;

// Refused: no amounts, an amount twice (the same part or gun), one without a price, the money
// not known, or too little of it.
TownDealCheck CheckTownDeal(const NetworkProtocol::TownDeal& deal, std::optional<std::int32_t> money,
                            const TownDealPrice& price);
