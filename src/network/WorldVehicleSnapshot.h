// WorldVehicleSnapshot.h - one vehicle of the world (not a player's truck) as the host sends it
// to the clients: which object it is in the host's game and how to create it, plus its state.

#pragma once

#include "network/VehicleSnapshot.h"

#include <cstdint>
#include <string>

// The team a vehicle belongs to in the host's game (every vehicle of the game's scripts and
// generators has one). Empty name: no team.
struct VehicleTeam
{
    std::string name;           // its object name (scripts find teams by it)
    std::string prototypeName;  // e.g. "team", or a caravan team prototype
    // The host's team object: the team, as names repeat (a script names its teams with a random number, and a new
    // one may take the name of one still there, e.g. a bandit gang an adventure seekers' one's)
    std::int32_t objectId = -1;

    bool operator==(const VehicleTeam&) const = default;
};

// A vehicle as every game knows it: a player's truck (the player's id) or a world vehicle (the
// host's object id).
struct SharedVehicleReference
{
    enum class Kind : std::uint8_t
    {
        None = 0,
        Player = 1,
        World = 2,
    };

    Kind kind = Kind::None;
    std::int32_t id = -1;

    bool operator==(const SharedVehicleReference&) const = default;
};

struct WorldVehicleSnapshot
{
    std::int32_t objectId = -1;  // the vehicle's id in the host's game
    std::string objectName;      // its object name (scripts find vehicles by it)
    std::int32_t belong = 0;     // its side (relationship.xml)
    VehicleTeam team;
    SharedVehicleReference lastDamageSource;  // what damaged it last in the host's game
    // how its death ends it in the host's game (EngineVehicle::DeathKind: 0 a wreck, 1 removed,
    // 2 a burnt wreck), set by the killing hit; a client's copy dies by its health alone and
    // takes it from here
    std::uint8_t deathKind = 1;
    VehicleSnapshot vehicle;
};
