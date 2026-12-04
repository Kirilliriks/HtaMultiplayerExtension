// StaticAutoGunPuppetController.h
//
// A client's turret of the level (EngineStaticAutoGun) as a copy of the host's turret of the same
// key. It does nothing of its own (controlled: no target search, no aiming, no firing). Each update
// its gun turns to the point the host's turret aimed it at, by the game's own Gun::SetTarget with
// this update's step, and fires (the game's SetFiring, as the player's fire button gives it) while
// the host's does - the host's turret aims exactly when it fires. Without an aim of the host for
// AimTimeoutSeconds it holds its fire and its gun stays where it is, as the host's does when its
// target is out of reach. Its health goes down to the host's through the turret's own damage (from
// this game's copy of the host's damage source), so at 0 the game's own death runs - the gun comes
// off, the destroyed model, the explosion - with the host's killer. Its own hits are blocked
// (StaticAutoGunsListener): only the host's game decides its health.

#pragma once

#include "multiplayer/objects/PuppetController.h"
#include "math/MathTypes.h"
#include "network/StaticAutoGunState.h"

#include <string>

class StaticAutoGunPuppetController : public PuppetController
{
public:
    static constexpr float HealthTolerance = 0.01f;     // the engine's smallest damage
    static constexpr double AimTimeoutSeconds = 0.25;   // the host aims every update while it fires

    StaticAutoGunPuppetController(int objectId, std::string logName);

    // This game's turret (the object id it was made for).
    int GetObjectId() const { return objectId; }

    // The host's turret aimed its gun at the point (and fired) in one of its updates.
    void SetAim(const Vector3& point, double now);

    // One update of this game (step: its game time): the gun turned to the host's aim and fired, or
    // its fire held. False when the turret is gone.
    bool Update(float step, double now);

    // The host's turret's health and death; damageSourceObjectId: this game's copy of its damage
    // source (-1: none, or not known here).
    void FollowHealth(const StaticAutoGunState& state, int damageSourceObjectId);

    // Its own update again (nothing when the turret is gone).
    void Release() override;

private:
    int objectId = -1;
    Vector3 aimPoint;
    double aimTime = -1.0;  // when the host's last aim came (-1: none yet)
    bool firing = false;    // the fire order given last update
};
