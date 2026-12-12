// ServerCinematicsManager.h
//
// The server's shared cutscenes (CinematicsManager): who tells them, their skip (the clients' presses, its skip
// vote), their end told to every client, and the other trucks hidden while one plays.
//
// Who tells a cutscene: a story trigger fired by a member's truck (its puppet entered the trigger's location:
// TriggerScriptEvent eventObjectId) makes that member its walker's story teller at once, before the trigger's script
// runs (StoryWalker::SetCutsceneTeller: the game's player truck is its truck, the clients learn it with the caravan),
// so the cutscene moves the truck that stands there and nobody is teleported. It tells until the cutscene that
// follows ends (skipped or by itself); when none starts within CutsceneStartSeconds (the trigger did not start one:
// LISA1 without its quest) or the level's own truck fires a trigger first, the chosen story teller tells again. A
// trigger fired by the story teller's own truck changes nothing.
//
// A client's press comes as it arrives (session SetCinematicSkipHandler).
//
// Its end: the server's own copy plays its lines as long as their records say (a silent game: no voice to wait for),
// a client's as long as its voices too. So while players watch, the server's copy holds its end once it has played
// all of it (EngineGame::SetCinematicEndHeld), and the cutscene ends - in every game - once every viewer's game told
// that its copy did (CinematicCopyEnded): released, the server's copy ends as it would have (its end triggers as the
// game's; skipped when the viewers were done first). A viewer's word that never comes holds nothing for good: the
// cutscene ends anyway once its length - the server's own data, CutsceneTime: its scripts' camera items and lines, its
// own voice files - and CutsceneTime::GraceSeconds have passed since its start, and not before GraceSeconds after the
// server's own copy played all of it (an item that waits at its end has no length: the scripts end it).
//
// The timers (an EngineProtocolScheduler's): CutsceneStartSeconds while a member tells and no cutscene started yet,
// and the shared cutscene's end at the latest.

#pragma once

#include "listeners/ScriptRun.h"
#include "multiplayer/CinematicsManager.h"
#include "server/CutsceneLineReader.h"
#include "server/ServerSession.h"
#include "server/ServerVotingManager.h"

#include <chrono>
#include <optional>
#include <set>
#include <string_view>

class ServerCinematicsManager final : public CinematicsManager
{
public:
    ServerCinematicsManager(ServerSession& session, ServerVotingManager& voting)
        : CinematicsManager(session), serverSession(session), voting(voting)
    {
    }

    static constexpr double CutsceneStartSeconds = 2.0;  // a member tells this long before a cutscene starts

    // The player whose truck this object is (a client's puppet), UnassignedPlayerId: none.
    using TruckPlayerFunction = std::function<PlayerId(int objectId)>;
    // walker's story teller changed (a cutscene's started telling, or ended).
    using TellerChangedHandler = std::function<void(StoryWalker& walker)>;
    // The players whose trucks the cutscene hid, just before they are shown again (still without collisions: a free
    // place check does not see them).
    using TrucksShownHandler = std::function<void(const std::vector<PlayerId>& playerIds)>;
    // A walker's shared cutscene, told by tellerId, started playing (true) or ended (false).
    using CutsceneHandler = std::function<void(const StoryWalker& walker, PlayerId tellerId, bool playing)>;

    // hideOthers: its cinematic-other-trucks "hide": the trucks not in a shared cutscene are hidden.
    void SetHideOthers(bool newHideOthers) { hideOthers = newHideOthers; }
    // What the cutscenes' story tellers need (Start's registration of TriggerScriptEvent).
    void SetCutsceneTellers(TruckPlayerFunction findTruckPlayer, TellerChangedHandler tellerChanged);
    void SetCutsceneHandler(CutsceneHandler handler) { cutsceneHandler = std::move(handler); }
    void SetTrucksShownHandler(TrucksShownHandler handler) { trucksShown = std::move(handler); }
    // handler gets a cutscene of the story (not a personal trigger's) starting to play here (true) and ending (false).
    void SetPlayingHandler(std::function<void(bool playing)> handler) { playingHandler = std::move(handler); }

