// CinematicsManager.h
//
// The cutscenes of the story in co-op. A cutscene of the story starts by the server's scripts, so
// every game plays it (a town's entry / exit drive is the player's own: left alone). Who may skip it, the
// server's [coop] cinematic-skip (each client learns it from its Welcome):
//   host_only:   only the host-role player's skip key skips it (another's does nothing, a message says why);
//   voting_half: a member's skip key starts its story walker's vote "Skip the cutscene" (it agrees;
//                another member's skip key agrees too), skipped once more than half agree;
//   voting_all:  the same, skipped once every member agrees.
// The server's game skips (its own cutscene) and tells every client (SceneEvent CinematicSkipped,
// after the scripts before it), whose game skips its copy. A cutscene that ended (skipped or by
// itself) ends its skip votes.
//
// The server's game decides when a shared cutscene ends, and tells every client of its end as of a skip. No copy
// ends by itself: its last camera item waits at its path's end once it has played all of it
// (EngineGame::SetCinematicEndHeld, CinematicEvent EndHeld). A client's game then tells the server (its lines are as
// long as its voices, which the server's silent game does not wait for) and waits for the server's word,
// EndHoldSeconds at most, so a copy the server knows nothing of cannot keep its player for good. The server ends the
// cutscene once every viewer's copy and its own played all of it, or once its own length (its scripts' calls, its own
// voices: CutsceneTime) and the grace have passed (ServerCinematicsManager). While a session runs the line skip key
// does nothing (GameMode): a line ended early would shorten the cutscene in that game alone.
//
// Who tells a cutscene (ServerCinematicsManager): a story trigger fired by a member's truck (its puppet in the
// server's game entered the trigger's location: TriggerScriptEvent eventObjectId) makes that member its walker's
// story teller at once, before the trigger's script runs.
//
// The other players' trucks (the server's [coop] cinematic-other-trucks): with "hide" the server's game
// hides, when a shared cutscene starts, every player's truck but its story teller's
// (EngineVehicle::SetHidden: not drawn, no collisions, no damage, its physics off, so it waits
// where it stood) and tells every client which (SceneEvent CinematicTrucks, after the scripts
// before it), whose game hides its copies (its own truck among them when its player does not tell).
// Once the cutscene ends (skipped or by itself) every truck is shown again, where it was. With
// "keep" they stay in the scene.
//
// A cutscene a personal trigger's script starts (SceneListener::IsPersonalScriptRunning) is one player's own, as a
// town's entry or exit drive is: nothing of it is shared - no truck hidden, no skip vote, no end held for the
// server - and the game's own skip key skips it. Only its player's game and the server run such a script.
//
// Nothing is looked for every tick: the skip key, the start, the skip and the end come as CinematicEvent
// (EngineProtocol), and what each role does with a shared cutscene's stage is its class's
// (ServerCinematicsManager, ClientCinematicsManager).

#pragma once

#include "multiplayer/StoryManager.h"
#include "multiplayer/VotingManager.h"
#include "listeners/EngineListener.h"
#include "multiplayer/Session.h"
#include "tools/EngineProtocolScheduler.h"

#include <functional>
#include <vector>

class CinematicsManager : public EngineListener
{
public:
    explicit CinematicsManager(Session& session) : session(session) {}
    virtual ~CinematicsManager() = default;

    // A cutscene (not a town's drive) plays in this game, from its start to its end or skip, the
    // moments between its camera paths too.
    bool IsPlaying() const { return playing; }
    // This game's personal cutscene plays (a personal trigger's, its player's own), and the number of the latest:
    // counted from the level's start, as the host counts them (ServerPersonalTriggers).
    bool IsPersonalCutscenePlaying() const { return personalCutscene; }
    std::uint32_t GetPersonalCutsceneNumber() const { return personalCutscenes; }

    static constexpr const char* SkipVoteTextId = "ep_mp_VoteSkipCinematic";

    // this game's truck of the player (its own truck, a puppet), -1: none.
    using PlayerTruckFunction = std::function<int(PlayerId playerId)>;

    // storyManager, votingManager and scheduler stay (they outlive this). False when the cinematic event is not
    // available (logged): every game skips its own cutscenes as alone.
    bool Start(StoryManager& storyManager, VotingManager& votingManager, EngineProtocolScheduler& scheduler);

    // What finds the players' trucks to hide.
    void SetTrucks(PlayerTruckFunction newFindPlayerTruck) { findPlayerTruck = std::move(newFindPlayerTruck); }
    // The trucks another system keeps hidden (the towns' inner trucks): a cutscene's end leaves them hidden.
    void SetKeepHidden(std::function<bool(int truckId)> keep) { keepHidden = std::move(keep); }
    // The trucks another system keeps ghosts (the towns', the protected AFK players', an admin's): a cutscene's end
    // shows them but leaves them ghosts, as that system makes a truck a ghost only once.
    void SetKeepGhost(std::function<bool(int truckId)> keep) { keepGhost = std::move(keep); }

    // This game's cutscene may end by itself again (no server to wait for).
    void ReleaseEnd();

    // A player's truck appeared in this game (a puppet made, the own truck placed): during a shared
    // cutscene it is hidden too when its player is among the hidden ones.
    void OnTruckAdded();

    // A level is being loaded, or another session starts: every hidden truck shown.
    virtual void ForgetAll();

protected:
    // Start's part of the role, before the cinematic event is registered.
    virtual void StartRole() {}
    // A shared cutscene's stage (while players play together; not a town's drive, not a personal one), its held
    // end apart.
    virtual EventResult OnSharedCinematic(EngineProtocolCinematicStage stage) = 0;
    // A cutscene started or ended (skipped or by itself) in this game, alone or not.
    virtual void OnCutsceneStarted() {}
    virtual void OnCutsceneEnded() {}
    // This game's copy of the shared cutscene played all of it: its end is held (CinematicEvent EndHeld).
    virtual void OnCopyEnded() {}
    // The held end gives up after EndHoldSeconds (a copy the server knows nothing of).
    void LimitEndHold();
    // This game's personal cutscene of that number ended (skipped: its skip key, or the host's end).
    virtual void OnPersonalCutsceneEnded([[maybe_unused]] std::uint32_t number, [[maybe_unused]] bool skipped) {}
    // These players' trucks hidden in this game, the others shown.
    void SetHiddenTrucks(const std::vector<PlayerId>& playerIds);

    Session& session;
    StoryManager* storyManager = nullptr;
    VotingManager* votingManager = nullptr;
    EngineProtocolScheduler* scheduler = nullptr;
    std::vector<PlayerId> hiddenPlayerIds;  // the players whose trucks this game hides (also those without a truck yet)

private:
    EventResult OnCinematic(const CinematicEvent& event);
    // Only while players play together, and not a town's drive (the player's own).
    bool IsShared(const CinematicEvent& event) const;
    void NoteCutscene(EngineProtocolCinematicStage stage);

    static constexpr double EndHoldSeconds = 60.0;
    PlayerTruckFunction findPlayerTruck;
    std::function<bool(int)> keepHidden;
    std::function<bool(int)> keepGhost;
    std::vector<int> hiddenTruckIds;  // the trucks this game hid (objects; a puppet may go meanwhile)
    EngineProtocolScheduler::Handle endHoldTimeout = 0;  // a held end gives up then
    bool playing = false;  // a cutscene from its start to its end (NoteCutscene)
    bool personalCutscene = false;  // the playing cutscene is a personal trigger's (this game's own)
    std::uint32_t personalCutscenes = 0;  // personal cutscenes started since the level's start
};
