// ShotsManager.cpp

#include "multiplayer/ShotsManager.h"

#include "multiplayer/VehiclesManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "data/VehiclePrototypes.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <limits>
#include <string>
#include <string_view>
#include <utility>

bool ShotsManager::Start(const WorldVehiclesManager& newWorldVehicles, const VehiclesManager& newPlayers)
{
    worldVehicles = &newWorldVehicles;
    players = &newPlayers;
    if (!RegisterListener<&ShotsManager::OnGunShot>() || !RegisterListener<&ShotsManager::OnVehicleDamage>() ||
        !RegisterListener<&ShotsManager::OnVehicleDamaged>() || !RegisterListener<&ShotsManager::OnVehicleHealthLost>() ||
        !RegisterListener<&ShotsManager::OnVehiclePartHealthChanged>() ||
        !RegisterListener<&ShotsManager::OnGunShotResolved>())
    {
        return false;
    }
    StartRole();
    started = true;
    return true;
}

void ShotsManager::ForgetAll()
{
    levelFirstShot = lastShot;
    armorHit = {};
    queuedHits.clear();
    firedByGun.clear();
}

void ShotsManager::Update(double newNow)
{
    now = newNow;
    ++tick;
    VehiclePuppetController::SetGunsFromShots(FiresFromShots() && started);
    if (!started || !session.IsStarted())
    {
        return;
    }
    UpdateRole();
}

void ShotsManager::LogArmor(const QueuedHit& hit, int serverObjectId, const EngineVehicle& vehicle, float damage, float health) const
{
    const auto part = [&vehicle](std::string_view slot)
    {
        const std::string name(slot);
        const std::optional<EngineVehicle::PartHealth> own = vehicle.GetPartHealth(name);
        return own ? std::format("{} {} {:.1f}/{:.1f}", slot, vehicle.GetPartPrototypeId(name), own->health, own->maximum)
                   : std::format("{} none", slot);
    };
    const auto [known, hidden] = DescribeServerHealth(serverObjectId);
    Log::Write("armor: world vehicle {}: hit of {:.2f} on {} took {:.2f} (scale {:.3f}), health {:.1f}, the host's last {}, hidden {:.1f}; {}, {}; shot {}",
               serverObjectId, hit.amount, hit.slot, damage, hit.amount > 0.0f ? damage / hit.amount : 0.0f, health, known, hidden,
               part(VehiclePrototypes::CabinSlot), part(VehiclePrototypes::BasketSlot), hit.shot);
}

// The hit is decided, its health loss queued: an own hit counts as waiting from here on.
void ShotsManager::OnVehicleDamaged(const VehicleDamagedEvent& event)
{
    if (!session.IsStarted())
    {
        return;
    }
    const int serverObjectId = FindOwnHitTarget(event);
    if (serverObjectId < 0)
    {
        return;
    }
    const bool logged = armorHit.objectId == event.objectId;
    queuedHits[serverObjectId].push_back({lastShot, logged ? armorHit.amount : 0.0f, logged ? armorHit.slot : std::string(), now});
    armorHit = {};
}

// The engine lowers the health, no frame has shown it yet.
EventResult ShotsManager::OnVehicleHealthLost(VehicleHealthLostEvent& event)
{
    if (queuedHits.empty() || !session.IsStarted())
    {
        return EventResult::Continue;
    }
    const int serverObjectId = ToServerObjectId(event.objectId);
    const auto hits = queuedHits.find(serverObjectId);
    if (hits == queuedHits.end() || hits->second.empty())
    {
        return EventResult::Continue;
    }
    const QueuedHit hit = hits->second.front();
    hits->second.pop_front();
    if (hits->second.empty())
    {
        queuedHits.erase(hits);
    }
    const float damage = event.healthBefore - event.healthAfter;
    OnOwnHitHealthLost(serverObjectId, hit.shot, damage, event);
    if (detailedLogs)
    {
        if (const EngineVehicle* const vehicle = EngineVehicle::Find(event.objectId))
        {
            LogArmor(hit, serverObjectId, *vehicle, damage, event.healthAfter);
        }
    }
    return EventResult::Continue;
}


std::string ShotsManager::DescribeNear(const std::vector<NearVehicle>& vehicles, const Vector3& muzzle, const Vector3& direction)
{
    std::string text;
    for (const auto& [id, position] : vehicles)
    {
        const float along = (position - muzzle).Dot(direction);
        const float off = (position - (muzzle + direction * along)).Length();
        if (along > -RayReach && along < RayLength && off <= RayReach)
        {
            text += std::format(" {} ({:.2f}, {:.2f}, {:.2f}) off {:.2f} m at {:.0f} m", id, position.x, position.y, position.z, off, along);
        }
    }
    return text.empty() ? " none" : text;
}

void ShotsManager::OnVehiclePartHealthChanged(const VehiclePartHealthChangedEvent& event)
{
    if (detailedLogs && event.vehicleObjectId == armorHit.objectId && event.slotName != nullptr)
    {
        armorHit.slot = event.slotName;
    }
}

void ShotsManager::OnGunShotResolved(const GunShotResolvedEvent& event)
{
    if (!detailedLogs)
    {
        return;
    }
    std::deque<std::uint32_t>& fired = firedByGun[event.gunObjectId];
    const std::uint32_t number = fired.empty() ? 0 : fired.front();
    if (!fired.empty())
    {
        fired.pop_front();
    }
    const SharedVehicleReference reference = worldVehicles->ShareVehicle(event.vehicleObjectId, *players);
    Log::Write("shot {} on the host: {} ({} of the targets' geoms met)", number,
               event.targetGeoms < 0 ? std::string("its bullet was gone before the rewound test")
               : event.hit == 0      ? std::string("the ray hit nothing")
               : event.vehicleObjectId < 0 ? std::format("the ray hit something else at {:.1f} m", event.distance)
                                           : std::format("the ray hit vehicle ({} {}) at {:.1f} m", static_cast<int>(reference.kind),
                                                         reference.id, event.distance),
               event.targetGeoms);
}

EventResult ShotsManager::OnVehicleDamage(const VehicleDamageEvent& event)
{
    if (detailedLogs)
    {
        armorHit = ArmorHit{event.objectId, event.amount, {}};
    }
    return EventResult::Continue;
}
