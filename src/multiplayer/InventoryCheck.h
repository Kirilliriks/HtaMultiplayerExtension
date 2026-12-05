// InventoryCheck.h
//
// Whether a client's inventory window work (NetworkProtocol::InventoryChange) could have happened in
// the server's game - nothing made up: every item that went into the trunk or onto a gun slot came
// from the chests the window had, the trunk or a slot (a gun's, a gadget's), and what left the trunk was in it. Then what
// the puppet's trunk becomes and what stays on the ground (the chest the server makes in place of
// those chests). The server checks every change with it; a client tells by it a move between its
// slots and trunk alone (no ground). Only the standard library: tests/SessionTest.cpp checks it.

#pragma once

#include "network/VehicleAppearance.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

// A cabin's gadget slot in the slot lists of the inventory sync (WindowState, InventoryChange's slots, the puppet's
// slots here): the cabin's prototype numbers its gadget slots, no part slot names them, so the sync names them so; no
// part slot of the game has a name of this form. GadgetSlotIndex: the number of such a name, nothing for another.
std::string GadgetSlotName(std::int32_t slot);
std::optional<std::int32_t> GadgetSlotIndex(std::string_view slotName);

struct InventoryCheck
{
    bool valid = false;
    std::string reason;                        // not valid: why (for the log)
    std::map<std::string, std::int32_t> trunk;   // the trunk after it (by prototype name)
    std::map<std::string, std::int32_t> ground;  // what is left of the chests (a chest of it)
};

// chests: the items of the chests the window had (that the host still has, near the puppet);
// trunk: the puppet's trunk; slots: the puppet's parts by slot (an absent slot: empty);
// trunkChange: kinds into (+) or out of (-) the trunk; slotChanges: slots and what is on them now
// (an empty prototype name: nothing). All by prototype name.
InventoryCheck CheckInventoryChange(const std::map<std::string, std::int32_t>& chests,
                                    const std::map<std::string, std::int32_t>& trunk,
                                    const std::map<std::string, std::string>& slots,
                                    const std::map<std::string, std::int32_t>& trunkChange,
                                    const std::vector<VehicleAppearance::Part>& slotChanges);
