// ServerVotingManager.h
//
// The server's votes (VotingManager): it starts and counts every vote, takes the clients' choices (VoteCast; a choice
// in a vote of another walker, or of no open vote, does not count) and gives each client the votes of its walker
// (VoteState, when they change). An ended vote stays on the screen for ResultShownSeconds (passed / failed), then it
// goes.
//
// Nothing is polled: a walker's votes tell their change at once (StoryManager::SetVotesChangedHandler), and the
// server then runs the ended votes' handlers and gives the votes to the members; a client's choice is counted when
// it arrives (session SetVoteCastHandler). An ended vote's result goes ResultShownSeconds after its end (an
// EngineProtocolScheduler timer).

#pragma once

#include "multiplayer/VotingManager.h"
#include "server/ServerSession.h"

#include <map>

class ServerVotingManager final : public VotingManager
{
public:
    explicit ServerVotingManager(ServerSession& session) : VotingManager(session), serverSession(session) {}

    static constexpr double ResultShownSeconds = 3.0;

    // A new vote of walker's members about reasonTextId (shown with reasonArguments: at most two, each game in its
    // own language); starter (a member; UnassignedPlayerId: nobody) agrees at once; the members in nonVoters neither
    // count in it nor see it. handler gets its result once (Passed, Failed, Cancelled), as soon as it is decided
    // (may be inside this call). Its id, 0 when it could not start (no session, no member votes).
    std::uint32_t StartVote(StoryWalker& walker, std::string reasonTextId, std::vector<std::string> reasonArguments,
                            VoteThreshold threshold, PlayerId starter, Votes::ResultHandler handler,
                            std::vector<PlayerId> nonVoters = {});

    // A member's choice in that vote of its walker, as if it came from its game. False when it does not count.
    bool Cast(PlayerId playerId, std::uint32_t voteId, VoteChoice choice);

    // Its system ends the vote (Cancelled). False when it is not open.
    bool Cancel(StoryWalker& walker, std::uint32_t voteId);
    // player votes no more in that open vote of walker (Votes::LeaveOut). False when it did not.
    bool LeaveOut(StoryWalker& walker, std::uint32_t voteId, PlayerId playerId);
    // Its system ends the vote as lost (Failed), whatever the choices so far. False when it is not open.
    bool Fail(StoryWalker& walker, std::uint32_t voteId);
    // Every walker's open votes about reasonTextId end (Cancelled).
    void CancelVotes(std::string_view reasonTextId);

    // Every open vote is cancelled too (its handler is told at once), and the clients' votes cleared.
    void ForgetAll() override;

private:
    void StartRole() override;
    // walker's votes changed: the ended ones' handlers, the votes to every client (each its own walker's).
    void OnVotesChanged(StoryWalker& walker);
    std::vector<StoryWalker*> GetWalkers() const;

    ServerSession& serverSession;
    // vote id -> the timer that takes its result off (ResultShownSeconds after its end)
    std::map<std::uint32_t, EngineProtocolScheduler::Handle> endedVotes;
};
