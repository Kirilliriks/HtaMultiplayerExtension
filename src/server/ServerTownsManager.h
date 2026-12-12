// ServerTownsManager.h
//
// The host's towns (TownsManager): every change of its gates goes to the clients as a scene event (SceneManager's
// stream: numbered, acknowledged, in order); when a client's truck spawns, it gets every town's gate (CollectGates).
// Each town keeps the trucks on their way through its gate (users: entering, from the entry to its cinematic's end,
// or leaving, from leaving the town to passing the gate). A client's truck asks to enter (TownRequest Enter): the
// host checks the client's puppet as the town checks the horn (EngineTown::CanLetVehicleIn: inside <name>_enter, the
// town lets the player in, a friendly side) and opens the gate (opening again if it was closing); Inside, the truck
// is in; Leave, the gate opens at once (the truck drives out straight away; the town expects its gate open, as the
// entry left it); Passed, the leaving truck is out. With no user left the gate closes. A truck that does not report
// (its player left, lost) is given EntryTimeoutSeconds.
// With town-gate-mode "queued" one passage at a time per gate: an entry (Enter) or an exit (AskLeave: the client's
// town window's leave is held) that cannot start waits in the gate's queue (TownGateKeeper), in the order asked. A
// client's request is answered "queued" at once (its next requests go on: CancelWait leaves the line); every client
// shows its player's wait (SceneEvent TownQueue; GateQueuePopup, with Cancel), and the turn or the end of the wait
// comes as SceneEvent TownTurn. An entry's turn checks again that the town lets the truck in (it may have driven away
// meanwhile): if not, its wait ends and the next one goes. With "no-restriction" any number pass at once; two the
// same way start at least PassageSpacingSeconds apart (the later one waits as above, nothing shown). The gate stays
// open while anyone passes or waits. The host's town drives a client's puppet along the entry or exit path as the
// client's town drives the client's truck (EngineTown::DriveVehicleOnPath: no cinematic). The trucks inside are
// hidden but the last one in (TownGateKeeper; SceneEvent TownTrucks).
// With gate-blocking "ghost" every truck passing a gate or inside a town is a ghost: it passes through every other
// vehicle (EngineVehicle::SetGhost in every game; SceneEvent TownGhosts) and the host's game makes it immortal, so
// nobody can block a gate or push a truck there. A truck whose passage ended inside another one (every exit ends at
// one point) stays a ghost in the host's game until it touches none (EngineVehicle::RemoveGhostWhenPossible; its
// end: VehicleGhostRemovedEvent), and in every game while the host lists it; meanwhile its player drives it without
// guns and inventory (the lingering handler: PlayerControls Ghost). After GhostSeconds of that the ghost timeout
// handler moves it to a free place, again every GhostSeconds while it stays one.
// A personal trigger with player_ghost (configuration/TriggersMap) makes its player's truck a ghost the same way,
// whatever gate-blocking says (SetScriptGhost): every exit of such a script may put the trucks at one place.
// A client's skip key in its entry / exit drive asks the host (SkipPassage), which puts its copy at the path's end
// (EngineTown::PlaceVehicleAtPathEnd) and tells it to skip (SceneEvent TownSkip). Every entry's end puts the truck
// at the entry path's end in the host's game (a client's copy): a drive cut short (a skip, a cinematic shorter than
// the drive) does not go on into the closed gate.

#pragma once

#include "multiplayer/TownsManager.h"
#include "server/ServerSession.h"
#include "server/TownGateKeeper.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <utility>
#include <vector>

class EngineTown;

class ServerTownsManager final : public TownsManager
{
public:
    static constexpr double EntryTimeoutSeconds = 90.0;  // a truck on its way through a gate
    static constexpr double PassageSpacingSeconds = 0.5;  // "no-restriction": two passages the same way
    static constexpr double GhostSeconds = 5.0;  // a ghost after its passage, until it is moved

    explicit ServerTownsManager(ServerSession& session) : TownsManager(session), serverSession(session) {}

