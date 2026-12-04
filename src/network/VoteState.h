// VoteState.h
//
// A vote of a story walker (multiplayer/Votes.h) as every member's game sees it: what it is about (a
// text id and its arguments: each game shows it in its own language), how many agree, disagree
// and abstain, and how it ended. The host counts; the clients get the votes of their walker
// (VoteState messages) and send their own choice (VoteCast).

#pragma once

#include <cstdint>
#include <string>
#include <vector>

// A member's choice. An Abstain leaves the vote: the member is not counted.
enum class VoteChoice : std::uint8_t
{
    None = 0,  // not voted yet
    Agree = 1,
    Disagree = 2,
    Abstain = 3,
};

// When a vote passes.
enum class VoteThreshold : std::uint8_t
{
    Half = 0,  // more than half of the voters agree
    All = 1,   // every voter agrees
};

enum class VoteResult : std::uint8_t
{
    Open = 0,
    Passed = 1,
    Failed = 2,
    Cancelled = 3,  // its system ended it (e.g. the cutscene it was about ended by itself)
};

struct SharedVote
{
    std::uint32_t id = 0;
    std::string reasonTextId;                // e.g. "ep_mp_VoteSkipCinematic"
    std::vector<std::string> reasonArguments;  // its %1s, %2s
    VoteThreshold threshold = VoteThreshold::Half;
    std::uint8_t agree = 0;
    std::uint8_t disagree = 0;
    std::uint8_t abstain = 0;
    std::uint8_t voters = 0;  // the members counted: not abstaining (agree + disagree + not voted yet)
    VoteResult result = VoteResult::Open;
    VoteChoice ownChoice = VoteChoice::None;  // the receiving player's

    bool operator==(const SharedVote&) const = default;
};

// VoteCast: a client's player's choice in one of its walker's votes.
struct VoteCast
{
    std::uint32_t voteId = 0;
    VoteChoice choice = VoteChoice::None;
};
