// AdminCommands.h
//
// What an admin's command does in the game it concerns (Session::
// SendAdminCommand, its admin command handler), on this game's vehicle the command names (a player's
// truck: the own one or a puppet; a world vehicle: the host's own or a client's copy): a teleport
// moves it there (stopped, on the ground); a repair gives it its full health, its parts too; the
// health, fuel and shells are set (the host's: it decides every truck's, the client's truck
// follows it); a team sets its belong; money is set in the own game (LuaGame::SetPlayerMoney).

#pragma once

#include "multiplayer/VehiclesManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "math/MathTypes.h"
#include "multiplayer/Session.h"
#include "network/NetworkProtocol.h"

#include <optional>

class AdminCommands
{
public:
    AdminCommands() = delete;

    // Does a command this game got; players: the puppets of the other players' trucks;
    // worldVehicles: finds the world vehicle it names (and, on the host, keeps a new team for the
    // clients that join later).
    static void Run(const NetworkProtocol::AdminCommand& command, const Session& session,
                    const VehiclesManager& players, WorldVehiclesManager& worldVehicles);
    // server: the command ResetInfectionZones (Run does nothing for it): every infection zone of the level gets its
    // timer at its wait, so its next update sends its gang when the game lets it (EngineInfectionZone). Logs each
    // zone with its wait and its timer before.
    static void ResetInfectionZones(const NetworkProtocol::AdminCommand& command, const Session& session);

    // A free spot next to that vehicle for a teleport: behind it (it drives on), on its ground
    // plane. Nothing when the vehicle cannot be read.
    static std::optional<Vector3> FindPlaceNear(const WrappedVehicle& vehicle);

    // The free place for a truck nearest to that point, by the game's own free place check
    // (EnginePhysicObject::FindFreePlace, as it places a box by a truck) with a truck-sized probe:
    // off the vehicles, buildings and trees there, and outside the locations a trigger that can fire
    // listens to (TriggerZones; truckObjectId: the truck to place, whose locations count no more). When the
    // game's place is in one, places farther around the point are tried. Nothing when none is free.
    static std::optional<Vector3> FindFreeTruckPlace(const Vector3& near, int truckObjectId);
    // Whether the building (a script's DummyObject) with that id stands on a truck there: the truck's
    // place within its model's box grown by a truck's half size.
    static bool IsTruckPlaceTakenBy(const Vector3& truckPosition, int objectId);

    // A spot distance ahead of that vehicle (behind it when negative), on its ground plane.
    // Nothing when the vehicle cannot be read.
    static std::optional<Vector3> FindPlaceAhead(const WrappedVehicle& vehicle, float distance);

private:
    static bool RunOnVehicle(const NetworkProtocol::AdminCommand& command, const WrappedVehicle& vehicle);
    static bool Teleport(const WrappedVehicle& vehicle, const Vector3& position);
    static bool Repair(const WrappedVehicle& vehicle);
    static bool SetHealth(const WrappedVehicle& vehicle, float health);
    static bool RestockAmmo(const WrappedVehicle& vehicle);
};
