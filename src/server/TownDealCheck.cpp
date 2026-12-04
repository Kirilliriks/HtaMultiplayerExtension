// TownDealCheck.cpp

#include "server/TownDealCheck.h"

#include <format>
#include <limits>
#include <set>
#include <utility>

TownDealCheck CheckTownDeal(const NetworkProtocol::TownDeal& deal, std::optional<std::int32_t> money,
                            const TownDealPrice& price)
{
    TownDealCheck check;
    check.money = money.value_or(-1);
    if (!money || *money < 0)
    {
        check.reason = "the player's money is not known";
        return check;
    }
    if (deal.amounts.empty())
    {
        check.reason = "nothing in it";
        return check;
    }
    std::set<std::pair<std::string, std::int32_t>> seen;
    std::int64_t total = 0;
    for (const NetworkProtocol::TownDealAmount& amount : deal.amounts)
    {
        if (!seen.insert({amount.slotName, amount.weaponIndex}).second)
        {
            check.reason = std::format("'{}' (weapon {}) twice", amount.slotName, amount.weaponIndex);
            return check;
        }
        const std::optional<std::int32_t> amountPrice = price(amount);
        if (!amountPrice)
        {
            check.reason = std::format("no price for '{}' (weapon {})", amount.slotName, amount.weaponIndex);
            return check;
        }
        total += *amountPrice;
    }
    if (total > *money || *money - total > std::numeric_limits<std::int32_t>::max())
    {
        check.reason = std::format("too little money ({} for {})", *money, total);
        return check;
    }
    check.valid = true;
    check.price = static_cast<std::int32_t>(total);
    check.money = *money - check.price;
    return check;
}
