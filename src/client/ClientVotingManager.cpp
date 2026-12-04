// ClientVotingManager.cpp

#include "client/ClientVotingManager.h"

#include "logging/Log.h"

void ClientVotingManager::StartRole()
{
    clientSession.SetServerVotesHandler([this](const std::vector<SharedVote>& votes) { popup.SetVotes(votes); });
}

void ClientVotingManager::CastLocal(std::uint32_t voteId, VoteChoice choice)
{
    if (!session.IsStarted())
    {
        return;
    }
    if (!clientSession.CastVote(voteId, choice))
    {
        Log::Write("votes: the choice in vote {} not sent (too many wait for the host)", voteId);
    }
}
