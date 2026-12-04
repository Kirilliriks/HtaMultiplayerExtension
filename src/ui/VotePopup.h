// VotePopup.h
//
// The vote popup (ui\votewnd.xml), at the top centre of the screen while the player's story
// walker votes (VotingManager), in the game's look (the chat line's panel):
//
//     Vote: Skip the cutscene
//     For: 2   Against: 0
//     [ Agree (Esc) ]  [ Disagree (F6) ]        [ Abstain (F9) ]
//
// A vote reason may name another key on the Agree button (SetAgreeKeyName: the cutscene skip vote
// shows Esc, the skip key that agrees in it); otherwise it shows the vote-agree key.
//
// It shows the newest open vote (else the newest that ended a moment ago: "Vote passed: ...").
// The player votes with the buttons or their keys (the Multiplayer Extension's page in the
// game's Options: vote-agree F5, vote-disagree F6, vote-abstain F9; a key that votes is kept from
// the game); the own choice's button is greyed, another press changes the choice. Not a modal
// window: the game goes on (in play the mouse turns the camera, so the keys are the way to vote
// then). The texts are ids (each game shows them in its own language). It is kept over the other
// shown windows (a cutscene's full-screen panel).

#pragma once

#include "listeners/EngineListener.h"
#include "ui/LayoutWindow.h"
#include "tools/EngineProtocolScheduler.h"
#include "tools/WindowFit.h"
#include "network/VoteState.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <vector>

class EngineWindow;
class MultiplayerToolsTab;

class VotePopup : public EngineListener, private LayoutWindow
{
public:
    using CastAction = std::function<void(std::uint32_t voteId, VoteChoice choice)>;

    // Registers the keyboard and button events; false when they are not available (logged).
    // dataDirectory: the extension's folder (ui\); keys: the player's vote keys (null: the
    // defaults).
    bool Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* keys, CastAction cast,
               EngineProtocolScheduler& scheduler);

    // Whether it may show (a played level is loaded; told when that changes); when not, it hides.
    void SetAvailable(bool available);

    // The player's walker's votes as its game has them (told when they change).
    void SetVotes(std::vector<SharedVote> votes);

    // The key named on the Agree button in a vote about reasonTextId (a key that agrees in it
    // elsewhere; the vote-agree key still agrees too).
    void SetAgreeKeyName(std::string reasonTextId, std::string keyName);

private:
    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    EventResult OnWindowCommand(const WindowCommandEvent& event);
    void OnWindowToFront(const WindowToFrontEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);

    const SharedVote* GetShownVote() const;
    void Choose(VoteChoice choice);
    void Refresh();

    int GetAgreeKey() const;
    int GetDisagreeKey() const;
    int GetAbstainKey() const;

    const MultiplayerToolsTab* keys = nullptr;
    CastAction cast;
    bool available = false;
    std::vector<SharedVote> votes;
    std::map<std::string, std::string> agreeKeyNames;  // reason text id -> key named on Agree
    WindowFit fit;  // the window widened for its texts (a language's longer ones)
    EngineProtocolScheduler* scheduler = nullptr;
    EngineProtocolScheduler::Handle showAgainTask = 0;  // after the game hid it
};