    // Once after every level tick (a told cutscene's teller ends after its end scripts).
    void AfterLevelTick();

    // The cutscene's story teller is forgotten too.
    void ForgetAll() override;

    // A player left the session: the shared cutscene does not wait for its copy.
    void OnPlayerLeft(PlayerId playerId);

private:
    void StartRole() override;
    EventResult OnSharedCinematic(EngineProtocolCinematicStage stage) override;
    // who sees it: the players whose game is in the level at its start; one that comes later sees none of it
    void OnCutsceneStarted() override;
    void OnCutsceneEnded() override;
    EventResult OnTriggerScript(const TriggerScriptEvent& event);
    // player's walker's cutscene is told by player from now on.
    void StartTelling(StoryWalker& walker, PlayerId playerId);
    // the chosen story teller tells again.
    void StopTelling();
    // a told cutscene ended: its teller tells until its end triggers' scripts ran
    void StopTellingAfterEndScripts();
    bool HasWalker(const StoryWalker* walker) const;
    // player pressed the skip key (a voting mode): it agrees in its walker's skip vote, a new one when none is open.
    void AskSkip(PlayerId playerId);
    std::vector<PlayerId> FindNonViewers(const StoryWalker& walker) const;
    // the cutscene skipped here and in every client's game.
    void SkipShared();
    // every player's truck but the cutscene's story teller's hidden here and in every client's game.
    void HideOtherTrucks();
    // every truck shown again here and in every client's game.
    void ShowTrucks();
    // a script gave the cinematic a camera item or a line: the shared cutscene's (the next one's before it starts)
    void NoteCalls(const CutsceneCalls& call);
    // the shared cutscene started here: its timing; its end held while players watch it
    void StartTiming();
    void OnCopyEnded() override;
    void OnClientCopyEnded(PlayerId playerId);
    // every viewer still here told its copy's end: the cutscene ends
    void EndWhenEveryCopyEnded();
    // the shared cutscene ends: the held end released (it ends as it would have), else skipped
    void EndShared(std::string_view why);

    ServerSession& serverSession;
    ServerVotingManager& voting;  // its skip votes
    TruckPlayerFunction findTruckPlayer;
    TellerChangedHandler tellerChanged;
    CutsceneHandler cutsceneHandler;
    TrucksShownHandler trucksShown;
    std::function<void(bool)> playingHandler;
    bool hideOthers = false;
    bool othersHidden = false;  // the clients were told to hide trucks

    // the member telling a cutscene
    struct Telling
    {
        StoryWalker* walker = nullptr;
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
        EngineProtocolScheduler::Handle startTimeout = 0;  // ends then unless its cutscene started
        bool playing = false;   // its cutscene started (it tells until its end)
    };
    std::optional<Telling> telling;
    // the end triggers' scripts run in the update after the cutscene's end: the teller ends after it
    static constexpr int EndScriptTicks = 2;
    int stopTellingTicks = 0;  // level ticks until the ended cutscene's teller stops (0: none pending)
    // the players whose game was in the level when the playing cutscene started (they see it whole); nothing: no
    // shared cutscene started here
    std::optional<std::vector<PlayerId>> viewers;
    bool skipStarted = false;  // SkipShared asked the game's skip, which takes effect a moment later

    // the playing shared cutscene's timing
    struct Timing
    {
        CutsceneCalls calls;                           // what its scripts gave it
        std::chrono::steady_clock::time_point start;
        bool held = false;                             // players watch it: its end held here until theirs
        bool copyEnded = false;                        // this game's copy played all of it
        std::set<PlayerId> copiesEnded;                // the viewers' games that told so
        EngineProtocolScheduler::Handle endTimer = 0;  // the latest it ends
    };
    std::optional<Timing> timing;
    CutsceneCalls nextCalls;  // given before a cutscene started (its first camera item comes before its start)
    CutsceneLineReader lineReader;
};
