// UserJoinQueue.h
//
// Puts players into its level. A player that joins the session loads the level at once
// (ServerSession::AdmitPlayer); in it, it gets the whole world and watches the
// story teller until it gets a place (InLevel). The spawn queue holds everyone who waits in the
// level for a truck: those joining players and the players whose truck was destroyed and who asked
// for a new one (respawn), in the order they asked
// (ServerSession::GetPlayersWaitingForPlace), one placed per tick:
//   - a joining player the co-op save knows in this level with its place (CoopSave: it was online at
//     the save, or left meanwhile) gets that truck there, when the place is free (no player's truck
//     near, the game's own free place check);
//   - a respawning player and a joining one the co-op save knows without its place (or with a
//     taken one) get the saved truck next to the story teller's (a respawn's with an empty trunk);
//   - the player with the host role, with no record of its own (a save made alone, or before its
//     first co-op save), is the main player: the level's own player truck as the save left it (its
//     place, the truck serialized with its trunk, the level's money);
//   - anyone else, and a record without a serialized truck, gets a copy of the story teller's truck
//     next to it: the truck serialized (its parts, affixes, damage, fuel, shells) with an empty
//     trunk, the story teller's money (a record's own money when it has one, a wreck's record too).
// Every spawn carries a serialized truck, made playable (MakeSpawnCopy): the client's truck and its
// puppet here are made of it, and nothing else of the truck is sent.
// The host is no player: while no player has a truck in the level, the level's own player truck
// (hidden in the host's game: the new game's start or the save's) stands in for the story teller's,
// with the level's money.
// Nobody is placed while a cinematic plays (the caravan's story is not interrupted). While the story
// teller is inside a town a player placed next to it starts inside that town too, with the town's
// window open, without the gate and the entry's cutscene. Next to the story teller nobody is placed
// while it passes a town's gate (PlayerControls' Town before it is inside, or on its way out), while
// it has no living truck, or while no place near it is free of other players' trucks. The client sets
// the truck on the ground there (the place's height is the host's).

#pragma once

#include "multiplayer/CoopSave.h"
#include "multiplayer/VehiclesManager.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "server/ServerSession.h"

