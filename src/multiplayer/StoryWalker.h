// StoryWalker.h
//
// Players that follow one story together: one progress of the quests, dialogs, journal and town
// jobs for all of them. Its members are players of the server; one of them is its story teller,
// the "real player" the host's game takes for the story's scripts, cutscenes and dialogs (see
// GameMode::UpdateStoryTeller). Its members' trucks are on its side (GetSide: the belong the
// game's relationships are kept for, VehiclesManager spawns the puppets on it). Its dialogs: one
// at a time; the member who starts one is the dialog's story teller, its speaker, until it ends
// (see DialogsManager).
//
// Two kinds (StoryManager keeps them, every player is a member of at most one):
//  - Caravan: the party; many members share one story (a co-op game: every player of the server).
//  - Loner: one player with an own story (an open world game on a server, OpenWorldMode;
//    prepared only, nothing founds one yet).
//
// The host's game decides; the clients follow the host's. A player that becomes a member gets the
// walker's story (MemberAddedHandler; ShareStory: what of it goes to the player is the walker's
// kind's - a caravan's quests, nothing of a loner's).
// Its votes (GetVotes): its members vote on their own, apart from every other walker's (the host
// counts, VotingManager).

#pragma once

#include "multiplayer/StoryBook.h"
#include "multiplayer/Votes.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"

#include <cstdint>
#include <functional>
#include <span>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

// host: where a walker's story goes to a player (QuestsManager: the quests).
class StorySharing
{
public:
    // The walker's quests for player's quest log.
    virtual void ShareQuests(PlayerId playerId) = 0;

protected:
    ~StorySharing() = default;
};

class StoryWalker
{
public:
    enum class Kind : std::uint8_t
    {
        Caravan,
        Loner,
    };

    // host: player became a member of walker (a caravan: it joined the server, or left its own
    // story): the walker's story is shared with it from here.
    using MemberAddedHandler = std::function<void(StoryWalker& walker, PlayerId playerId)>;
    // host: walker's votes changed (Votes::SetChangedHandler): VotingManager shows and sends them.
    using VotesChangedHandler = std::function<void(StoryWalker& walker)>;

    virtual ~StoryWalker() = default;

    virtual Kind GetKind() const = 0;

    // host: player gets the walker's story for its game through sharing (a member that joined, one
    // that loaded a level anew); the host's own player has it already.
    virtual void ShareStory(PlayerId playerId, StorySharing& sharing) = 0;
    bool Exists() const { return !memberIds.empty(); }

    const std::vector<PlayerId>& GetMembers() const { return memberIds; }
    bool IsMember(PlayerId playerId) const;
    // The story teller now: the member that fired the cutscene playing, while it is a member (host:
    // SetCutsceneTeller), else the chosen one (ChooseStoryTeller).
    PlayerId GetStoryTeller() const { return IsMember(cutsceneTellerId) ? cutsceneTellerId : storyTellerId; }

    // host: the member whose truck fired a cutscene of the story tells it until it ends
    // (CinematicsManager); UnassignedPlayerId: nobody (the chosen story teller again).
    // ChooseStoryTeller goes on choosing the one after it meanwhile.
    void SetCutsceneTeller(PlayerId playerId) { cutsceneTellerId = playerId; }
    PlayerId GetCutsceneTeller() const { return cutsceneTellerId; }

    // The player's side: a co-op game's caravan and every loner (the loners are one faction
    // without a centre) are on it.
    static constexpr int PlayerSide = EngineGame::PlayerBelong;

    // Its members' side (belong).
    int GetSide() const { return side; }
    void SetSide(int newSide) { side = newSide; }

    // The chosen story teller (not the cutscene's): preferred (the host) while it is alive, else the
    // chosen one while it is alive, else the alive member at random % their count. Players that are not members do not
    // count; with nobody alive it stays. True when it changed.
    bool ChooseStoryTeller(PlayerId preferred, std::span<const PlayerId> alivePlayerIds, std::uint32_t random);

    // The member talking with an npc for the walker (UnassignedPlayerId: nobody), and the npc
    // (its object name) its dialog started with.
    PlayerId GetSpeaker() const { return speakerId; }
    const std::string& GetSpeakerNpc() const { return speakerNpc; }

    // May player talk with the npc (named npcName) now? True when nobody talks (it speaks from
    // now on) or it talks already (the dialog goes on, e.g. with another npc). False for a player
    // that is not a member, and while another member talks.
    bool StartDialog(PlayerId playerId, std::string_view npcName);
    // player's dialog ended; true when it was the speaker (nobody talks now).
    bool EndDialog(PlayerId playerId);

    // Called for every player that becomes a member from now on (none: nothing called).
    void SetMemberAddedHandler(MemberAddedHandler handler) { memberAddedHandler = std::move(handler); }
    void SetVotesChangedHandler(VotesChangedHandler handler);

    // The story's quests, quest items, spoken counts and variables (QuestsManager and
    // StoryStateManager keep the caravan's).
    StoryBook& GetBook() { return book; }
    const StoryBook& GetBook() const { return book; }

    // Its members' votes (host: VotingManager starts and counts them).
    Votes& GetVotes() { return votes; }
    const Votes& GetVotes() const { return votes; }

    // "story teller 1 (Bob); members 0 (Alice), 1 (Bob)"
    template <typename NameFunction>
    std::string Describe(NameFunction getName) const;

protected:
    template <typename NameFunction>
    static std::string DescribePlayer(PlayerId playerId, NameFunction getName);

    // A speaker that is not a member (it left, the walker ended) talks no more.
    void ForgetLeftSpeaker();
    // player became a member (the walker is as it will be: its leader, story teller...).
    void OnMemberAdded(PlayerId playerId);
    // Its members changed: its votes count the new ones (none left: every open vote is cancelled).
    void OnMembersChanged();

    PlayerId storyTellerId = NetworkProtocol::UnassignedPlayerId;
    PlayerId cutsceneTellerId = NetworkProtocol::UnassignedPlayerId;  // host: tells the playing cutscene
    std::vector<PlayerId> memberIds;  // in the order they joined
    StoryBook book;
    Votes votes;
    int side = PlayerSide;
    PlayerId speakerId = NetworkProtocol::UnassignedPlayerId;
    std::string speakerNpc;
    MemberAddedHandler memberAddedHandler;
    VotesChangedHandler votesChangedHandler;
};

template <typename NameFunction>
std::string StoryWalker::DescribePlayer(PlayerId playerId, NameFunction getName)
{
    const std::string name = getName(playerId);
    return std::to_string(playerId) + (name.empty() ? std::string() : " (" + name + ")");
}

template <typename NameFunction>
std::string StoryWalker::Describe(NameFunction getName) const
{
    std::string text = "story teller " + DescribePlayer(GetStoryTeller(), getName) + "; members";
    for (const PlayerId memberId : memberIds)
    {
        text += (memberId == memberIds.front() ? " " : ", ") + DescribePlayer(memberId, getName);
    }
    return text;
}
