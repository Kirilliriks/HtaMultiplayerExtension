// WrappedPlayerVehicle.h - a player's truck: the local player's (Find), or the puppet of another
// player's (SpawnPuppet). The puppet is created like the game's scripts create a vehicle
// (server.lua CreateTeam: a team of its own), and its team is removed with it.

#pragma once

#include "multiplayer/objects/WrappedTeam.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "multiplayer/Session.h"

#include <optional>

class WrappedPlayerVehicle : public WrappedVehicle
{
public:
    // The player's own current truck, also while another one is the game's player truck (the
    // caravan's story teller's, EngineGame::SetPlayerVehicleStandIn); not valid in the main menu or
    // while loading.
    static WrappedPlayerVehicle Find();
    // The truck the game takes as its player's (Lua GetPlayerVehicle: the level's scripts and talks give
    // to it and take from it): the story teller's while it stands in, else the own.
    static WrappedPlayerVehicle FindGamePlayerTruck();

    // Creates the puppet of the player's truck at the snapshot's place (spawnNumber makes the
    // object name unique), on side (its story's, StoryWalker::GetSide). It is a physics anchor
    // (EngineVehicle::SetPhysicsAnchor): its physics, and that of the vehicles near it, stays on
    // however far it is from the own truck, and its hits anger the sides like the own truck's
    // (EngineVehicle::SetAngersSides). Nothing if the game cannot create the vehicle.
    static std::optional<WrappedPlayerVehicle> SpawnPuppet(PlayerId playerId, const VehicleSnapshot& state,
                                                           unsigned spawnNumber, int side);
    // The same with a serialized truck (EngineObject::SaveXml: the co-op save's, or the level's own
    // truck): every part, gun and trunk item as they were, in a team of its own at the snapshot's
    // place. Nothing when the game cannot make it of the text.
    static std::optional<WrappedPlayerVehicle> SpawnSerializedPuppet(PlayerId playerId, const std::string& serializedTruck,
                                                                     const VehicleSnapshot& state, unsigned spawnNumber,
                                                                     int side);
    // Made of a serialized truck (SpawnSerializedPuppet): it carries that truck's own trunk.
    bool IsSerialized() const { return serialized; }

    // The base snapshot plus the aim: a player's guns follow the mouse camera, which orbits the
    // truck and looks at a point above it (the prototype's CameraHeight; the game does not aim
    // at what is under the crosshair). The line from the camera through that point is the aim.
    bool ReadSnapshot(VehicleSnapshot& snapshot, std::string& failure) const override;

    // What is under the cursor (EngineVehicle::GetCursorTarget / GetCursorTargetId); null / -1
    // for nothing, or when the engine object is not found.
    EngineObject* GetCursorTarget() const;
    int GetCursorTargetId() const;

    // The vehicle, and a puppet's own team.
    bool Remove() const;

protected:
    using WrappedVehicle::WrappedVehicle;

    // A new puppet's own setup (SpawnPuppet's, WrappedServerPlayerVehicle::TakeOverTruck's): its controller, then a
    // physics anchor whose hits anger the sides and whose rams count as the player's.
    void SetUpPuppet(const VehicleSnapshot& state, const std::string& logName);

    WrappedTeam ownTeam;  // a puppet's (CreateTeamOfOne)

private:
    bool serialized = false;  // made of a serialized truck (SpawnSerializedPuppet)
};
