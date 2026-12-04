// ClientPartDamageManager.cpp

#include "client/ClientPartDamageManager.h"

#include "data/VehiclePrototypes.h"
#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineObject.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
    // a host's damage of a vehicle that did not appear here by then is dropped
    constexpr double PendingTimeoutSeconds = 60.0;

    // the hits that wait for a vehicle here
    constexpr std::size_t MaximumWaitingHits = 256;
}

void ClientPartDamageManager::ForgetAll()
{
    PartDamageManager::ForgetAll();
    pending.clear();
    loggedMismatches.clear();
    loggedReplayFailures.clear();
}

void ClientPartDamageManager::UpdateRole()
{
    listener.SetBlockWheelBreaks(session.IsStarted());
    ownTruck = {SharedVehicleReference::Kind::Player, session.GetLocalPlayerId()};
    UpdateClient();
}

void ClientPartDamageManager::UpdateClient()
{
    listener.TakeChanged();  // this game's own changes are not the host's
    listener.TakeHits();
    if (!listener.TakeVehiclesShown() || pending.empty())
    {
        return;
    }
    for (auto waiting = pending.begin(); waiting != pending.end();)
    {
        if (ApplyVehicle(waiting->second.damage.vehicle, waiting->second.damage.parts, waiting->second.hits,
                         waiting->second.damage.brokenWheels))
        {
            waiting = pending.erase(waiting);
        }
        else if (lastNow - waiting->second.receivedTime > PendingTimeoutSeconds)
        {
            Log::Write("part damage: the host's vehicle ({} {}) did not appear here within {:.0f} s; its damage dropped",
                       static_cast<int>(waiting->first.first), waiting->first.second, PendingTimeoutSeconds);
            if (syncInspector)
            {
                if (std::optional<std::string> state = syncInspector->ExplainMissingVehicle(waiting->second.damage.vehicle))
                {
                    syncInspector->ReportDesync(DesyncReport::DamagedVehicleNeverAppeared(waiting->second.damage.vehicle,
                                                                                          PendingTimeoutSeconds, std::move(*state)));
                }
            }
            waiting = pending.erase(waiting);
        }
        else
        {
            ++waiting;
        }
    }
}

void ClientPartDamageManager::Apply(const SceneEvents::VehicleHits& sceneEvent)
{
    for (const SceneVehicleHits& hits : sceneEvent.vehicleHits)
    {
        ApplyHits(hits);
    }
}

void ClientPartDamageManager::Apply(const SceneEvents::VehicleDamages& sceneEvent)
{
    for (const SceneVehicleDamage& damage : sceneEvent.vehicleDamages)
    {
        const VehicleKey key{static_cast<std::uint8_t>(damage.vehicle.kind), damage.vehicle.id};
        const auto waiting = pending.find(key);
        if (waiting == pending.end())
        {
            if (!ApplyVehicle(damage.vehicle, damage.parts, {}, damage.brokenWheels))
            {
                pending.emplace(key, Pending{damage, {}, lastNow});
            }
            continue;
        }
        // after what waits (a newer value of a part replaces the waiting one)
        std::vector<ScenePartDamage>& parts = waiting->second.damage.parts;
        for (const ScenePartDamage& part : damage.parts)
        {
            const auto same = std::ranges::find(parts, part.slotName, &ScenePartDamage::slotName);
            if (same == parts.end())
            {
                parts.push_back(part);
            }
            else
            {
                const bool repaired = same->repaired || part.repaired;
                *same = part;
                same->repaired = repaired;
            }
        }
        waiting->second.damage.brokenWheels |= damage.brokenWheels;
        waiting->second.receivedTime = lastNow;
        if (ApplyVehicle(waiting->second.damage.vehicle, waiting->second.damage.parts, waiting->second.hits,
                         waiting->second.damage.brokenWheels))
        {
            pending.erase(waiting);
        }
    }
}

// The host's hits on one vehicle, but not the own truck's on another vehicle: that hit ran here
// when it happened (GameMode lets it through).
// The host says something hit a vehicle: this game should have what did it (a hit kept for a late joiner
// names no source).
void ClientPartDamageManager::ReportMissingSources(const SceneVehicleHits& vehicleHits)
{
    if (!syncInspector || !findVehicle)
    {
        return;
    }
    for (const ScenePartHit& hit : vehicleHits.hits)
    {
        if (hit.source.kind != SharedVehicleReference::Kind::None && findVehicle(hit.source) < 0)
        {
            if (std::optional<std::string> state = syncInspector->ExplainMissingVehicle(hit.source))
            {
                syncInspector->ReportDesync(DesyncReport::DamageByUnexistedSource(hit.source, vehicleHits.vehicle, hit.slotName,
                                                                                  hit.amount, std::move(*state)));
            }
        }
    }
}

