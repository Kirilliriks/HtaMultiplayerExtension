// ServerVotingManager.cpp

#include "server/ServerVotingManager.h"

#include "logging/Log.h"

#include <algorithm>
#include <memory>
#include <string>
#include <utility>

namespace
{
    const char* DescribeResult(VoteResult result)
    {
        switch (result)
        {
        case VoteResult::Passed:
            return "passed";
        case VoteResult::Failed:
            return "failed";
        case VoteResult::Cancelled:
            return "cancelled";
        case VoteResult::Open:
            break;
        }
        return "open";
    }

    const char* DescribeChoice(VoteChoice choice)
    {
        switch (choice)
        {
        case VoteChoice::Agree:
            return "agrees";
        case VoteChoice::Disagree:
            return "disagrees";
        case VoteChoice::Abstain:
            return "abstains";
        case VoteChoice::None:
            break;
        }
        return "takes its vote back";
    }
}

void ServerVotingManager::StartRole()
{
    serverSession.SetVoteCastHandler([this](const ReceivedVoteCast& received)
                                     { Cast(received.playerId, received.cast.voteId, received.cast.choice); });
    storyManager->SetVotesChangedHandler([this](StoryWalker& walker) { OnVotesChanged(walker); });
}

std::uint32_t ServerVotingManager::StartVote(StoryWalker& walker, std::string reasonTextId,
                                             std::vector<std::string> reasonArguments, VoteThreshold threshold,
                                             PlayerId starter, Votes::ResultHandler handler,
                                             std::vector<PlayerId> nonVoters)
{
    if (!session.IsStarted())
    {
        return 0;
    }
    // an AFK member neither counts in it nor blocks it
    for (const PlayerId memberId : walker.GetMembers())
    {
        if (memberId != starter && session.IsPlayerAfk(memberId) && std::ranges::find(nonVoters, memberId) == nonVoters.end())
        {
            nonVoters.push_back(memberId);
        }
    }
    Log::Write("votes: '{}' asked ({} of {} members{}{})", reasonTextId, threshold == VoteThreshold::All ? "all" : "half",
               walker.GetMembers().size() - nonVoters.size(),
               nonVoters.empty() ? std::string() : ", " + std::to_string(nonVoters.size()) + " not voting",
               starter != NetworkProtocol::UnassignedPlayerId ? ", player " + std::to_string(starter) + " agrees"
                                                              : std::string());
    const std::uint32_t voteId = walker.GetVotes().Start(std::move(reasonTextId), std::move(reasonArguments),
                                                         threshold, starter, std::move(handler), std::move(nonVoters));
    if (voteId != 0)
    {
        Log::Write("votes: vote {} started", voteId);
    }
    else
    {
        Log::Write("votes: no vote started (no member votes)");
    }
    return voteId;
}

bool ServerVotingManager::Cast(PlayerId playerId, std::uint32_t voteId, VoteChoice choice)
{
    StoryWalker* const walker = storyManager != nullptr ? storyManager->FindStory(playerId) : nullptr;
    if (walker == nullptr || !walker->GetVotes().IsOpen(voteId))
    {
        Log::Write("votes: player {}'s choice in vote {} does not count (not an open vote of its walker)", playerId,
                   voteId);
        return false;
    }
    Log::Write("votes: player {} {} in vote {}", playerId, DescribeChoice(choice), voteId);
    return walker->GetVotes().Cast(voteId, playerId, choice);
}

bool ServerVotingManager::LeaveOut(StoryWalker& walker, std::uint32_t voteId, PlayerId playerId)
{
    const bool left = walker.GetVotes().LeaveOut(voteId, playerId);
    if (left)
    {
        Log::Write("votes: player {} no longer votes in vote {}", playerId, voteId);
    }
    return left;
}

bool ServerVotingManager::Cancel(StoryWalker& walker, std::uint32_t voteId)
{
    return walker.GetVotes().Cancel(voteId);
}

bool ServerVotingManager::Fail(StoryWalker& walker, std::uint32_t voteId)
{
    return walker.GetVotes().Fail(voteId);
}

void ServerVotingManager::CancelVotes(std::string_view reasonTextId)
{
    for (StoryWalker* const walker : GetWalkers())
    {
        while (const std::uint32_t voteId = walker->GetVotes().FindOpen(reasonTextId))
        {
            walker->GetVotes().Cancel(voteId);  // its walker tells the change (OnVotesChanged: logged)
        }
    }
}

void ServerVotingManager::OnVotesChanged(StoryWalker& walker)
{
    if (!session.IsStarted())
    {
        return;
    }
    // taken before the handlers run: a handler may start the next vote (this runs again then)
    for (Votes::Finished& finished : walker.GetVotes().TakeFinished())
    {
        const std::uint32_t voteId = finished.voteId;
        endedVotes[voteId] = scheduler->RunAfter(ResultShownSeconds, [this, voteId] {
            endedVotes.erase(voteId);
            for (StoryWalker* const walker : GetWalkers())
            {
                walker->GetVotes().Remove(voteId);  // its walker tells the change (OnVotesChanged)
            }
        });
        Log::Write("votes: vote {} {}", finished.voteId, DescribeResult(finished.result));
        if (finished.handler)
        {
            finished.handler(finished.voteId, finished.result);
        }
    }
    // every client, also one without a truck yet (not among the remote players, which come with a
    // truck's state): a member that left this walker gets its new walker's votes (or none)
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        const StoryWalker* const own = storyManager->FindStory(playerId);
        serverSession.SetClientVotes(playerId, own != nullptr ? own->GetVotes().Describe(playerId) : std::vector<SharedVote>());
    }
}

std::vector<StoryWalker*> ServerVotingManager::GetWalkers() const
{
    std::vector<StoryWalker*> walkers;
    if (storyManager == nullptr)
    {
        return walkers;
    }
    for (const std::unique_ptr<Caravan>& caravan : storyManager->GetCaravans())
    {
        walkers.push_back(caravan.get());
    }
    for (const std::unique_ptr<Loner>& loner : storyManager->GetLoners())
    {
        walkers.push_back(loner.get());
    }
    return walkers;
}

void ServerVotingManager::ForgetAll()
{
    for (StoryWalker* const walker : GetWalkers())
    {
        walker->GetVotes().CancelAll();  // its handlers are told (OnVotesChanged)
        walker->GetVotes().Clear();
    }
    for (auto& [voteId, timer] : endedVotes)
    {
        scheduler->Cancel(timer);
    }
    endedVotes.clear();
    if (session.IsStarted())
    {
        for (const PlayerId playerId : session.GetPlayerIds())
        {
            serverSession.SetClientVotes(playerId, {});
        }
    }
    VotingManager::ForgetAll();
}
