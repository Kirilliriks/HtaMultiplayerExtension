// StaticAutoGunState.h - a turret of the level (EngineStaticAutoGun) as the host's game has it.
// Every game loads the level's turrets from the level's file (a barricade's from the host's
// serialized one), so a turret is named by a key every game gives it the same
// (StaticAutoGunsManager: its object name, a barricade's turret its barricade's).

#pragma once

#include "math/MathTypes.h"
#include "network/WorldVehicleSnapshot.h"

#include <string>

// Its health and death (reliable, SceneEvent StaticAutoGuns: when they change, all of them when a
// client enters the level).
struct StaticAutoGunState
{
    std::string key;
    float health = 0.0f;
    bool destroyed = false;
    SharedVehicleReference damageSource;  // its last damage source (with destroyed: its killer)

    bool operator==(const StaticAutoGunState&) const = default;
};

// Its gun's aim in one update of the host's game (unreliable, StaticAutoGunAims, every tick while it
// aims): the point the host's turret turned its gun to. The host's turret aims only when it fires
// (its target in reach): an aim is also its fire order; none for a while, it holds its fire.
struct StaticAutoGunAim
{
    std::string key;
    Vector3 point;
};
