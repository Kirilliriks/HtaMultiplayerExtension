// PhysicsMove.h - one move of a physics object of the host's game (a loot chest, a vehicle's
// debris: a wheel that flew off, a part's splinter, a boss object) as the host
// sends it to the clients (PhysicsMoves): where its body is now and how it moves. Sent after
// every update of the host's game in which it moved, and once more when it came to rest.

#pragma once

#include "math/MathTypes.h"

#include <cstdint>

struct PhysicsMove
{
    enum class Kind : std::uint8_t
    {
        Chest = 0,
        Debris = 1,
        Boss = 2,     // a boss object (BossesManager)
        BossArm = 3,  // a boss object's arm turned (BossesManager): position is the way it faces, rotation unused
    };

    Kind kind = Kind::Chest;
    std::int32_t serverObjectId = -1;
    Vector3 position;
    Quaternion rotation;
    Vector3 linearVelocity;
    Vector3 angularVelocity;
    bool moving = true;  // false: it came to rest there (its last move until something pushes it)
};
