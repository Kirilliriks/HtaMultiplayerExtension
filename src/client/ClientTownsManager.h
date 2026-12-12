// ClientTownsManager.h
//
// A client's towns (TownsManager): they never move their gates on their own (TownsListener blocks them); the host's
// changes do (Apply). Its player's honk at a town that would let it in asks the host; allowed, the gate opens and the
// town drives the truck in as in single player (LetVehicleIn: the cinematic, the town's window); at the cinematic's
// end it tells the host (Inside). Leaving, it opens its own gate at once and tells the host (Leave); when its town
// would close the gate behind the truck, it tells the host instead (Passed). A skip key in its entry / exit drive
// skips nothing there (TownsListener): it asks the host (SkipPassage), which answers with SceneEvent TownSkip. Its
// player's wait in a gate's line (SceneEvent TownQueue, TownTurn) shows in the queue popup (OwnWait).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/TownsManager.h"

#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <vector>

class ClientTownsManager final : public TownsManager
{
public:
    explicit ClientTownsManager(ClientSession& session) : TownsManager(session), clientSession(session) {}

    void CancelOwnWait() override;
    // The host's lines (SceneEvent TownQueue) or the end of a wait (TownTurn).
    void ApplyWaits(const SceneEvents::TownSkip& sceneEvent);
    void ApplyWaits(const SceneEvents::TownQueue& sceneEvent);
    void ApplyWaits(const SceneEvents::TownTurn& sceneEvent);
    // The host's ghosts (SceneEvent TownGhosts).
    void ApplyGhosts(const std::vector<std::uint8_t>& ghostPlayerIds);
    // The host's hidden trucks (SceneEvent TownTrucks).
    void ApplyHiddenTrucks(const std::vector<std::uint8_t>& hiddenPlayerIds);
    // A scene event of the host's gates (TownGates).
    void Apply(const SceneEvents::TownGates& sceneEvent);
    // The host's towns whose leave asks the level's scripts: this game's towns ask the same (its leave button then
    // raises the question, which the host's personal trigger answers: triggers_map.toml).
    void Apply(const SceneEvents::TownLeaveQuestions& sceneEvent);
    // The story threw the caravan out of a town: this truck, inside it, leaves it as by the leave button.
    void Apply(const SceneEvents::TownEject& sceneEvent);
    // The host's players in the towns (SceneEvent TownPlayers).
    void ApplyTownPlayers(const std::vector<SceneTownWait>& players);
    // handler: a player's truck left a town (the host's players in the towns no longer have it there), before the
    // town players handler
    void SetTownLeftHandler(std::function<void(PlayerId playerId, const std::string& townName)> handler)
    {
        townLeftHandler = std::move(handler);
    }

    // The town the host let this truck into and it has not left yet (empty: none).
    const std::string& GetCurrentTown() const { return currentTown; }
    // The host skipped this truck's drive cutscene (TownSkip) and it has not ended here yet: the game ends a skipped
    // cutscene a few frames later, so a cutscene a script starts meanwhile would be ended with it.
    bool IsDriveSkipEnding() const { return skipEndingUntil > clock; }
    // A story's cutscene ended: a truck inside a town goes back to the town's window and its camera.
    void ReturnAfterCutscene() const;
    // A story's cutscene ended: the camera of a truck inside a town goes back at once. Its window may have to
    // wait for a talk the cutscene led to (ReturnAfterCutscene then).
    void ReturnCameraAfterCutscene() const;
    // This player's new truck starts inside the town: the town's own entry, without its cutscene.
    void EnterAtSpawn(const std::string& townName);

    void ForgetAll() override;

private:
    void UpdateRole(double now) override;
    void UpdateClient();
    void Enter(const std::string& townName, bool allowed);
    // The game's leave puts the truck on the exit path where its object stands; a hidden truck
    // (its physics off) comes back where it was hidden once it is shown, so this game's own truck
    // is shown before it leaves (the host's next hidden trucks agree: it is outside).
    void ShowOwnTruckNow(PlayerId self);
    // the town window's leave hides it even when the leave is held (no town window while it waits
    // in line): opened again, as an entry's end opens it, when the leave does not happen; nothing
    // when it is open
    static void ShowTownWindowAgain(const std::string& townName);

    ClientSession& clientSession;
    std::function<void(PlayerId, const std::string&)> townLeftHandler;
    std::map<std::string, int> requested;  // Enter asked, not answered: town name -> the truck's object id
    std::set<std::string> entering;        // let in, its entry cinematic not ended yet
    std::string skippedEntry;              // EnterAtSpawn: the town whose entry cinematic goes at its start
    double skippedEntryUntil = 0.0;        // ... waited for until then
    std::set<std::string> leaving;         // leaving, not past the gate yet
    std::string currentTown;               // let in, not left yet
    std::string driveTown;                 // the town of this truck's last entry or exit drive
    double skipEndingUntil = 0.0;          // IsDriveSkipEnding: the skip's end waited for until then
    // The host gave this truck its turn to leave (it drives the truck's puppet out): the game leaves the town window.
    void LeaveAtTurn(const std::string& townName, bool quick);
    std::optional<bool> heldLeave;         // the town window's leave held for the host's answer: its quick
    bool quickLeave = false;               // the town window's leave just done was quick (no exit drive)
};