void ClientPartDamageManager::ApplyHits(const SceneVehicleHits& vehicleHits)
{
    ReportMissingSources(vehicleHits);
    std::vector<ScenePartHit> hits;
    for (const ScenePartHit& hit : vehicleHits.hits)
    {
        if (hit.source.kind == SharedVehicleReference::Kind::None || hit.source != ownTruck ||
            vehicleHits.vehicle == ownTruck)
        {
            hits.push_back(hit);
        }
    }
    if (hits.empty())
    {
        return;
    }
    const VehicleKey key{static_cast<std::uint8_t>(vehicleHits.vehicle.kind), vehicleHits.vehicle.id};
    auto waiting = pending.find(key);
    if (waiting == pending.end())
    {
        if (ApplyVehicle(vehicleHits.vehicle, {}, hits))
        {
            return;
        }
        waiting = pending.emplace(key, Pending{}).first;
        waiting->second.damage.vehicle = vehicleHits.vehicle;
    }
    AddWaitingHits(waiting->second, hits);
    waiting->second.receivedTime = lastNow;
    if (ApplyVehicle(waiting->second.damage.vehicle, waiting->second.damage.parts, waiting->second.hits,
                     waiting->second.damage.brokenWheels))
    {
        pending.erase(waiting);
    }
}

// A waiting hit's damage comes with the values (applied before it): it keeps its bullet hole and
// a broken group's fire.
void ClientPartDamageManager::AddWaitingHits(Pending& waiting, const std::vector<ScenePartHit>& hits)
{
    for (ScenePartHit hit : hits)
    {
        hit.amount = 0.0f;
        waiting.hits.push_back(std::move(hit));
    }
    if (waiting.hits.size() > MaximumWaitingHits)
    {
        waiting.hits.erase(waiting.hits.begin(),
                           waiting.hits.begin() + static_cast<std::ptrdiff_t>(waiting.hits.size() - MaximumWaitingHits));
    }
}

bool ClientPartDamageManager::ApplyVehicle(const SharedVehicleReference& reference, const std::vector<ScenePartDamage>& parts,
                                     const std::vector<ScenePartHit>& hits, std::uint32_t brokenWheels)
{
    const int vehicleId = findVehicle ? findVehicle(reference) : -1;
    EngineVehicle* const vehicle = vehicleId >= 0 ? EngineVehicle::Find(vehicleId) : nullptr;
    if (vehicle == nullptr)
    {
        return false;
    }
    const std::uint32_t toBreak = brokenWheels & ~vehicle->GetBrokenWheels();
    for (int wheelIndex = 0; wheelIndex < 32; ++wheelIndex)
    {
        if ((toBreak >> wheelIndex & 1) != 0)
        {
            vehicle->BreakWheel(wheelIndex);
        }
    }
    for (const ScenePartDamage& part : parts)
    {
        ApplyPart(*vehicle, vehicleId, part);
    }
    for (const ScenePartHit& hit : hits)
    {
        ReplayHit(*vehicle, vehicleId, hit);
    }
    return true;
}

// As the hit ran in the host's game: on this copy of the part it hits the same spot.
void ClientPartDamageManager::ReplayHit(EngineVehicle& vehicle, int vehicleId, const ScenePartHit& hit)
{
    EngineProtocolPartHit partHit{};
    std::copy(hit.hit.begin(), hit.hit.end(), std::begin(partHit.hit));
    partHit.amount = hit.amount;
    partHit.decal = hit.decal;
    if (!vehicle.ReplayPartHit(hit.slotName, partHit) && loggedReplayFailures.insert({vehicleId, hit.slotName}).second)
    {
        Log::Write("part damage: vehicle {} '{}': the host's hit NOT repeated (no such part or model here)", vehicleId,
                   hit.slotName);
    }
}

// The part's health first: a rise is a repair here too (the game raises every group and clears
// the bullet holes), then the groups as the host's are.
void ClientPartDamageManager::ApplyPart(EngineVehicle& vehicle, int vehicleId, const ScenePartDamage& part)
{
    if (part.health >= 0.0f)
    {
        const std::optional<EngineVehicle::PartHealth> own = vehicle.GetPartHealth(part.slotName);
        if (own && (part.repaired ? part.health != own->health : part.health < own->health))
        {
            vehicle.SetPartHealth(part.slotName, part.health);
        }
    }
    if (part.groups.empty())
    {
        return;
    }
    std::optional<std::vector<EngineVehicle::PartGroup>> groups = vehicle.GetPartGroups(part.slotName);
    if (!groups || groups->size() != part.groups.size())
    {
        if (loggedMismatches.insert({vehicleId, part.slotName}).second)
        {
            Log::Write("part damage: vehicle {} '{}' has {} group(s) here, {} on the host; left as it is", vehicleId,
                       part.slotName, groups ? static_cast<int>(groups->size()) : -1, part.groups.size());
            if (syncInspector)
            {
                syncInspector->ReportDesync(DesyncReport::PartGroupCountDiffers(
                    vehicleId, part.slotName, static_cast<std::int64_t>(part.groups.size()),
                    groups ? static_cast<std::int64_t>(groups->size()) : 0));
            }
        }
        return;
    }
    bool changed = false;
    for (std::size_t index = 0; index < groups->size(); ++index)
    {
        EngineVehicle::PartGroup& own = (*groups)[index];
        const ScenePartDamage::Group& host = part.groups[index];
        if ((part.repaired || host.health <= own.health) && (own.health != host.health || own.state != host.state))
        {
            own.health = host.health;
            own.state = host.state;
            changed = true;
        }
    }
    if (changed && !vehicle.SetPartGroups(part.slotName, *groups))
    {
        Log::Write("part damage: vehicle {} '{}': the host's groups NOT written", vehicleId, part.slotName);
    }
}