    // The object id of a player's puppet in this game (-1: none), and whether an object is a puppet.
    void SetPuppets(std::function<int(PlayerId)> findPuppet, std::function<bool(int objectId)> isPuppet)
    {
        findPuppetObjectId = std::move(findPuppet);
        isPuppetObject = std::move(isPuppet);
    }

    // A player's truck is in a town (true: the town let it in) or out again (false: it passed the gate on its way
    // out, or never got through it).
    void SetInTownHandler(std::function<void(PlayerId playerId, bool inTown)> handler) { inTownHandler = std::move(handler); }
    // A player's truck starts leaving its town (its game closed the town's panel): before its passage through the gate.
    void SetLeavingHandler(std::function<void(PlayerId playerId, const std::string& townName)> handler)
    {
        leavingHandler = std::move(handler);
    }
    // While a shared cutscene plays here (held) no passage through a town's gate starts: the requests wait in line and
    // start at its end. Held, the passages going on are skipped at once (their trucks at their paths' ends), so their
    // games end their drive cutscenes before the shared cutscene's scripts reach them.
    void HoldPassages(bool held);
    // A story talk took the caravan out of townName: this member's leave (AskLeave) goes through the gate at once,
    // past the line, as the caravan leaves together.
    void LeaveWithCaravan(PlayerId playerId, const std::string& townName) { caravanLeaves[playerId] = {townName, clock}; }
    // handler gets a client's passage through a town's gate as it starts (true: the host's town drives its truck)
    // and ends (false).
    void SetPassageHandler(std::function<void(PlayerId playerId, bool passing)> handler)
    {
        passageHandler = std::move(handler);
    }
    // A player left the game: it waits at no gate and is inside no town.
    void ForgetPlayer(PlayerId playerId);
    // A personal trigger runs for the player next (its script may move its truck): its truck hidden inside a town is
    // shown, here and in every client's game (a hidden truck goes back where it was hidden once shown), until the run
    // ends: EndPersonalScript hides it again unless the script moved it (took it out of the town).
    void ShowForPersonalScript(PlayerId playerId);
    void EndPersonalScript(PlayerId playerId, bool truckMoved);
    // A personal script makes the player's truck a ghost (true: player_ghost) or not any more (false): from then
    // it stays one until it touches no other truck, as after a gate's passage.
    void SetScriptGhost(PlayerId playerId, bool ghost);

    // One passage at a time through a gate (town-gate-mode "queued"), else any number.
    void SetQueued(bool queued) { queuedGates = queued; }

    // The trucks passing a gate or inside a town are ghosts (gate-blocking "ghost").
    void SetGhosts(bool makeGhosts) { ghostTrucks = makeGhosts; }
    // handler gets a truck that stays a ghost after its passage (true) until it is not (false).
    void SetLingeringHandler(std::function<void(PlayerId playerId, bool lingering)> handler)
    {
        lingeringHandler = std::move(handler);
    }
    // handler gets a truck that stayed a ghost GhostSeconds after its passage (to move it).
    void SetGhostTimeoutHandler(std::function<void(PlayerId playerId)> handler)
    {
        ghostTimeoutHandler = std::move(handler);
    }
    // handler gets the end of the cutscene of a player's entry or exit drive in its game (skipped: by the skip key),
    // once for each drive the host started: the host's game plays no cutscene of it.
    void SetDriveCutsceneEndHandler(std::function<void(PlayerId playerId, bool skipped)> handler)
    {
        driveCutsceneEndHandler = std::move(handler);
    }
    // handler moves the player's truck to place in every game (a truck put out of a town that does not take it).
    void SetMoveTruckHandler(std::function<void(PlayerId playerId, const Vector3& place)> handler)
    {
        moveTruckHandler = std::move(handler);
    }

    void ForgetAll() override;

