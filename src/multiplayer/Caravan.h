// Caravan.h
//
// The caravan: the players who play together (a party, as in an MMORPG), one story for all of
// them (a StoryWalker: synced quests, dialogs, journal and town jobs). It has a leader and a
// story teller, each one of its members. "Caravan" is the party, not the game's caravan objects.
//
// The leadership is not for good: the leader may give it to another member
// (HandOverLeadership), and when the leader leaves, the first member leads.
//
// The story teller is the member the host's game takes as "the real player" for the level's
// scripts and cutscenes (its truck is the game's player truck there, see
// GameMode::UpdateStoryTeller). The founder (the host) tells the story while its truck
// lives; when it is destroyed a random living member takes over (ChooseStoryTeller), and the
// host again once its truck lives again. A story teller that leaves: the leader, until the next
// choice.
//
// In a co-op game (GameMode) the host's game founds it when it starts hosting: the host
// is its first member and its leader. Every player the host has (joining, playing, a destroyed
// truck) is a member, from when the host first hears of it until it leaves the server
// (UpdateMembers); each new member gets the caravan's story (the member added handler,
// ShareStory: its quests; the host's co-op game only). The clients follow the host's caravan
// (SetState from the host's CaravanState). In a free game on a server (OpenWorldMode, not
// written yet) a player will found one there, and players with an own story are Loners
// (StoryManager).

#pragma once

#include "multiplayer/StoryWalker.h"
#include "network/CaravanState.h"

#include <span>
#include <string>

class Caravan final : public StoryWalker
{
public:
    Kind GetKind() const override { return Kind::Caravan; }

    // The members follow one story: a member gets the caravan's quests.
    void ShareStory(PlayerId playerId, StorySharing& sharing) override { sharing.ShareQuests(playerId); }

    // A new caravan with founder as its only member, its leader and its story teller.
    void Found(PlayerId founder);
    // The caravan ends (the server is closed, the client left it).
    void Disband();

    // The members are these players: new ones join at the end (each one then goes to the member
    // added handler), the others leave. True when it changed. A leader that left: the first
    // member leads.
    bool UpdateMembers(std::span<const PlayerId> playerIds);

    // The leader (from) gives the leadership to another member (to). False, and nothing changes,
    // when from does not lead or to is not another member.
    bool HandOverLeadership(PlayerId from, PlayerId to);

    PlayerId GetLeader() const { return leaderId; }

    // As the host's game has it (CaravanState messages), and a client's copy of the host's.
    CaravanState GetState() const;
    void SetState(const CaravanState& state);

    // "leader 0 (Alice); story teller 1 (Bob); members 0 (Alice), 1 (Bob)"
    template <typename NameFunction>
    std::string Describe(NameFunction getName) const;

private:
    PlayerId leaderId = NetworkProtocol::UnassignedPlayerId;
};

template <typename NameFunction>
std::string Caravan::Describe(NameFunction getName) const
{
    if (!Exists())
    {
        return "no caravan";
    }
    return "leader " + DescribePlayer(leaderId, getName) + "; " + StoryWalker::Describe(getName);
}
