// StoryManager.h
//
// The stories of a game (StoryWalker): the caravans, each with members that share one story,
// and the loners, each with an own story. Every player of the server follows at most one: a
// loner's player is in no caravan, a caravan's member in no other caravan.
//
// A co-op game (GameMode) has one caravan, every player its member. A server's open world
// game (OpenWorldMode, not implemented yet) may have many caravans and loners; nothing founds
// a loner yet.
//
// host: it decides (UpdateMembers, RemoveLeftPlayers), and a player that becomes a member gets the
// story (SetMemberAddedHandler); client: a caravan is the host's (Caravan::SetState).

#pragma once

#include "multiplayer/Caravan.h"
#include "multiplayer/Loner.h"

#include <memory>
#include <span>
#include <vector>

class StoryManager
{
public:
    // A new caravan on side (StoryWalker::GetSide), with no member yet: the host founds it
    // (Caravan::Found), a client writes the host's into it (Caravan::SetState). It stays where it
    // is until it ends (Disband).
    Caravan& AddCaravan(int side);

    // host: every caravan, now and later, calls handler for each player that joins it
    // (StoryWalker::SetMemberAddedHandler; a loner's player has its own story from the start).
    void SetMemberAddedHandler(StoryWalker::MemberAddedHandler handler);
    // host: every walker, now and later, calls handler when its votes change
    // (StoryWalker::SetVotesChangedHandler).
    void SetVotesChangedHandler(StoryWalker::VotesChangedHandler handler);
    bool HasCaravan(const Caravan* caravan) const;
    const std::vector<std::unique_ptr<Caravan>>& GetCaravans() const { return caravans; }

    // The caravan player is a member of; nullptr: none.
    Caravan* FindCaravan(PlayerId playerId) const;

    // The story player follows: its loner, else its caravan; nullptr: none.
    StoryWalker* FindStory(PlayerId playerId);
    const StoryWalker* FindStory(PlayerId playerId) const;

    // host: caravan's members are these players, except the ones that follow another story (a
    // loner, another caravan) (Caravan::UpdateMembers). True when its members changed.
    bool UpdateMembers(Caravan& caravan, std::span<const PlayerId> playerIds);

    // host: these are the server's players: a loner whose player left ends, every caravan loses
    // the members that left. True when a caravan's members changed.
    bool RemoveLeftPlayers(std::span<const PlayerId> playerIds);

    // player gets an own story on the player's side (StoryWalker::PlayerSide), out of its caravan
    // (it leaves it at once). False when it has one already.
    bool FoundLoner(PlayerId playerId);
    const std::vector<std::unique_ptr<Loner>>& GetLoners() const { return loners; }

    // All stories end (the server is closed, the client left it): every caravan and loner
    // ends, with the quests in their books.
    void Disband();

private:
    Loner* FindLoner(PlayerId playerId) const;

    std::vector<std::unique_ptr<Caravan>> caravans;
    std::vector<std::unique_ptr<Loner>> loners;
    StoryWalker::MemberAddedHandler memberAddedHandler;
    StoryWalker::VotesChangedHandler votesChangedHandler;
};