    // Every town's gate, for a client whose truck spawns.
    static std::vector<SceneTownGate> CollectGates();
    // The level's towns whose leave asks its scripts (EngineTown::IsLeaveAsked), for a client whose truck spawns.
    static SceneEvents::TownLeaveQuestions CollectLeaveQuestions(const std::string& levelName);
    // The town the player's truck is inside (its entry over, its leave not begun), else empty.
    std::string GetTownInside(PlayerId playerId) const;
    // The player's truck starts inside the town: no gate, no drive (UserJoinQueue).
    void PutInside(const std::string& townName, PlayerId playerId);
    // Every player whose truck is in a town (from its entry to its leave, as the in-town handler tells), for a
    // client whose truck spawns (SceneEvent TownPlayers).
    std::vector<SceneTownWait> CollectTownPlayers() const;
    // The player's truck is in a town: from its entry's start until it is out again (the in-town handler's time).
    bool IsInTown(PlayerId playerId) const { return townPlayers.contains(playerId); }
    // ... in that town.
    bool IsInTown(PlayerId playerId, const std::string& townName) const
    {
        const auto town = townPlayers.find(playerId);
        return town != townPlayers.end() && town->second == townName;
    }
    // The player's truck is moved away from the gates (a teleport): it waits in no line (its game hears of it).
    void LeaveLines(PlayerId playerId);

private:
    // a truck on its way through a town's gate
    struct User
    {
        bool leaving = false;  // false: entering (until its entry cinematic ends)
        double startTime = 0.0;
    };

    void StartRole() override;
    void UpdateRole(double now) override;
    void UpdateServer(double now);
    // nothing: answered in the gate's turn (TownGateKeeper)
    std::optional<bool> HandleRequest(const ReceivedTownRequest& received, double now);
    // someone passes the town's gate or waits for it
    bool IsGateBusy(const std::string& townName) const;
    // a passage through the town's gate that way may start now
    // pastLine: a caravan's leave (LeaveWithCaravan), which waits for no other passage
    bool CanStartNow(const std::string& townName, bool leaving, bool pastLine = false) const;
    // The truck at its path's end and its game's drive cutscene skipped.
    void SkipPassage(const std::string& townName, PlayerId playerId, bool leaving);
    // a client's truck waits for its turn (its request answered "queued")
    void Wait(const std::string& townName, const TownGateKeeper::Waiting& waiting);
    // "queued": an entry waiting in line is moved to where a leaving truck stops (the exit path's end), off the gate,
    // when the town lets it in from there
    void PlaceToWaitOutside(const std::string& townName, PlayerId playerId);
    // "queued": the next one waiting at the town's gate starts when the gate is free; false: none did
    bool StartNextPassage(const std::string& townName, double now);
    // "no-restriction": the first one waiting each way whose way is free again starts
    void StartSpacedPassages(double now);
    // the first one waiting at the town's gate (that way; nothing: either) that can pass starts
    bool StartWaiting(const std::string& townName, std::optional<bool> leaving, double now);
    // a client's wait ended: its turn (allowed) or not (it left the line, it cannot pass)
    void SendTurn(const std::string& townName, const TownGateKeeper::Waiting& waiting, bool allowed);
    // the lines changed: sent to the clients ("queued")
    void UpdateQueues();
    // the player's truck is inside the town or not (the hidden trucks change)
    void SetInsideTown(const std::string& townName, PlayerId playerId, bool inside);
    // fromQueue: its turn (a client's comes as TownTurn); false: it cannot pass (an entry whose
    // truck the town does not let in), its wait ended
    bool StartPassage(const std::string& townName, const TownGateKeeper::Waiting& waiting, bool fromQueue, double now,
                      bool checkPlace = true);
    // trucks that drove through a gate opened for another one, let in or put out
    void CatchGateSlippers(double now);
    // the client's puppet along the town's entry or exit path, as its town drives it
    void DrivePuppet(const std::string& townName, PlayerId playerId, bool entering) const;
    // the player's puppet at the path's end
    void PlaceAtPathEnd(const std::string& townName, PlayerId playerId, bool entering) const;
    // the object id of the player's puppet (-1: none)
    int FindTruckId(PlayerId playerId) const;
    // the hidden trucks inside the towns and the ghosts sent and applied when they changed
    void UpdateHiddenTrucks(double now);
    // the ghosts after their passages that ended (VehicleGhostRemovedEvent) or stayed too long
    void UpdateLingeringGhosts(double now);
    void EndLingering(PlayerId playerId);
    // a truck starts on its way through the town's gate; a town without a gate keeps none
    // (nothing to open or close, and it never tells a truck has passed)
    void AddUser(const std::string& townName, PlayerId playerId, bool leaving, double now);
    // the gate opens (atOnce: fully open straight away) unless it is open or opening already
    void OpenGate(const std::string& townName, bool atOnce);
    // a user is through; the gate closes when none is left
    void RemoveUser(const std::string& townName, PlayerId playerId, bool leaving, double now);
    void PassIfNoGate(const EngineTown& town, PlayerId playerId, double now);
    void CloseIfUnused(const std::string& townName, double now);
    void SendGate(const std::string& townName, SceneTownGate::State state);
    void TellLeaving(PlayerId playerId, const std::string& townName) const
    {
        if (leavingHandler)
        {
            leavingHandler(playerId, townName);
        }
    }
    void SetInTown(PlayerId playerId, bool inTown, const std::string& townName)
    {
        if (inTownHandler)
        {
            inTownHandler(playerId, inTown);
        }
        bool changed = false;
        if (inTown)
        {
            std::string& town = townPlayers[playerId];
            changed = town != townName;
            town = townName;
        }
        else
        {
            changed = townPlayers.erase(playerId) > 0;
        }
        if (changed)
        {
            townPlayersChanged = true;
            if (townPlayersHandler)
            {
                townPlayersHandler();
            }
        }
    }

