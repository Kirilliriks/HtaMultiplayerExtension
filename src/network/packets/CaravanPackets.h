// CaravanPackets.h
//
// The caravan (the party) and its votes.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/CaravanState.h"
#include "network/VoteState.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // CaravanState (host -> client): the caravan (the party: its members, its leader and its story
    // teller) as the host has it: sent to a client whose truck spawns and to all when it changes (a
    // player came or left, a new leader or story teller), numbered
    struct CaravanStatePacket
    {
        static constexpr MessageType Type = MessageType::CaravanState;

        std::uint32_t sequence = 0;
        CaravanState caravan;
    };

    // CaravanLeader (client -> host): the caravan's leader (this client) gives the leadership to
    // that member (playerId); the host decides (Caravan::HandOverLeadership). Numbered
    struct CaravanLeaderPacket
    {
        static constexpr MessageType Type = MessageType::CaravanLeader;

        std::uint32_t sequence = 0;
        PlayerId playerId = UnassignedPlayerId;  // the new leader
    };

    // VoteCast (client -> host): its player's choice (Agree, Disagree, Abstain; None takes it back)
    // in one of its story walker's votes (voteId). Numbered, one at a time in order, each after a
    // VoteState answered the one before
    struct VoteCastPacket
    {
        static constexpr MessageType Type = MessageType::VoteCast;

        std::uint32_t sequence = 0;
        VoteCast voteCast;
    };

    // VoteState (host -> client): the votes of the client's story walker as its player sees them
    // (open ones and the ones that ended a moment ago: reason text id and arguments, counts,
    // result, its own choice) and the newest VoteCast the host took from it (castSequence).
    // Numbered per client, sent when they change (or a cast was taken)
    struct VoteStatePacket
    {
        static constexpr MessageType Type = MessageType::VoteState;

        std::uint32_t sequence = 0;
        std::uint32_t castSequence = 0;  // the newest VoteCast taken from the client (0: none)
        std::vector<SharedVote> votes;   // at most MaximumVotes
    };

    // Each packet's bytes, written and read the same way (CaravanPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const CaravanStatePacket& message);
    bool Read(ByteReader& reader, CaravanStatePacket& message);
    void Write(ByteWriter& writer, const CaravanLeaderPacket& message);
    bool Read(ByteReader& reader, CaravanLeaderPacket& message);
    void Write(ByteWriter& writer, const VoteCastPacket& message);
    bool Read(ByteReader& reader, VoteCastPacket& message);
    void Write(ByteWriter& writer, const VoteStatePacket& message);
    bool Read(ByteReader& reader, VoteStatePacket& message);
}
