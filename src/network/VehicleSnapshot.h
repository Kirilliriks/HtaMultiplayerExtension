// VehicleSnapshot.h - everything one player sends about their own truck each tick (the State
// message). Plain data: WrappedPlayerVehicle builds it, the truck's puppet in the other games
// follows it (VehiclePuppetController).

#pragma once

#include "math/MathTypes.h"

#include <cstdint>
#include <string>
#include <vector>

// One weapon's ammunition (EngineGun shells).
struct WeaponAmmunition
{
    std::int32_t shellsInCharge = 0;  // shells left in the current charge (magazine)
    std::int32_t shellsInPool = 0;    // shells left for the next charges
    bool recharging = false;          // no shot until its recharging time has passed (EngineGun::IsRecharging)
    float rechargedSeconds = 0.0f;    // while recharging: the seconds recharged so far (EngineGun::GetRechargedSeconds)

    // the shells and whether it recharges: the recharge's progress, which changes every tick, makes no other count
    bool operator==(const WeaponAmmunition& other) const
    {
        return shellsInCharge == other.shellsInCharge && shellsInPool == other.shellsInPool &&
               recharging == other.recharging;
    }
};

// A truck's fuel and its weapons' shells (WrappedVehicle::GetWeapons order). The host counts a
// client's (its puppet's); the co-op save keeps them.
struct TruckSupplies
{
    float fuel = -1.0f;                               // -1: not known
    std::vector<WeaponAmmunition> weaponsAmmunition;  // none: not known

    bool operator==(const TruckSupplies&) const = default;
};

struct VehicleSnapshot
{
    Vector3 position;
    Quaternion rotation;
    Vector3 linearVelocity;
    Vector3 angularVelocity;
    float health = 0.0f;
    float fuel = -1.0f;     // -1: unknown (a vehicle without a chassis)
    float throttle = 0.0f;  // -1 .. 1
    float steer = 0.0f;     // -1 .. 1
    // The game's brake, 0 .. 1: about 1 while braking (also when the throttle points against
    // the motion - the game then sets the throttle to 0) or parked, near 0 while coasting.
    float brake = 0.0f;

    // The world point the guns aim at - the engine's own aim point of the player's truck (what
    // is under the crosshair, or far ahead along the camera). The puppet's guns aim at the same
    // point, so they take the same angles. hasAimPoint false: unknown (world vehicles).
    Vector3 aimPoint;
    bool hasAimPoint = false;

    // The weapons (WrappedVehicle::GetWeapons, guns without gadgets such as nitro or mines) whose
    // trigger the player holds, bit i for weapon i: what the player wants, not the shots. The
    // other games' copies are given the game's fire order with it every frame (VehiclePuppetController).
    std::uint16_t firingWeapons = 0;
    bool IsFiring() const { return firingWeapons != 0; }

    bool headlights = false;  // on
    bool horn = false;        // sounding (the player holds the horn button)

    // Ammunition of each weapon, in WrappedVehicle::GetWeapons order (gadgets left out).
    std::vector<WeaponAmmunition> weaponsAmmunition;

    std::string prototypeName;  // vehicle prototype, e.g. "Ural01"
};