    ServerSession& serverSession;
    std::function<int(PlayerId)> findPuppetObjectId;
    std::function<bool(int)> isPuppetObject;
    std::function<void(PlayerId, bool)> inTownHandler;
    std::function<void(PlayerId, const std::string&)> leavingHandler;
    bool townPlayersChanged = false;  // not sent yet
    std::function<void(PlayerId, const Vector3&)> moveTruckHandler;
    std::set<std::string> loggedGates;  // the gates whose place was logged (once a level)
    std::map<std::string, std::map<PlayerId, User>> users;  // by town name, then player
    TownGateKeeper keeper;
    std::vector<PlayerId> hiddenTrucks;  // as sent last
    bool ghostTrucks = false;
    std::vector<PlayerId> ghosts;  // as sent last
    std::set<PlayerId> scriptGhosts;  // SetScriptGhost
    std::map<PlayerId, std::string> shownForScripts;  // ShowForPersonalScript: the town each was shown in
    std::map<PlayerId, double> lingering;  // ghosts after their passages: since when (or the last move)
    std::function<void(PlayerId, bool)> lingeringHandler;
    std::function<void(PlayerId)> ghostTimeoutHandler;
    std::function<void(PlayerId, bool)> passageHandler;
    std::function<void(PlayerId, bool)> driveCutsceneEndHandler;
    struct Drive
    {
        std::string townName;
        double start = 0.0;
        bool cutsceneEnded = false;  // its game told the end of its cutscene
    };
    std::map<PlayerId, Drive> drives;  // each player's last entry or exit drive the host started (AddUser)
    bool trucksChanged = false;            // who is inside or passing changed: the hidden trucks are worked out
    bool queuedGates = true;
    bool passagesHeld = false;  // HoldPassages
    static constexpr double CaravanLeaveSeconds = 10.0;  // a caravan's leave asked this long after the story's eject
    std::map<PlayerId, std::pair<std::string, double>> caravanLeaves;  // LeaveWithCaravan: the town, since when
    bool queueChanged = false;             // the lines changed: sent and shown (UpdateQueues)
    std::vector<SceneTownWait> sentWaits;  // as sent last
    std::map<std::pair<std::string, bool>, double> lastStarts;  // (town, leaving) -> its last passage's start
};
