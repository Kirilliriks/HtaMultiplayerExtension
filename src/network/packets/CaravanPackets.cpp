// CaravanPackets.cpp
//
// The bytes of the CaravanPackets.h messages: each packet's Write, then its Read.

#include "network/packets/CaravanPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const CaravanStatePacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.caravan.leaderId);
        writer.WriteUnsigned8(message.caravan.storyTellerId);
        const std::size_t count = std::min(message.caravan.memberIds.size(), MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(message.caravan.memberIds[index]);
        }
    }

    bool Read(ByteReader& reader, CaravanStatePacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(message.caravan.leaderId) ||
            !reader.ReadUnsigned8(message.caravan.storyTellerId) || !reader.ReadUnsigned8(count) ||
            count > MaximumCaravanMembers)
        {
            return false;
        }
        message.caravan.memberIds.resize(count);
        for (std::uint8_t& memberId : message.caravan.memberIds)
        {
            if (!reader.ReadUnsigned8(memberId))
            {
                return false;
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const CaravanLeaderPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.playerId);
    }

    bool Read(ByteReader& reader, CaravanLeaderPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && reader.ReadUnsigned8(message.playerId);
    }

    void Write(ByteWriter& writer, const VoteCastPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.voteCast.voteId);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.voteCast.choice));
    }

    bool Read(ByteReader& reader, VoteCastPacket& message)
    {
        std::uint8_t choice = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned32(message.voteCast.voteId) ||
            message.voteCast.voteId == 0 || !reader.ReadUnsigned8(choice) ||
            choice > static_cast<std::uint8_t>(VoteChoice::Abstain))
        {
            return false;
        }
        message.voteCast.choice = static_cast<VoteChoice>(choice);
        return true;
    }

    void Write(ByteWriter& writer, const VoteStatePacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.castSequence);
        const std::size_t count = std::min(message.votes.size(), MaximumVotes);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const SharedVote& vote = message.votes[index];
            writer.WriteUnsigned32(vote.id);
            writer.WriteShortString(vote.reasonTextId, MaximumVoteTextLength);
            const std::size_t argumentCount = std::min(vote.reasonArguments.size(), MaximumVoteArguments);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(argumentCount));
            for (std::size_t argument = 0; argument < argumentCount; ++argument)
            {
                writer.WriteShortString(vote.reasonArguments[argument], MaximumVoteTextLength);
            }
            writer.WriteUnsigned8(static_cast<std::uint8_t>(vote.threshold));
            writer.WriteUnsigned8(vote.agree);
            writer.WriteUnsigned8(vote.disagree);
            writer.WriteUnsigned8(vote.abstain);
            writer.WriteUnsigned8(vote.voters);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(vote.result));
            writer.WriteUnsigned8(static_cast<std::uint8_t>(vote.ownChoice));
        }
    }

    bool Read(ByteReader& reader, VoteStatePacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned32(message.castSequence) ||
            !reader.ReadUnsigned8(count) || count > MaximumVotes)
        {
            return false;
        }
        message.votes.resize(count);
        for (SharedVote& vote : message.votes)
        {
            std::uint8_t argumentCount = 0;
            if (!reader.ReadUnsigned32(vote.id) || vote.id == 0 || !reader.ReadShortString(vote.reasonTextId) ||
                vote.reasonTextId.empty() || vote.reasonTextId.size() > MaximumVoteTextLength ||
                !reader.ReadUnsigned8(argumentCount) || argumentCount > MaximumVoteArguments)
            {
                return false;
            }
            vote.reasonArguments.resize(argumentCount);
            for (std::string& argument : vote.reasonArguments)
            {
                if (!reader.ReadShortString(argument) || argument.size() > MaximumVoteTextLength)
                {
                    return false;
                }
            }
            std::uint8_t threshold = 0;
            std::uint8_t result = 0;
            std::uint8_t ownChoice = 0;
            if (!reader.ReadUnsigned8(threshold) || threshold > static_cast<std::uint8_t>(VoteThreshold::All) ||
                !reader.ReadUnsigned8(vote.agree) || !reader.ReadUnsigned8(vote.disagree) ||
                !reader.ReadUnsigned8(vote.abstain) || !reader.ReadUnsigned8(vote.voters) ||
                !reader.ReadUnsigned8(result) || result > static_cast<std::uint8_t>(VoteResult::Cancelled) ||
                !reader.ReadUnsigned8(ownChoice) || ownChoice > static_cast<std::uint8_t>(VoteChoice::Abstain))
            {
                return false;
            }
            vote.threshold = static_cast<VoteThreshold>(threshold);
            vote.result = static_cast<VoteResult>(result);
            vote.ownChoice = static_cast<VoteChoice>(ownChoice);
        }
        return true;
    }
}
