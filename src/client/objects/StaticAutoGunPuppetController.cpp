// StaticAutoGunPuppetController.cpp

#include "client/objects/StaticAutoGunPuppetController.h"

#include "logging/Log.h"
#include "objects/EngineGun.h"
#include "objects/EngineStaticAutoGun.h"

#include <utility>

namespace
{
    // a death's damage: more than the health left, so the health block reaches its minimum whatever
    // rounding its subtraction does (the block clamps it there)
    constexpr float DeathMargin = 1.0f;
}

StaticAutoGunPuppetController::StaticAutoGunPuppetController(int objectId, std::string logName)
    : PuppetController(std::move(logName)), objectId(objectId)
{
}

void StaticAutoGunPuppetController::SetAim(const Vector3& point, double now)
{
    aimPoint = point;
    aimTime = now;
}

bool StaticAutoGunPuppetController::Update(float step, double now)
{
    EngineStaticAutoGun* const turret = EngineStaticAutoGun::Find(objectId);
    if (turret == nullptr)
    {
        return false;
    }
    EngineGun* const gun = turret->IsDestroyed() ? nullptr : turret->GetGun();
    if (gun == nullptr)
    {
        firing = false;
        return true;
    }
    const bool aiming = aimTime >= 0.0 && now - aimTime <= AimTimeoutSeconds;
    if (aiming)
    {
        gun->SetTarget(aimPoint, step);
    }
    // as the host's think orders it every update while it aims; off once (the game keeps it off)
    if (aiming || firing)
    {
        gun->SetFiring(aiming);
    }
    firing = aiming;
    return true;
}

// Only down: a turret's health never rises in the game (no repair), and a client's own hits do
// not count, so a higher host health is one this game has not lowered yet.
void StaticAutoGunPuppetController::FollowHealth(const StaticAutoGunState& state, int damageSourceObjectId)
{
    EngineStaticAutoGun* const turret = EngineStaticAutoGun::Find(objectId);
    if (turret == nullptr || turret->IsDestroyed())
    {
        return;
    }
    const float health = turret->GetHealth();
    const float amount = state.destroyed ? health - turret->GetHealthMinimum() + DeathMargin : health - state.health;
    if (amount < HealthTolerance)
    {
        return;
    }
    turret->Damage(amount, damageSourceObjectId);
    // the engine takes no damage from a side that tolerates the turret's: this game's copy of the
    // source may not be on the host's side (a world vehicle's copy still on its own)
    if (damageSourceObjectId >= 0 && turret->GetHealth() == health)
    {
        turret->Damage(amount, -1);
    }
    if (state.destroyed)
    {
        Log::Write("{}: destroyed as the host's (damage source {})", logName, damageSourceObjectId);
    }
}

void StaticAutoGunPuppetController::Release()
{
    if (EngineStaticAutoGun* const turret = EngineStaticAutoGun::Find(objectId))
    {
        turret->SetControlled(false);
    }
}
