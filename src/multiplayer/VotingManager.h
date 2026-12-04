// VotingManager.h
//
// Votes in co-op: a system of the mod puts a question to the members of a story walker (ServerVotingManager::
// StartVote, e.g. the cutscene skip) and gets the result. Each walker votes on its own (StoryWalker::GetVotes; Votes
// holds the counting rules), so two caravans may vote at the same time. The server's game decides: it starts and
// counts every vote (ServerVotingManager); a client's player votes through it (ClientVotingManager).
//
// Every member's game shows its walker's votes in the vote popup (ui/VotePopup: the newest open
// vote, Agree / Disagree / Abstain, by the buttons or their keys).

#pragma once

#include "multiplayer/StoryManager.h"
#include "multiplayer/Votes.h"
#include "multiplayer/Session.h"
#include "tools/EngineProtocolScheduler.h"
#include "ui/VotePopup.h"

#include <cstdint>
#include <filesystem>
#include <string>
#include <utility>

class MultiplayerToolsTab;

class VotingManager
{
public:
    explicit VotingManager(Session& session) : session(session) {}
    virtual ~VotingManager() = default;

    // storyManager and scheduler stay (they outlive this). dataDirectory: the extension's folder (the popup's
    // layout); keys: the player's vote keys (null: the defaults). False when the popup has no keys (logged): the
    // votes still count, the player votes by the buttons only.
    bool Start(StoryManager& storyManager, EngineProtocolScheduler& scheduler, const std::filesystem::path& dataDirectory,
               const MultiplayerToolsTab* keys);

    // A level loaded: shown is whether it is played (the popup may show), not the main menu's.
    void SetLevelShown(bool shown) { popup.SetAvailable(shown); }

    // The key the popup names on Agree in a vote about reasonTextId (VotePopup::SetAgreeKeyName).
    void SetAgreeKeyName(std::string reasonTextId, std::string keyName)
    {
        popup.SetAgreeKeyName(std::move(reasonTextId), std::move(keyName));
    }

    // A level is being loaded, or another session starts: no vote is shown.
    virtual void ForgetAll() { popup.SetVotes({}); }

protected:
    // Start's part of the role, before the popup starts.
    virtual void StartRole() {}
    // The local player's choice (the popup).
    virtual void CastLocal([[maybe_unused]] std::uint32_t voteId, [[maybe_unused]] VoteChoice choice) {}

    Session& session;
    StoryManager* storyManager = nullptr;
    EngineProtocolScheduler* scheduler = nullptr;
    VotePopup popup;
};
