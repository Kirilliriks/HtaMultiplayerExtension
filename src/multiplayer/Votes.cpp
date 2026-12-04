// Votes.cpp

#include "multiplayer/Votes.h"

#include <algorithm>
#include <utility>

void Votes::SetMembers(std::span<const PlayerId> memberIds)
{
    members.assign(memberIds.begin(), memberIds.end());
    for (Vote& vote : votes)
    {
        if (vote.result == VoteResult::Open)
        {
            std::erase_if(vote.choices, [this](const auto& choice) { return !IsMember(choice.first); });
            Decide(vote);
        }
    }
    if (!votes.empty())
    {
        Changed();
    }
}

std::uint32_t Votes::Start(std::string reasonTextId, std::vector<std::string> reasonArguments,
                           VoteThreshold threshold, PlayerId starter, ResultHandler handler,
                           std::vector<PlayerId> nonVoters)
{
    if (std::ranges::all_of(members, [&](PlayerId memberId)
                            { return std::ranges::find(nonVoters, memberId) != nonVoters.end(); }))
    {
        return 0;
    }
    if (++lastVoteId == 0)
    {
        ++lastVoteId;
    }
    if (reasonArguments.size() > NetworkProtocol::MaximumVoteArguments)
    {
        reasonArguments.resize(NetworkProtocol::MaximumVoteArguments);
    }
    Vote& vote = votes.emplace_back();
    vote.id = lastVoteId;
    vote.reasonTextId = std::move(reasonTextId);
    vote.reasonArguments = std::move(reasonArguments);
    vote.threshold = threshold;
    vote.handler = std::move(handler);
    vote.nonVoters = std::move(nonVoters);
    if (IsVoter(vote, starter))
    {
        vote.choices[starter] = VoteChoice::Agree;
    }
    Decide(vote);  // a caravan of one: passed at once
    Changed();
    return vote.id;
}

bool Votes::Cast(std::uint32_t voteId, PlayerId playerId, VoteChoice choice)
{
    Vote* const vote = Find(voteId);
    if (vote == nullptr || vote->result != VoteResult::Open || !IsVoter(*vote, playerId))
    {
        return false;
    }
    if (choice == VoteChoice::None)
    {
        vote->choices.erase(playerId);
    }
    else
    {
        vote->choices[playerId] = choice;
    }
    Decide(*vote);
    Changed();
    return true;
}

bool Votes::LeaveOut(std::uint32_t voteId, PlayerId playerId)
{
    Vote* const vote = Find(voteId);
    if (vote == nullptr || vote->result != VoteResult::Open || !IsVoter(*vote, playerId))
    {
        return false;
    }
    vote->nonVoters.push_back(playerId);
    vote->choices.erase(playerId);
    Decide(*vote);
    Changed();
    return true;
}

bool Votes::Cancel(std::uint32_t voteId)
{
    Vote* const vote = Find(voteId);
    if (vote == nullptr || vote->result != VoteResult::Open)
    {
        return false;
    }
    vote->result = VoteResult::Cancelled;
    finished.push_back({vote->id, vote->result, std::move(vote->handler)});
    Changed();
    return true;
}

bool Votes::Fail(std::uint32_t voteId)
{
    Vote* const vote = Find(voteId);
    if (vote == nullptr || vote->result != VoteResult::Open)
    {
        return false;
    }
    vote->result = VoteResult::Failed;
    finished.push_back({vote->id, vote->result, std::move(vote->handler)});
    Changed();
    return true;
}

void Votes::CancelAll()
{
    bool cancelled = false;
    for (Vote& vote : votes)
    {
        if (vote.result == VoteResult::Open)
        {
            vote.result = VoteResult::Cancelled;
            finished.push_back({vote.id, vote.result, std::move(vote.handler)});
            cancelled = true;
        }
    }
    if (cancelled)
    {
        Changed();
    }
}

std::vector<Votes::Finished> Votes::TakeFinished()
{
    std::vector<Finished> taken;
    std::swap(taken, finished);
    return taken;
}

void Votes::Remove(std::uint32_t voteId)
{
    if (std::erase_if(votes, [voteId](const Vote& vote) { return vote.id == voteId; }) != 0)
    {
        Changed();
    }
}

