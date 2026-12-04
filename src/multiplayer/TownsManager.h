// TownsManager.h
//
// The towns' gates in co-op. A town opens its gate to let the player's truck in (its player
// honks inside the town's <name>_enter: the truck is driven in under a cinematic), and the
// original game closes it only once the truck has left the town again (the exit path's end);
// that happens in one game only, so the others saw the truck drive into a closed gate. The gates
// are the host's alone: a gate opens to let a truck in or out and closes once no
// truck is on its way through it - when a truck is inside (its entry cinematic ended) and when a
// leaving truck has passed it; a truck that starts while the gate closes opens it again.
// The host keeps the gates, their lines and who is in which town (ServerTownsManager); a client's
// towns follow the host's and ask it for its player's entries and exits (ClientTownsManager).
// A personal trigger's script (configuration/TriggersMap: Pesht's leave, whose town has no exit path of its
// own) that leaves the town places the truck itself: the client's leave goes on at once and tells the host
// (LeftByScript), no drive, no gate. Before the host runs a client's personal trigger, its truck hidden
// inside a town is shown (ShowForPersonalScript), in every game, so the place the script gives it holds.

#pragma once

#include "listeners/TownsListener.h"
#include "math/MathTypes.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class TownsManager
{
public:
    explicit TownsManager(Session& session) : session(session) {}
    virtual ~TownsManager() = default;

    // Listens to the towns. False when it cannot: then every game opens its own gates.
    bool Start();
    void SetDetailedLogs(bool on) { listener.SetDetailedLogs(on); }

    // This player's truck waiting in line at a gate (the host's queue), for the queue popup.
    struct OwnWait
    {
        std::string townName;
        bool leaving = false;  // false: to enter

        bool operator==(const OwnWait&) const = default;
    };
    using OwnWaitHandler = std::function<void(const std::optional<OwnWait>& wait)>;  // nothing: none
    void SetOwnWaitHandler(OwnWaitHandler handler) { ownWaitHandler = std::move(handler); }
    // The player leaves the line (the popup's Cancel). The host has no player and waits in no line.
    virtual void CancelOwnWait() {}

    // What makes the players' trucks ghosts in this game (every game: the host's list).
    using GhostsHandler = std::function<void(const std::vector<PlayerId>& ghostPlayerIds)>;
    void SetGhostsHandler(GhostsHandler handler) { ghostsHandler = std::move(handler); }

    // What hides the players' trucks inside the towns in this game (every game: the host's list).
    using HiddenTrucksHandler = std::function<void(const std::vector<PlayerId>& hiddenPlayerIds)>;
    void SetHiddenTrucksHandler(HiddenTrucksHandler handler) { hiddenTrucksHandler = std::move(handler); }

    // Once a tick, before the host's scene events are applied.
    void Update(double now);

    // A level is being loaded, or another session starts.
    virtual void ForgetAll();

    // The players whose truck is in this town, the own one too (the host's list).
    std::vector<PlayerId> GetPlayersInTown(const std::string& townName) const;
    // The town the player's truck is entering, inside or leaving (the host's list); empty: none.
    std::string GetPlayerTown(PlayerId playerId) const;
    // handler: the players in the towns changed (host: one entered or left, client: the host's came).
    void SetTownPlayersHandler(std::function<void()> handler) { townPlayersHandler = std::move(handler); }

    // Counted since the last call, for the status line: host: gate changes sent; client: the
    // host's applied, and this game's own not made.
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeAppliedCount() { return std::exchange(appliedCount, 0); }
    unsigned TakeBlockedCount() { return std::exchange(blockedCount, 0); }

protected:
    // The role's listener filters, once the listener started.
    virtual void StartRole() {}
    virtual void UpdateRole(double now) = 0;
    void SetOwnWait(std::optional<OwnWait> wait);
    static const char* Describe(SceneTownGate::State state);

    Session& session;
    bool started = false;
    TownsListener listener;
    unsigned sentCount = 0;
    unsigned appliedCount = 0;
    unsigned blockedCount = 0;
    std::optional<OwnWait> ownWait;  // as shown
    OwnWaitHandler ownWaitHandler;
    std::map<PlayerId, std::string> townPlayers;  // host: as set; client: as received
    std::function<void()> townPlayersHandler;
    std::vector<PlayerId> localHidden;  // as hidden in this game (the host's list, or ShowOwnTruckNow's)
    HiddenTrucksHandler hiddenTrucksHandler;
    GhostsHandler ghostsHandler;
    double clock = 0.0;  // the last Update's time
};
