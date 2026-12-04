// LocationTravelManager.h
//
// Moving to another location of the world, with more than one player. A level's exit trigger
// shows the game's travel prompt once its own conditions (quests) allow it. The prompt is not shown:
// the script ends there (SceneListener::EndScriptAnswer), the world goes on, and the players decide:
//  - VotingTogetherAtGate: every player must come within the radius of the exit (a popup tells those
//    there how many are, LocationExitWait). Then the vote starts, and it fails as soon as one of them
//    leaves the radius.
//  - VotingWherever: the vote starts at once, wherever the others are.
// Nobody agrees at the vote's start, the player whose truck reached the exit neither: each one votes in
// the popup.
// A vote that passes fires the trigger again, its prompt answered yes: the script's own way out, for
// every game (SceneManager sends the run). A vote that fails changes nothing: the exit asks again when
// a truck enters it again. A player alone gets the game's own prompt (the mode's AskScriptQuestion).
//
// A game keeps its script's text in no place the mod reads, so the script itself tells what it is: a
// run reaches this class only by showing a prompt of EngineMessages.

#pragma once

#include "server/ExitZone.h"
#include "multiplayer/Votes.h"
#include "listeners/SceneListener.h"
#include "tools/EngineProtocolScheduler.h"
#include "server/ServerSession.h"

#include <cstdint>
#include <functional>
#include <map>
#include <set>
#include <utility>
#include <vector>

class ServerSession;
class StoryWalker;
class VehiclesManager;
class ServerVotingManager;

class LocationTravelManager
{
public:
    struct Settings
    {
        bool togetherAtGate = true;
        float radius = 100.0f;  // metres from the exit's edge
        VoteThreshold threshold = VoteThreshold::All;
    };
    using WalkerFunction = std::function<StoryWalker&()>;

    // Everything stays (they outlive this). walker: who votes.
    void Start(ServerSession& session, const VehiclesManager& vehicles, ServerVotingManager& voting,
               EngineProtocolScheduler& scheduler, WalkerFunction walker, const Settings& settings);

    // A script shows a message box: true when this class takes it (the script ends there), false when
    // it is not a travel prompt, or the player is alone. cutscenePlaying: CinematicsManager::IsPlaying;
    // lastPlacedTime: when a truck was last placed (UserJoinQueue::GetLastPlacedTime): a truck that
    // comes out of the level's arrival inside an exit's zone did not mean to leave.
    bool TakesPrompt(const SceneListener::ScriptMessageBox& box, bool cutscenePlaying, double lastPlacedTime, double now);

    // Every level tick of the host: only the gathering and the vote read anything.
    void Update(bool cutscenePlaying, double now);

    // A place inside one of the level's exits, or too near one for a truck: no truck is put there.
    bool IsInExitZone(const Vector3& place);

    // A level is being loaded or the session ended: nothing goes on.
    void Forget();

private:
    enum class Step
    {
        Idle,
        Starting,   // the script ended: from the next frame
        Gathering,  // waits for every player at the exit
        Voting,
    };
    struct ExitPlayer
    {
        PlayerId id = 0;
        Vector3 position;
    };

    void InstallPromptEnd();
    void ReadZones();
    void Begin(std::uint32_t generation);
    void StartVote();
    void OnVoteResult(VoteResult result, double now);
    void Fire(std::uint32_t generation);
    void End();
    std::vector<ExitPlayer> ReadPlayers() const;
    bool AreAllAtExit(const std::vector<ExitPlayer>& players) const;
    void ShowWait(const std::vector<ExitPlayer>& players);
    void HideWait();

    ServerSession* session = nullptr;
    const VehiclesManager* vehicles = nullptr;
    ServerVotingManager* voting = nullptr;
    EngineProtocolScheduler* scheduler = nullptr;
    WalkerFunction walker;
    Settings settings;

    Step step = Step::Idle;
    std::uint32_t generation = 0;  // what waits for a frame does nothing after a Forget
    int triggerId = -1;
    PlayerId starterId = 0;
    ExitZone zone;
    std::uint32_t voteId = 0;
    std::set<PlayerId> voterIds;
    double voteEndTime = 0.0;
    double nextCheckTime = 0.0;
    double askAgainTime = 0.0;  // after a failed vote
    double lastNow = 0.0;
    std::map<PlayerId, std::pair<std::uint8_t, std::uint8_t>> shownWaits;  // the popups shown: present, total

    bool promptEndTried = false;  // this level
    bool promptEndInstalled = false;
    bool zonesRead = false;  // this level
    std::vector<ExitZone> zones;
};