void Votes::Clear()
{
    votes.clear();
    finished.clear();
}

bool Votes::IsOpen(std::uint32_t voteId) const
{
    const Vote* const vote = Find(voteId);
    return vote != nullptr && vote->result == VoteResult::Open;
}

std::uint32_t Votes::FindOpen(std::string_view reasonTextId) const
{
    for (auto vote = votes.rbegin(); vote != votes.rend(); ++vote)
    {
        if (vote->result == VoteResult::Open && vote->reasonTextId == reasonTextId)
        {
            return vote->id;
        }
    }
    return 0;
}

std::vector<SharedVote> Votes::Describe(PlayerId viewerId) const
{
    std::vector<SharedVote> described;
    for (const Vote& vote : votes)
    {
        if (std::ranges::find(vote.nonVoters, viewerId) != vote.nonVoters.end())
        {
            continue;
        }
        const Count count = CountVotes(vote);
        SharedVote& shared = described.emplace_back();
        shared.id = vote.id;
        shared.reasonTextId = vote.reasonTextId;
        shared.reasonArguments = vote.reasonArguments;
        shared.threshold = vote.threshold;
        shared.agree = static_cast<std::uint8_t>(std::min(count.agree, 255u));
        shared.disagree = static_cast<std::uint8_t>(std::min(count.disagree, 255u));
        shared.abstain = static_cast<std::uint8_t>(std::min(count.abstain, 255u));
        shared.voters = static_cast<std::uint8_t>(std::min(count.GetVoters(), 255u));
        shared.result = vote.result;
        const auto own = vote.choices.find(viewerId);
        shared.ownChoice = own != vote.choices.end() ? own->second : VoteChoice::None;
    }
    return described;
}

Votes::Count Votes::CountVotes(const Vote& vote) const
{
    Count count;
    for (const PlayerId memberId : members)
    {
        if (!IsVoter(vote, memberId))
        {
            continue;
        }
        const auto choice = vote.choices.find(memberId);
        switch (choice != vote.choices.end() ? choice->second : VoteChoice::None)
        {
        case VoteChoice::Agree:
            ++count.agree;
            break;
        case VoteChoice::Disagree:
            ++count.disagree;
            break;
        case VoteChoice::Abstain:
            ++count.abstain;
            break;
        case VoteChoice::None:
            ++count.undecided;
            break;
        }
    }
    return count;
}

// Ends an open vote whose result cannot change. The undecided may still agree,
// disagree or abstain (an Abstain lowers the voters): it passes now when it passes even if every
// undecided disagrees, and fails now when it fails even if every undecided agrees.
void Votes::Decide(Vote& vote)
{
    if (vote.result != VoteResult::Open)
    {
        return;
    }
    const Count count = CountVotes(vote);
    const unsigned voters = count.GetVoters();
    bool passed = false;
    bool failed = false;
    if (voters == 0)
    {
        failed = true;  // everyone abstained (or nobody left)
    }
    else if (vote.threshold == VoteThreshold::Half)
    {
        passed = count.agree * 2 > voters;  // more than half: a tie fails
        failed = (count.agree + count.undecided) * 2 <= voters;
    }
    else
    {
        passed = count.undecided == 0 && count.disagree == 0 && count.agree > 0;
        failed = count.disagree > 0;
    }
    if (passed || failed)
    {
        vote.result = passed ? VoteResult::Passed : VoteResult::Failed;
        finished.push_back({vote.id, vote.result, std::move(vote.handler)});
    }
}

Votes::Vote* Votes::Find(std::uint32_t voteId)
{
    const auto found = std::ranges::find_if(votes, [voteId](const Vote& vote) { return vote.id == voteId; });
    return found != votes.end() ? &*found : nullptr;
}

const Votes::Vote* Votes::Find(std::uint32_t voteId) const
{
    const auto found = std::ranges::find_if(votes, [voteId](const Vote& vote) { return vote.id == voteId; });
    return found != votes.end() ? &*found : nullptr;
}

bool Votes::IsMember(PlayerId playerId) const
{
    return std::ranges::find(members, playerId) != members.end();
}

void Votes::Changed() const
{
    if (changedHandler)
    {
        changedHandler();
    }
}
