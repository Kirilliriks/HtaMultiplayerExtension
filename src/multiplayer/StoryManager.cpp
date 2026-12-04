// StoryManager.cpp

#include "multiplayer/StoryManager.h"

#include <algorithm>
#include <iterator>
#include <utility>

Caravan& StoryManager::AddCaravan(int side)
{
    Caravan& caravan = *caravans.emplace_back(std::make_unique<Caravan>());
    caravan.SetSide(side);
    caravan.SetMemberAddedHandler(memberAddedHandler);
    caravan.SetVotesChangedHandler(votesChangedHandler);
    return caravan;
}

void StoryManager::SetMemberAddedHandler(StoryWalker::MemberAddedHandler handler)
{
    memberAddedHandler = std::move(handler);
    for (const std::unique_ptr<Caravan>& caravan : caravans)
    {
        caravan->SetMemberAddedHandler(memberAddedHandler);
    }
}

void StoryManager::SetVotesChangedHandler(StoryWalker::VotesChangedHandler handler)
{
    votesChangedHandler = std::move(handler);
    for (const std::unique_ptr<Caravan>& caravan : caravans)
    {
        caravan->SetVotesChangedHandler(votesChangedHandler);
    }
    for (const std::unique_ptr<Loner>& loner : loners)
    {
        loner->SetVotesChangedHandler(votesChangedHandler);
    }
}

bool StoryManager::HasCaravan(const Caravan* caravan) const
{
    return std::ranges::any_of(caravans, [&](const std::unique_ptr<Caravan>& own) { return own.get() == caravan; });
}

Caravan* StoryManager::FindCaravan(PlayerId playerId) const
{
    const auto found = std::ranges::find_if(caravans, [&](const std::unique_ptr<Caravan>& caravan)
                                            { return caravan->IsMember(playerId); });
    return found != caravans.end() ? found->get() : nullptr;
}

StoryWalker* StoryManager::FindStory(PlayerId playerId)
{
    return const_cast<StoryWalker*>(std::as_const(*this).FindStory(playerId));
}

const StoryWalker* StoryManager::FindStory(PlayerId playerId) const
{
    if (const Loner* const loner = FindLoner(playerId))
    {
        return loner;
    }
    return FindCaravan(playerId);
}

bool StoryManager::UpdateMembers(Caravan& caravan, std::span<const PlayerId> playerIds)
{
    std::vector<PlayerId> memberIds;
    for (const PlayerId playerId : playerIds)
    {
        const StoryWalker* const story = FindStory(playerId);
        if (story == nullptr || story == &caravan)
        {
            memberIds.push_back(playerId);
        }
    }
    return caravan.UpdateMembers(memberIds);
}

bool StoryManager::RemoveLeftPlayers(std::span<const PlayerId> playerIds)
{
    std::erase_if(loners, [&](const std::unique_ptr<Loner>& loner)
                  { return std::ranges::find(playerIds, loner->GetPlayer()) == playerIds.end(); });
    bool changed = false;
    for (const std::unique_ptr<Caravan>& caravan : caravans)
    {
        if (!caravan->Exists())
        {
            continue;  // not founded yet, or the host's not written yet
        }
        std::vector<PlayerId> staying;
        std::ranges::copy_if(caravan->GetMembers(), std::back_inserter(staying), [&](PlayerId memberId)
                             { return std::ranges::find(playerIds, memberId) != playerIds.end(); });
        if (staying.size() != caravan->GetMembers().size())
        {
            changed = caravan->UpdateMembers(staying) || changed;
        }
    }
    return changed;
}

bool StoryManager::FoundLoner(PlayerId playerId)
{
    if (FindLoner(playerId) != nullptr)
    {
        return false;
    }
    if (Caravan* const caravan = FindCaravan(playerId))
    {
        std::vector<PlayerId> staying = caravan->GetMembers();
        std::erase(staying, playerId);
        caravan->UpdateMembers(staying);
    }
    auto loner = std::make_unique<Loner>();
    loner->SetVotesChangedHandler(votesChangedHandler);
    loner->Found(playerId);
    loners.push_back(std::move(loner));
    return true;
}

void StoryManager::Disband()
{
    for (const std::unique_ptr<Caravan>& caravan : caravans)
    {
        caravan->Disband();
        caravan->GetBook().Clear();
    }
    caravans.clear();
    loners.clear();
}

Loner* StoryManager::FindLoner(PlayerId playerId) const
{
    const auto found = std::ranges::find_if(loners, [&](const std::unique_ptr<Loner>& loner)
                                            { return loner->GetPlayer() == playerId; });
    return found != loners.end() ? found->get() : nullptr;
}
