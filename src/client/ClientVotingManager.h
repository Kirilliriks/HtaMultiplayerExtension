// ClientVotingManager.h
//
// A client's votes (VotingManager): its popup shows the votes of its walker as the server sends them (session
// SetServerVotesHandler), and its player's choice goes to the server, which counts it.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/VotingManager.h"

class ClientVotingManager final : public VotingManager
{
public:
    explicit ClientVotingManager(ClientSession& session) : VotingManager(session), clientSession(session) {}

private:
    void StartRole() override;
    void CastLocal(std::uint32_t voteId, VoteChoice choice) override;

    ClientSession& clientSession;
};
