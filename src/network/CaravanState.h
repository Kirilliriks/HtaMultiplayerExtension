// CaravanState.h
//
// The caravan as every player's game knows it: its members (the players of the party, in the
// order they joined it), who leads it and who is its story teller. The host's caravan is the one
// that counts; the clients take the host's (CaravanState messages). See multiplayer/Caravan.h.

#pragma once

#include <cstdint>
#include <vector>

struct CaravanState
{
    std::uint8_t leaderId = 0xFF;          // a member (0xFF: no caravan)
    std::uint8_t storyTellerId = 0xFF;     // a member: the "real player" of the host's scripts
    std::vector<std::uint8_t> memberIds;   // the players (PlayerId), in the order they joined

    bool operator==(const CaravanState&) const = default;
};
