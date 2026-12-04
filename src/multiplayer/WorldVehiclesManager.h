// WorldVehiclesManager.h
//
// World vehicles: every vehicle that is not a player's truck (map vehicles, script and engine spawns). The server owns
// them (ServerWorldVehiclesManager): its game runs them as usual and sends them to the clients. A client only shows
// them (ClientWorldVehiclesManager): a copy of each of the server's, driven towards the server's state; vehicles its
// own game creates that the server does not have are removed after a short grace time, so the client's world is the
// server's.
//
// Created / removed come from its WorldVehiclesListener. Both roles name a vehicle as every game knows it
// (ShareVehicle) and find the vehicle a reference names in their game (FindSharedVehicle).

#pragma once

#include "multiplayer/VehiclesManager.h"
#include "listeners/WorldVehiclesListener.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "multiplayer/objects/WrappedWorldVehicle.h"
#include "multiplayer/Session.h"

#include <cstddef>
#include <set>

class WorldVehiclesManager
{
public:
    explicit WorldVehiclesManager(Session& session) : session(session) {}
    virtual ~WorldVehiclesManager() = default;

    // Listens to the engine's world vehicles. False when it cannot (not synchronized then).
    bool Start() { return listener.Start(); }

    void SetDriveSettings(const VehiclePuppetController::Settings& newSettings) { settings = newSettings; }
    // detailed-logs: a vehicle state fixed or not sent because a receiving game would refuse it (once a vehicle)
    void SetDetailedLogs(bool on) { detailedLogs = on; }

    // Once a tick, with what WorldVehiclesListener::TakeEvents reported and the vehicles whose
    // appearance changed (AppearanceListener). players: the other players' puppets (to tell which
    // vehicle damaged a world vehicle).
    void Update(const WorldVehiclesListener::Events& events, const std::set<int>& changedAppearances,
                const VehiclesManager& players, double now);

    // A level is being loaded: the game deletes its objects; drop the copies without touching them.
    virtual void ForgetAll();

    // The server: vehicles it sends; a client: copies it shows.
    virtual std::size_t GetCount() const = 0;

    // A vehicle of this game as the clients know it (none for the level's own player truck: the server is no player)
    SharedVehicleReference ShareVehicle(int objectId, const VehiclesManager& players) const;
    // The server's object id of this game's copy (-1: not a copy).
    virtual int FindServerObjectId([[maybe_unused]] int copyObjectId) const { return -1; }
    // The vehicle of this game such a reference names (-1: none).
    int FindSharedVehicle(const SharedVehicleReference& reference, PlayerId localPlayerId, const VehiclesManager& players) const;

    // The server: an admin gave the vehicle (its object id) that belong; the clients that join later create their
    // copy with it (the ones there now set it themselves, AdminCommands).
    virtual void NoteBelong([[maybe_unused]] int objectId, [[maybe_unused]] int belong) {}

    // The belongs (sides) of the world vehicles this game knows (the server: its own; a client: its copies' as the
    // server sent them), for the ImGui window's team list.
    virtual std::set<int> GetBelongs() const = 0;

protected:
    virtual void UpdateRole(const WorldVehiclesListener::Events& events, const std::set<int>& changedAppearances,
                            const VehiclesManager& players, double now) = 0;
    // The server's vehicle of this id whose spawn the players have (ShareVehicle's World kind).
    virtual bool IsSentVehicle([[maybe_unused]] int objectId) const { return false; }
    // This game's vehicle of the server's id (the server's own, a client's copy); -1: none.
    virtual int FindWorldObjectId(int serverObjectId) const = 0;

    // A player's own truck is synchronized as a player, not as a world vehicle; nor is any other
    // truck the player object holds (e.g. one a workshop's truck deal or swap gave it), nor a copy
    // of one: the workshop's try-on trucks hang on no player and keep the copied truck's name,
    // whichever it is. Each game's copies are its own: the server does not send them, and a client
    // does not remove them as vehicles the server lacks.
    static bool IsPlayersTruck(const WrappedVehicle& vehicle, int ownTruckId);
    static int GetOwnTruckId();

    Session& session;
    WorldVehiclesListener listener;
    VehiclePuppetController::Settings settings;
    bool detailedLogs = false;
};