#include <functional>
#include <cstddef>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class UserJoinQueue
{
public:
    enum class State
    {
        Empty,            // nobody waits
        Cinematic,        // waits: a cinematic plays
        InTown,           // waits: the story teller passes a town's gate
        NoLivingTruck,    // waits: the story teller has no living truck to come next to
        NoPlace,          // waits: every place near the story teller's truck is taken
        Placing,          // a player got a place this tick
    };

    // Every level tick of the host, after session.Update; levelName: the level it plays,
    // players: the puppets of the clients' trucks; tellerId: the caravan's story teller, in a town
    // or not; tellerTown: the town it is inside (empty: none, it may be passing a gate); cutscenePlaying: CinematicsManager::IsPlaying (nobody is placed while one plays);
    // lobby: the level is held - the players are let in to load it, nobody is placed.
    void Update(ServerSession& session, const CoopSave& coopSave, const VehiclesManager& players,
                const std::string& levelName, PlayerId tellerId, bool tellerInTown, const std::string& tellerTown,
                bool cutscenePlaying, bool lobby,
                double now);

    // A level was loaded: the places given before are gone.
    void Reset();

    State GetState() const { return state; }
    // Handler gets every change of the state or of the number waiting.
    void SetChangedHandler(std::function<void()> handler) { changedHandler = std::move(handler); }
    std::size_t GetWaitingCount() const { return waitingCount; }
    // When a truck was last placed (the time of Update); far in the past: none yet.
    double GetLastPlacedTime() const { return lastPlacedTime; }

    // A free place for a truck near that one (behind it first, beside it, as a level starts ahead of
    // it first; the players' trucks, the
    // game's free place check and the blocked places count), turned as it is: a joining player's, or
    // one a building took. Nothing when every place is taken.
    std::optional<SpawnOrder> FindPlaceNear(const WrappedVehicle& truck, const ServerSession& session,
                                            double now) const;
    // A place FindPlaceNear gave to a truck moved there (not a spawn): not given again while the truck's game has
    // not reported it there yet.
    void NotePlaceGiven(const Vector3& position, double now) { recentPlaces.push_back({position, now}); }
    // Places no truck is put on: the buildings the level's scripts placed (the game's free place
    // check does not see them) and the level's exits.
    // A player's spawn starts inside this town.
    void SetSpawnedInTownHandler(std::function<void(PlayerId, const std::string& townName)> handler)
    {
        spawnedInTownHandler = std::move(handler);
    }
    // savedPlace: the player's own place in the save, where its truck stood (a level's exit does not block it)
    void SetBlockedPlaceFunction(std::function<bool(const Vector3& place, bool savedPlace)> blocked)
    {
        blockedPlace = std::move(blocked);
    }
    // Whether a standing breakable object is within distance of a place: FindPlaceNear avoids those.
    void SetBreakableNearFunction(std::function<bool(const Vector3& place, float distance)> isNear)
    {
        breakableNear = std::move(isNear);
    }

    // The player's truck as it died (serialized inside its death, whole): its next respawn is made of it.
    void SetLastTruck(PlayerId playerId, std::string serialized) { lastTrucks[playerId] = std::move(serialized); }
    // That player left the session: what is kept for its next truck goes (its player id is given to the next one).
    void ForgetPlayer(PlayerId playerId);

    // a new truck of the prototype as the game makes one (its own parts, an empty trunk), prepare
    // (when given) done on it, made ready as every spawn's (MakeSpawnCopy) under that name: the spawn's
    // serializedTruck and prototypeName. False when the game did not make it (logged).
    static bool MakeNewTruck(const std::string& prototypeName, const std::string& name, SpawnOrder& spawn,
                             const std::function<void(const WrappedVehicle&)>& prepare = {});

private:
    struct RecentPlace
    {
        Vector3 position;
        double time = 0.0;
    };

    static std::optional<SavedPlayer> ReadLevelTruck(const std::string& name, const std::string& levelName);
    // A spawn's truck: the serialized copy and what the spawn tells of it.
    struct SpawnCopy
    {
        std::string serialized;
        std::string prototypeName;
        float health = 0.0f;
    };
    // The spawn's copy of a serialized truck: loaded outside the world under that name, made
    // playable (EngineVehicle::Show, the vehicle's own Show: drawn, its collisions on), with
    // emptyTrunk its trunk emptied (InventoryManager::EmptyTrunk), with restore as new (its health and every part's
    // as a shop restores a truck it takes, each gun loaded full by the same restore, the tank full as a refuel writes
    // it), read, serialized again and removed. Nothing when it cannot be made (logged).
    static std::optional<SpawnCopy> MakeSpawnCopy(const std::string& serializedTruck, const std::string& name,
                                                  bool emptyTrunk, bool restore = false);
    // The truck a new one comes next to: the story teller's puppet; while no player has a truck in
    // the level yet, the level's own player truck (the host's hidden one: where the level starts
    // or the save left it). Null (why: InTown or NoLivingTruck) when it cannot be; valid until the
    // next call.
    const WrappedVehicle* FindTellerTruck(const ServerSession& session, const VehiclesManager& players,
                                          PlayerId tellerId, bool tellerInTown, const std::string& tellerTown,
                                          State& why);
    // The saved place is free for the saved truck: no player's truck near, nothing there.
    bool IsSiteFree(const Vector3& position, const ServerSession& session, double now) const;
    bool IsPlaceFree(const Vector3& place, const ServerSession& session, double now, bool savedPlace = false) const;
    std::function<bool(const Vector3&, bool)> blockedPlace;
    std::map<PlayerId, std::string> lastTrucks;  // SetLastTruck, until the respawn made of it
    // the spawn's copy of the waiting player's own truck (made of source), kept until that player is placed
    struct OwnCopy
    {
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
        bool respawn = false;
        std::string source;
        std::optional<SpawnCopy> copy;  // nothing: it cannot be made
    };
    std::optional<OwnCopy> ownCopy;
    std::function<bool(const Vector3&, float)> breakableNear;
    bool arriving = true;           // the level has just started: the first trucks come
    bool placedSinceReset = false;
    double lastPlacedTime = -1.0e9;
    std::function<void(PlayerId, const std::string&)> spawnedInTownHandler;
    void SetState(State newState, std::size_t waiting);

    State state = State::Empty;
    std::function<void()> changedHandler;
    WrappedPlayerVehicle levelTruck;  // FindTellerTruck's
    std::size_t waitingCount = 0;
    std::vector<RecentPlace> recentPlaces;  // given out lately (those trucks may not have arrived yet)
};
