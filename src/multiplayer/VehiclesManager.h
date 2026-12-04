// VehiclesManager.h
//
// Keeps one puppet (WrappedPlayerVehicle::SpawnPuppet) in the local game for every other player in
// the session: creates it when the player's first snapshot arrives, drives it every tick,
// replaces it when the player changes vehicle (or the game deleted it, or a puppet lost
// its chassis) and removes it when the player leaves. A puppet is on its player's story's side
// (SetStorySideFunction). The puppet shows the player's name (the target info). When a player's truck is destroyed
// (the server decides it), the puppet is destroyed too and stays as the game's wreck. What each role adds to its
// puppets - the server's: their health, fuel and shells are the players' (ServerVehiclesManager); a client's: the
// server's appearance (ClientVehiclesManager) - is its class's.

#pragma once

#include "multiplayer/objects/VehiclePuppetController.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "multiplayer/Session.h"

#include <cstddef>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class VehiclesManager
{
public:
    explicit VehiclesManager(Session& session) : session(session) {}
    virtual ~VehiclesManager() = default;

    // The side of a player's story (StoryWalker::GetSide); without it StoryWalker::PlayerSide. Asked
    // when the puppet is created.
    using StorySideFunction = std::function<int(PlayerId)>;
    void SetStorySideFunction(StorySideFunction function) { storySideFunction = std::move(function); }
    void SetDriveSettings(const VehiclePuppetController::Settings& newSettings) { settings = newSettings; }

    // A destroyed player's truck: this game's object that destroyed it (-1: unknown) and how its
    // death ends it (the server's).
    struct DestroyedTruck
    {
        int damageSourceObjectId = -1;
        EngineVehicle::DeathKind deathKind = EngineVehicle::DeathKind::Removed;
    };
    // The players whose truck is destroyed (the session's): their puppets are destroyed and left
    // as wrecks.
    void SetDestroyedPlayers(std::map<PlayerId, DestroyedTruck> trucks) { destroyedPlayers = std::move(trucks); }

    // Creates, drives and removes puppets so they match the players in the session, and gives
    // them the players' names, appearance and health.
    void Synchronize(double now);

    // A level is being loaded: the game deletes its objects, so drop the puppets without
    // touching them. New ones are created when snapshots arrive in the new level.
    void ForgetAll();

    // A script moved the player's puppet here (SceneListener's moved truck): it stops where the script put it and
    // takes the player's states again only from one that arrives after now (its game moves it there too).
    void HoldUntilNewState(PlayerId playerId, double now);
    // Handler gets each puppet made anew (a player's first, a new truck, a respawn).
    void SetPuppetCreatedHandler(std::function<void(PlayerId playerId)> handler) { puppetCreated = std::move(handler); }
    // Handler gets every change of the puppets (one made, dropped, removed, a traded truck that
    // became one): who has a truck here, and which object it is.
    void SetPuppetsChangedHandler(std::function<void()> handler) { puppetsChanged = std::move(handler); }
    // Handler gets the object id of each puppet destroyed here because its player's truck is
    // destroyed (LeaveWrecks), right after its Destroy.
    void SetPuppetDestroyedHandler(std::function<void(int objectId)> handler) { puppetDestroyed = std::move(handler); }

    // The object id of the player's puppet in this game (-1: none), and the player whose
    // puppet this object is.
    int FindPuppetObjectId(PlayerId playerId) const;
    std::optional<PlayerId> FindPlayerOfPuppet(int objectId) const;
    // The player's puppet in this game; null when there is none.
    const WrappedPlayerVehicle* FindPuppet(PlayerId playerId) const;
    // The player's puppet removed from the game; with its player's next State a new one is made (the server, an
    // admin's truck change: of the Spawn's serialized truck).
    void Remove(PlayerId playerId, std::string_view reason);

    // Leaves the puppets and their teams out of the game's save (GameSavingEvent), or puts them
    // back after it (GameSavedEvent): the co-op save has the players' trucks.
    void SetExcludedFromSave(bool excluded) const;

    std::size_t GetCount() const { return puppets.size(); }
    unsigned GetSnapCount() const { return snapCount; }

protected:
    struct Puppet
    {
        WrappedPlayerVehicle vehicle;
        int failedUpdates = 0;
        std::string shownName{};  // the player's name it shows (empty: its prototype's)

        VehiclePuppetController& GetController() const { return *vehicle.GetPuppetController(); }
    };

    // Synchronize's steps of the role:
    // before the players' puppets are looked at
    virtual void BeforeSynchronize() {}
    // the puppets keep the players' fuel and shells as their games count them (a client's: the server counts them
    // itself on its puppets)
    virtual bool FollowsSupplies() const { return true; }
    // the player's truck is destroyed in this game (the server decides it): a wreck from now on
    virtual bool IsDestroyedHere([[maybe_unused]] PlayerId playerId, [[maybe_unused]] const Puppet& puppet,
                                 [[maybe_unused]] const RemotePlayer& player)
    {
        return false;
    }
    // the serialized truck a new puppet is made of (empty: of its prototype)
    virtual std::string TakeSerializedTruck([[maybe_unused]] PlayerId playerId) { return {}; }
    // a new puppet was made (not yet in the list)
    virtual void OnPuppetSpawned([[maybe_unused]] WrappedPlayerVehicle& vehicle) {}
    // its appearance, fuel, shells and health as the player's
    virtual void UpdatePuppet(PlayerId playerId, Puppet& puppet, const RemotePlayer& player, double now) = 0;
    // its player does not control it now: what its game sends does not move it (true: not driven this tick)
    virtual bool IsHeld([[maybe_unused]] PlayerId playerId, [[maybe_unused]] Puppet& puppet) { return false; }
    // the player whose way to the server its states took (their lead)
    virtual PlayerId GetLeadPlayer(PlayerId playerId) const = 0;
    // its guns fire nothing, whatever its states say
    virtual bool AreGunsOff([[maybe_unused]] PlayerId playerId) const { return false; }
    // a puppet of the player was made anew, dropped or removed: the role's own record of it goes
    virtual void OnPuppetGone([[maybe_unused]] PlayerId playerId) {}
    // a level is being loaded, or another session starts (the puppets are forgotten)
    virtual void OnForgetAll() {}

    // The game deleted the puppet (or it does not respond): released without touching it.
    void Forget(std::map<PlayerId, Puppet>::iterator puppet, std::string_view reason);
    void ReportPuppetsChanged() const
    {
        if (puppetsChanged)
        {
            puppetsChanged();
        }
    }

    Session& session;
    std::map<PlayerId, Puppet> puppets;

private:
    void LeaveWrecks();

    VehiclePuppetController::Settings settings;
    std::set<PlayerId> silentPuppets;          // stopped in place: their games send nothing now
    std::map<PlayerId, double> heldUntilNewState;  // HoldUntilNewState: since when
    std::function<void(PlayerId)> puppetCreated;
    std::function<void()> puppetsChanged;
    std::function<void(int)> puppetDestroyed;
    unsigned spawnCount = 0;
    StorySideFunction storySideFunction;
    unsigned snapCount = 0;
    std::map<PlayerId, DestroyedTruck> destroyedPlayers;
};
