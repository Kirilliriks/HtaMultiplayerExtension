// ServerPartDamageManager.cpp

#include "server/ServerPartDamageManager.h"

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
    // the hits a part keeps for late joiners (the older ones' bullet holes are not sent)
    constexpr std::size_t MaximumKeptHits = 24;

    // The host's values went up: a repair (the part's health, or a group's).
    bool Rose(const ScenePartDamage& before, const ScenePartDamage& now)
    {
        if (before.health >= 0.0f && now.health > before.health)
        {
            return true;
        }
        for (std::size_t index = 0; index < before.groups.size() && index < now.groups.size(); ++index)
        {
            if (now.groups[index].health > before.groups[index].health)
            {
                return true;
            }
        }
        return false;
    }

    bool SameValues(const ScenePartDamage& before, const ScenePartDamage& now)
    {
        return before.health == now.health && before.groups == now.groups;
    }

    std::size_t CountParts(const std::vector<SceneVehicleDamage>& vehicles)
    {
        std::size_t count = 0;
        for (const SceneVehicleDamage& vehicle : vehicles)
        {
            count += vehicle.parts.size();
        }
        return count;
    }
}

void ServerPartDamageManager::ForgetAll()
{
    PartDamageManager::ForgetAll();
    sent.clear();
    sentWheels.clear();
    keptHits.clear();
    loggedVehicles.clear();
}

void ServerPartDamageManager::UpdateRole()
{
    listener.SetBlockWheelBreaks(false);
    UpdateServer();
}

// The tick's hits first: a client repeats them on the values it has, then takes the new values.
void ServerPartDamageManager::UpdateServer()
{
    const std::vector<PartDamageListener::Hit> hits = listener.TakeHits();
    const std::set<int> changed = listener.TakeChanged();
    if (!shareVehicle)
    {
        return;
    }
    SendHits(hits);
    if (changed.empty())
    {
        return;
    }
    std::vector<SceneVehicleDamage> vehicles;
    for (const int vehicleId : changed)
    {
        const EngineVehicle* const vehicle = EngineVehicle::Find(vehicleId);
        if (vehicle == nullptr)
        {
            sent.erase(vehicleId);
            sentWheels.erase(vehicleId);
            keptHits.erase(vehicleId);
            continue;
        }
        const SharedVehicleReference reference = shareVehicle(vehicleId);
        if (reference.kind == SharedVehicleReference::Kind::None)
        {
            continue;  // a vehicle the clients do not know (a workshop's truck for sale, ...)
        }
        std::map<std::string, ScenePartDamage>& last = sent[vehicleId];
        SceneVehicleDamage damage;
        damage.vehicle = reference;
        for (ReadPart& part : ReadParts(*vehicle))
        {
            const auto before = last.find(part.damage.slotName);
            if (before == last.end() ? !part.damaged : SameValues(before->second, part.damage))
            {
                continue;  // as the clients have it (a part never sent is whole there)
            }
            part.damage.repaired = before != last.end() && Rose(before->second, part.damage);
            if (part.damage.repaired)
            {
                const auto kept = keptHits.find(vehicleId);
                if (kept != keptHits.end())
                {
                    kept->second.erase(part.damage.slotName);  // the repair cleared its bullet holes
                }
            }
            last[part.damage.slotName] = part.damage;
            damage.parts.push_back(std::move(part.damage));
        }
        damage.brokenWheels = vehicle->GetBrokenWheels();
        const bool wheelsChanged = std::exchange(sentWheels[vehicleId], damage.brokenWheels) != damage.brokenWheels;
        if (!damage.parts.empty() || wheelsChanged)
        {
            if (loggedVehicles.insert(vehicleId).second)
            {
                Log::Write("part damage: vehicle {} ({} {}): {} part(s) sent; its next changes follow silently",
                           vehicleId, static_cast<int>(reference.kind), reference.id, damage.parts.size());
            }
            vehicles.push_back(std::move(damage));
        }
    }
    if (vehicles.empty() || !session.IsConnected())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitVehicleDamages(vehicles))
    {
        serverSession.SendSceneEvent(part);
    }
}

