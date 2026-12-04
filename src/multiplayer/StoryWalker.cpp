// StoryWalker.cpp

#include "multiplayer/StoryWalker.h"

#include <algorithm>

bool StoryWalker::IsMember(PlayerId playerId) const
{
    return std::ranges::find(memberIds, playerId) != memberIds.end();
}

bool StoryWalker::StartDialog(PlayerId playerId, std::string_view npcName)
{
    if (!IsMember(playerId) || (speakerId != NetworkProtocol::UnassignedPlayerId && speakerId != playerId))
    {
        return false;
    }
    if (speakerId != playerId)
    {
        speakerId = playerId;
        speakerNpc = npcName;
    }
    return true;
}

bool StoryWalker::EndDialog(PlayerId playerId)
{
    if (playerId == NetworkProtocol::UnassignedPlayerId || playerId != speakerId)
    {
        return false;
    }
    speakerId = NetworkProtocol::UnassignedPlayerId;
    speakerNpc.clear();
    return true;
}

void StoryWalker::ForgetLeftSpeaker()
{
    if (!IsMember(speakerId))
    {
        speakerId = NetworkProtocol::UnassignedPlayerId;
        speakerNpc.clear();
    }
}

void StoryWalker::OnMembersChanged()
{
    if (memberIds.empty())
    {
        votes.CancelAll();
    }
    votes.SetMembers(memberIds);
}

// The walker stays where it is (StoryManager keeps it by unique_ptr), so its votes may call it.
void StoryWalker::SetVotesChangedHandler(VotesChangedHandler handler)
{
    votesChangedHandler = std::move(handler);
    votes.SetChangedHandler(
        [this]()
        {
            if (votesChangedHandler)
            {
                votesChangedHandler(*this);
            }
        });
}

void StoryWalker::OnMemberAdded(PlayerId playerId)
{
    if (memberAddedHandler)
    {
        memberAddedHandler(*this, playerId);
    }
}

bool StoryWalker::ChooseStoryTeller(PlayerId preferred, std::span<const PlayerId> alivePlayerIds, std::uint32_t random)
{
    if (!Exists())
    {
        return false;
    }
    std::vector<PlayerId> alive;
    for (const PlayerId playerId : alivePlayerIds)
    {
        if (IsMember(playerId) && std::ranges::find(alive, playerId) == alive.end())
        {
            alive.push_back(playerId);
        }
    }
    const auto isAlive = [&](PlayerId playerId) { return std::ranges::find(alive, playerId) != alive.end(); };
    PlayerId chosen = storyTellerId;
    if (isAlive(preferred))
    {
        chosen = preferred;
    }
    else if (!isAlive(storyTellerId) && !alive.empty())
    {
        chosen = alive[random % alive.size()];
    }
    if (chosen == storyTellerId)
    {
        return false;
    }
    storyTellerId = chosen;
    return true;
}
