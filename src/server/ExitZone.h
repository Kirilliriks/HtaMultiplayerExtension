// ExitZone.h
//
// A level's exit as LocationTravelManager measures it: the sphere of the location whose trigger moves
// the players to another location. Nothing here touches the game.

#pragma once

#include "math/MathTypes.h"

#include <algorithm>

struct ExitZone
{
    Vector3 center;
    float radius = 0.0f;

    // Metres from the sphere's edge, 0 inside it. The edge counts, not the centre: the exits' radii
    // differ so much (10 m to over 200 m) that a distance from the centre says nothing.
    float GetDistance(const Vector3& position) const { return std::max((position - center).Length() - radius, 0.0f); }
};