// Each hit on a vehicle the clients know, in their order, with what did it (a client skips its
// own truck's); kept without damage and source for late joiners.
void ServerPartDamageManager::SendHits(const std::vector<PartDamageListener::Hit>& hits)
{
    std::vector<SceneVehicleHits> vehicles;
    for (const PartDamageListener::Hit& hit : hits)
    {
        if (hit.slotName.size() > NetworkProtocol::MaximumSlotNameLength)
        {
            continue;
        }
        const SharedVehicleReference reference = shareVehicle(hit.vehicleId);
        if (reference.kind == SharedVehicleReference::Kind::None)
        {
            continue;
        }
        if (vehicles.empty() || vehicles.back().vehicle != reference)
        {
            vehicles.emplace_back().vehicle = reference;
        }
        ScenePartHit& sceneHit = vehicles.back().hits.emplace_back();
        sceneHit.slotName = hit.slotName;
        sceneHit.source = hit.sourceId >= 0 ? shareVehicle(hit.sourceId) : SharedVehicleReference();
        std::copy(std::begin(hit.hit.hit), std::end(hit.hit.hit), sceneHit.hit.begin());
        sceneHit.amount = hit.hit.amount;
        sceneHit.decal = hit.hit.decal;

        std::deque<ScenePartHit>& kept = keptHits[hit.vehicleId][hit.slotName];
        kept.push_back(sceneHit);
        kept.back().source = SharedVehicleReference();
        kept.back().amount = 0.0f;
        if (kept.size() > MaximumKeptHits)
        {
            kept.pop_front();
        }
    }
    if (vehicles.empty() || !session.IsConnected())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitVehicleHits(vehicles))
    {
        serverSession.SendSceneEvent(part);
    }
}

// What the clients get when a truck spawns is what they have from then on (the parts' last sent).
std::vector<SceneVehicleDamage> ServerPartDamageManager::CollectDamages()
{
    std::vector<SceneVehicleDamage> vehicles;
    if (!started || !shareVehicle)
    {
        return vehicles;
    }
    for (const int objectId : EngineObject::GetAllIds())
    {
        const EngineVehicle* const vehicle = EngineVehicle::Find(objectId);
        if (vehicle == nullptr)
        {
            continue;
        }
        const SharedVehicleReference reference = shareVehicle(objectId);
        if (reference.kind == SharedVehicleReference::Kind::None)
        {
            continue;
        }
        std::map<std::string, ScenePartDamage>& last = sent[objectId];
        SceneVehicleDamage damage;
        damage.vehicle = reference;
        for (ReadPart& part : ReadParts(*vehicle))
        {
            if (!part.damaged && !last.contains(part.damage.slotName))
            {
                continue;  // whole, in every game
            }
            last[part.damage.slotName] = part.damage;
            if (part.damaged)
            {
                damage.parts.push_back(std::move(part.damage));
            }
        }
        damage.brokenWheels = vehicle->GetBrokenWheels();
        sentWheels[objectId] = damage.brokenWheels;
        if (!damage.parts.empty() || damage.brokenWheels != 0)
        {
            vehicles.push_back(std::move(damage));
        }
    }
    Log::Write("part damage: {} damaged part(s) of {} vehicle(s) for the spawned truck", CountParts(vehicles),
               vehicles.size());
    return vehicles;
}

// After the damage: a late joiner's copies get the bullet holes and the broken groups' fire.
std::vector<SceneVehicleHits> ServerPartDamageManager::CollectHits()
{
    std::vector<SceneVehicleHits> vehicles;
    if (!started || !shareVehicle)
    {
        return vehicles;
    }
    std::size_t count = 0;
    for (auto vehicle = keptHits.begin(); vehicle != keptHits.end();)
    {
        if (EngineVehicle::Find(vehicle->first) == nullptr)
        {
            vehicle = keptHits.erase(vehicle);
            continue;
        }
        const SharedVehicleReference reference = shareVehicle(vehicle->first);
        if (reference.kind != SharedVehicleReference::Kind::None)
        {
            SceneVehicleHits& hits = vehicles.emplace_back();
            hits.vehicle = reference;
            for (const auto& [slotName, kept] : vehicle->second)
            {
                hits.hits.insert(hits.hits.end(), kept.begin(), kept.end());
            }
            count += hits.hits.size();
            if (hits.hits.empty())
            {
                vehicles.pop_back();
            }
        }
        ++vehicle;
    }
    Log::Write("part damage: {} kept hit(s) on {} vehicle(s) for the spawned truck", count, vehicles.size());
    return vehicles;
}
