// InventoryCheck.cpp

#include "multiplayer/InventoryCheck.h"

#include <charconv>
#include <format>
#include <set>

namespace
{
    constexpr std::string_view GadgetSlotPrefix = "GADGET#";
}

std::string GadgetSlotName(std::int32_t slot)
{
    return std::format("{}{}", GadgetSlotPrefix, slot);
}

std::optional<std::int32_t> GadgetSlotIndex(std::string_view slotName)
{
    if (!slotName.starts_with(GadgetSlotPrefix))
    {
        return std::nullopt;
    }
    const std::string_view number = slotName.substr(GadgetSlotPrefix.size());
    std::int32_t slot = -1;
    const auto [end, error] = std::from_chars(number.data(), number.data() + number.size(), slot);
    return error == std::errc() && end == number.data() + number.size() && slot >= 0 ? std::optional<std::int32_t>(slot)
                                                                                     : std::nullopt;
}

InventoryCheck CheckInventoryChange(const std::map<std::string, std::int32_t>& chests,
                                    const std::map<std::string, std::int32_t>& trunk,
                                    const std::map<std::string, std::string>& slots,
                                    const std::map<std::string, std::int32_t>& trunkChange,
                                    const std::vector<VehicleAppearance::Part>& slotChanges)
{
    InventoryCheck check;
    // what the trunk and the slots took from the ground (negative: put down there)
    std::map<std::string, std::int32_t> taken;
    check.trunk = trunk;
    for (const auto& [name, amount] : trunkChange)
    {
        std::int32_t& has = check.trunk[name];
        if (has + amount < 0)
        {
            check.reason = std::format("{} '{}' out of the trunk, it has {}", -amount, name, has);
            return check;
        }
        has += amount;
        taken[name] += amount;
    }
    std::erase_if(check.trunk, [](const auto& kind) { return kind.second == 0; });
    std::set<std::string> seenSlots;
    for (const VehicleAppearance::Part& slot : slotChanges)
    {
        if (!seenSlots.insert(slot.slotName).second)
        {
            check.reason = std::format("slot '{}' twice", slot.slotName);
            return check;
        }
        const auto before = slots.find(slot.slotName);
        const std::string was = before != slots.end() ? before->second : std::string();
        if (was == slot.prototypeName)
        {
            continue;
        }
        if (!was.empty())
        {
            --taken[was];  // came off the slot
        }
        if (!slot.prototypeName.empty())
        {
            ++taken[slot.prototypeName];  // went onto it
        }
    }
    check.ground = chests;
    for (const auto& [name, amount] : taken)
    {
        std::int32_t& left = check.ground[name];
        if (left - amount < 0)
        {
            check.reason = std::format("{} '{}' taken, the chests had {}", amount, name, left);
            return check;
        }
        left -= amount;
    }
    std::erase_if(check.ground, [](const auto& kind) { return kind.second == 0; });
    check.valid = true;
    return check;
}
