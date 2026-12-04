// Caravan.cpp

#include "multiplayer/Caravan.h"

#include <algorithm>
#include <vector>

void Caravan::Found(PlayerId founder)
{
    leaderId = founder;
    storyTellerId = founder;
    memberIds = {founder};
    OnMembersChanged();
    // a member as every other: a dedicated server's founder is a client, which loads the level
    // fresh and gets the story from the host (a host founding it with its own player shares nothing)
    OnMemberAdded(founder);
}

void Caravan::Disband()
{
    leaderId = NetworkProtocol::UnassignedPlayerId;
    storyTellerId = NetworkProtocol::UnassignedPlayerId;
    cutsceneTellerId = NetworkProtocol::UnassignedPlayerId;
    memberIds.clear();
    ForgetLeftSpeaker();
    OnMembersChanged();
}

bool Caravan::UpdateMembers(std::span<const PlayerId> playerIds)
{
    if (!Exists())
    {
        return false;
    }
    const std::size_t erased = std::erase_if(memberIds, [&](PlayerId memberId)
                                             { return std::ranges::find(playerIds, memberId) == playerIds.end(); });
    std::vector<PlayerId> added;
    for (const PlayerId playerId : playerIds)
    {
        if (!IsMember(playerId))
        {
            memberIds.push_back(playerId);
            added.push_back(playerId);
        }
    }
    const bool changed = erased > 0 || !added.empty();
    if (memberIds.empty())
    {
        Disband();
        return changed;
    }
    if (changed)
    {
        OnMembersChanged();
    }
    if (!IsMember(leaderId))
    {
        leaderId = memberIds.front();
    }
    if (!IsMember(storyTellerId))
    {
        storyTellerId = leaderId;
    }
    ForgetLeftSpeaker();
    for (const PlayerId playerId : added)
    {
        OnMemberAdded(playerId);
    }
    return changed;
}

bool Caravan::HandOverLeadership(PlayerId from, PlayerId to)
{
    if (!Exists() || from != leaderId || to == leaderId || !IsMember(to))
    {
        return false;
    }
    leaderId = to;
    return true;
}

CaravanState Caravan::GetState() const
{
    return {leaderId, GetStoryTeller(), memberIds};  // a cutscene's story teller while it plays
}

void Caravan::SetState(const CaravanState& state)
{
    const auto isMember = [&](std::uint8_t playerId)
    { return std::ranges::find(state.memberIds, playerId) != state.memberIds.end(); };
    if (state.memberIds.empty() || !isMember(state.leaderId) || !isMember(state.storyTellerId))
    {
        Disband();  // not a caravan
        return;
    }
    leaderId = state.leaderId;
    storyTellerId = state.storyTellerId;
    memberIds = state.memberIds;
    ForgetLeftSpeaker();
    OnMembersChanged();
}
