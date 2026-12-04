// Votes.h
//
// The votes of one story walker (StoryWalker::GetVotes): each walker votes on its own, so two
// caravans may vote at the same time. A system of the mod starts a vote
// (VotingManager::StartVote, e.g. the cutscene skip) and gets its result.
//
// The voters are the walker's members (SetMembers: the walker gives them whenever they change; a
// member that leaves is not counted, a new one may vote), but those a vote leaves out
// when it starts (nonVoters: e.g. the members without a truck in a cutscene skip vote): they
// neither count in it nor see it. Every voter agrees, disagrees
// or abstains, and may change its choice while the vote is open; an Abstain leaves the vote (the
// voter is not counted). The thresholds:
//   Half: passes once more than half of the voters agree (a tie fails: with 2 voters both agree);
//   All:  passes once every voter agrees.
// A vote ends as soon as its result cannot change: passed (enough agree whatever the
// others do), failed (it cannot pass whatever the others do; nobody counted: failed
// too), or cancelled by its system. A vote has no time limit.
//
// Every change (a vote started, a choice, a result, the members, a vote removed) is told at once
// to the changed handler (SetChangedHandler: the walker's, then VotingManager's), so nothing has
// to look for changes every tick.
//
// The host's game counts (VotingManager); a client's walker has no votes (its game shows the
// host's, SharedVote). Nothing here touches the game: the logic only.

#pragma once

#include "network/NetworkProtocol.h"
#include "network/VoteState.h"

#include <algorithm>
#include <cstdint>
#include <functional>
#include <map>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class Votes
{
public:
    using ResultHandler = std::function<void(std::uint32_t voteId, VoteResult result)>;

    // A vote that ended since the last TakeFinished, with its handler (to be called once).
    struct Finished
    {
        std::uint32_t voteId = 0;
        VoteResult result = VoteResult::Open;
        ResultHandler handler;
    };

    using ChangedHandler = std::function<void()>;

    // Told at once whenever the votes change (not by Clear).
    void SetChangedHandler(ChangedHandler handler) { changedHandler = std::move(handler); }

    // The walker's members: the voters of every open vote from now on (it counts again).
    void SetMembers(std::span<const PlayerId> memberIds);

    // A new open vote about reasonTextId (shown with reasonArguments, at most
    // NetworkProtocol::MaximumVoteArguments); starter (UnassignedPlayerId: nobody), when a voter,
    // agrees at once; the members in nonVoters do not vote in it. Its id: unique in this game
    // (never 0); 0 when no member votes. handler (may be empty) gets its result once it ends
    // (TakeFinished).
    std::uint32_t Start(std::string reasonTextId, std::vector<std::string> reasonArguments, VoteThreshold threshold,
                        PlayerId starter, ResultHandler handler, std::vector<PlayerId> nonVoters = {});

    // player's choice in that vote (None takes it back). False when the vote is not open or the
    // player does not vote in it.
    bool Cast(std::uint32_t voteId, PlayerId playerId, VoteChoice choice);
    // player votes no more in that open vote (its choice dropped, as a member that leaves): the others
    // decide. False when the vote is not open or player does not vote in it.
    bool LeaveOut(std::uint32_t voteId, PlayerId playerId);

    // Its system ends the vote (Cancelled). False when it is not open.
    bool Cancel(std::uint32_t voteId);
    // Its system ends the vote as lost (Failed), whatever the choices so far. False when it is not open.
    bool Fail(std::uint32_t voteId);
    // Every open vote is cancelled (the walker ends).
    void CancelAll();

    // The votes that ended since the last call, each once.
    std::vector<Finished> TakeFinished();

    // An ended vote stops being shown (VotingManager: a few seconds after its end).
    void Remove(std::uint32_t voteId);
    // All votes end, none waiting in TakeFinished either (their handlers are not called; the
    // changed handler is not told).
    void Clear();

    bool IsOpen(std::uint32_t voteId) const;
    // The newest open vote about reasonTextId, 0 when none.
    std::uint32_t FindOpen(std::string_view reasonTextId) const;

    // The votes (open, and ended ones not removed yet) as viewer's game shows them, oldest first;
    // not those viewer does not vote in.
    std::vector<SharedVote> Describe(PlayerId viewerId) const;

private:
    struct Vote
    {
        std::uint32_t id = 0;
        std::string reasonTextId;
        std::vector<std::string> reasonArguments;
        VoteThreshold threshold = VoteThreshold::Half;
        std::map<PlayerId, VoteChoice> choices;  // members that voted
        std::vector<PlayerId> nonVoters;         // members it leaves out
        VoteResult result = VoteResult::Open;
        ResultHandler handler;
    };

    struct Count
    {
        unsigned agree = 0;
        unsigned disagree = 0;
        unsigned abstain = 0;
        unsigned undecided = 0;  // members that did not vote yet

        unsigned GetVoters() const { return agree + disagree + undecided; }
    };

    Count CountVotes(const Vote& vote) const;
    void Decide(Vote& vote);
    Vote* Find(std::uint32_t voteId);
    const Vote* Find(std::uint32_t voteId) const;
    bool IsMember(PlayerId playerId) const;
    bool IsVoter(const Vote& vote, PlayerId playerId) const
    {
        return IsMember(playerId) && std::ranges::find(vote.nonVoters, playerId) == vote.nonVoters.end();
    }
    void Changed() const;

    ChangedHandler changedHandler;
    std::vector<PlayerId> members;
    std::vector<Vote> votes;  // oldest first
    std::vector<Finished> finished;
    static inline std::uint32_t lastVoteId = 0;  // every walker's
};
