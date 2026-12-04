// TruckMoveCheck.h
//
// host: whether a client's truck may be where its State says (Session). Each
// game moves its own truck and tells the host the place; a changed client could tell any place (a
// teleport) or move faster than its truck can (and ram with that speed). The host takes a place only
// where the truck could have got to:
// - within the distance its speed allows since the last place taken: a budget that fills at
//   AllowedSpeed, up to BurstSeconds of it, so the States that arrive late and together still pass;
// - near the host's copy of the truck (the host's own world put it there: a script, a town's drive);
// - near a place the host sent it to (a spawn, an admin's teleport, get unstuck), for SentPlaceSeconds.
// What it drove counts the ground plane and a climb, not a fall (it is as fast as the ground lets it); near a place
// counts the ground plane only (the game puts a truck sent to a place on the ground there).

#pragma once

#include "math/MathTypes.h"

#include <algorithm>
#include <cmath>
#include <optional>

struct TruckMoveCheck
{
    static constexpr double BurstSeconds = 2.0;
    static constexpr float PlaceReach = 10.0f;  // m
    static constexpr double SentPlaceSeconds = 10.0;
    // m/s a truck of that top speed may move: downhill, pushed by a blast or a ram it goes faster
    // than its engine drives it; 0: not known
    static float AllowedSpeed(float topSpeed) { return topSpeed > 0.0f ? topSpeed * 1.5f + 5.0f : 0.0f; }

    std::optional<Vector3> taken;      // the last place taken
    std::optional<Vector3> sentPlace;  // where the host sent the truck, not reached yet
    double sentTime = 0.0;
    double budget = 0.0;               // m it may move now
    double lastTime = -1.0;

    void Send(const Vector3& place, double now)
    {
        sentPlace = place;
        sentTime = now;
    }

    // allowedSpeed: m/s (0: not known, it moves only to the host's copy or a sent place); serverPlace:
    // where the host's copy of the truck is (none: there is no copy). True: the place is taken.
    bool Take(const Vector3& place, double now, float allowedSpeed, const std::optional<Vector3>& serverPlace)
    {
        budget = std::min(allowedSpeed * BurstSeconds, budget + allowedSpeed * (lastTime >= 0.0 ? now - lastTime : 0.0));
        lastTime = now;
        if (sentPlace && now - sentTime > SentPlaceSeconds)
        {
            sentPlace.reset();
        }
        if (sentPlace && Apart(place, *sentPlace) <= PlaceReach)
        {
            sentPlace.reset();
        }
        else if (taken ? Driven(place, *taken) <= budget : !sentPlace)  // the first place: any, unless one was sent
        {
            budget -= taken ? Driven(place, *taken) : 0.0f;
        }
        else if (!serverPlace || Apart(place, *serverPlace) > PlaceReach)
        {
            return false;
        }
        taken = place;
        return true;
    }

    static float Apart(const Vector3& a, const Vector3& b) { return std::hypot(a.x - b.x, a.z - b.z); }  // y is up
    // from the place before: a climb counts, a fall does not
    static float Driven(const Vector3& place, const Vector3& from)
    {
        return std::hypot(place.x - from.x, std::max(place.y - from.y, 0.0f), place.z - from.z);
    }
};
