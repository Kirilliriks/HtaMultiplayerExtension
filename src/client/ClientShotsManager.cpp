// ClientShotsManager.cpp

#include "client/ClientShotsManager.h"

#include "multiplayer/VehiclesManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "multiplayer/objects/VehiclePuppetController.h"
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

namespace
{
    constexpr double PredictionSeconds = 2.0;    // a shot the host never answered stops counting
    constexpr double QueuedHitSeconds = 0.5;     // a hit the engine dropped (a friend, too little) stops waiting
    constexpr double ContactGapSeconds = 0.3;    // a contact after this long without one is a new ram
}

void ClientShotsManager::StartRole()
{
    clientSession.SetShotResultsHandler([this](const NetworkProtocol::ShotResultsPacket& results) { TakeResults(results); });
    if (!RegisterListener<&ClientShotsManager::OnVehicleContact>())
    {
        Log::Write("shots: this truck's rams of world vehicles are not sent (no VehicleContactEvent)");
    }
}

// client: the start of a contact of the own truck and another vehicle the server knows (the physics' contacts come each
// step while they touch, the first has the speed they met with)
void ClientShotsManager::OnVehicleContact(const VehicleContactEvent& event)
{
    if (!session.IsStarted() || clientSession.GetJoinStep() != ClientSession::JoinStep::Playing)
    {
        return;
    }
    const int ownId = EngineGame::GetOwnPlayerVehicleId();
    const bool ownFirst = ownId >= 0 && event.vehicleObjectId == ownId;
    if (!ownFirst && (ownId < 0 || event.otherVehicleObjectId != ownId))
    {
        return;
    }
    const int otherId = ownFirst ? event.otherVehicleObjectId : event.vehicleObjectId;
    const auto last = contacts.find(otherId);
    const bool newContact = last == contacts.end() || now - last->second > ContactGapSeconds;
    contacts[otherId] = now;
    if (!newContact || queuedRams.size() >= NetworkProtocol::MaximumRamsPerPacket)
    {
        return;
    }
    // a world vehicle's copy by the server's id (ShareVehicle knows only the server's own), another player's truck by
    // its player
    const int serverObjectId = worldVehicles->FindServerObjectId(otherId);
    const SharedVehicleReference other = serverObjectId >= 0
                                             ? SharedVehicleReference{SharedVehicleReference::Kind::World, serverObjectId}
                                             : worldVehicles->ShareVehicle(otherId, *players);
    if (other.kind == SharedVehicleReference::Kind::None)
    {
        if (detailedLogs)
        {
            Log::Write("ram: own truck touched vehicle {}, which the server does not know: not sent", otherId);
        }
        return;
    }
    const float side = ownFirst ? 1.0f : -1.0f;  // the normal from the truck's side, as the server's contact puts it first
    const float* const velocity = ownFirst ? event.linearVelocity : event.otherLinearVelocity;
    NetworkProtocol::Ram ram;
    const double shown = clientSession.EstimateServerTime(now) + session.GetStateLeadSeconds(session.GetLocalPlayerId());
    ram.viewTime = static_cast<std::uint32_t>(std::max(0.0, shown) * 1000.0);
    ram.vehicle = other;
    const char* const ownSlot = ownFirst ? event.slotName : event.otherSlotName;
    const char* const vehicleSlot = ownFirst ? event.otherSlotName : event.slotName;
    ram.slot = ownSlot != nullptr ? ownSlot : "";
    ram.vehicleSlot = vehicleSlot != nullptr ? vehicleSlot : "";
    ram.point = {event.point[0], event.point[1], event.point[2]};
    ram.normal = {event.normal[0] * side, event.normal[1] * side, event.normal[2] * side};
    ram.velocity = {velocity[0], velocity[1], velocity[2]};
    queuedRams.push_back(ram);
    if (detailedLogs)
    {
        Log::Write("ram: own truck ({}) and {} {} ({}) at {:.1f} m/s, host time {}", ram.slot,
                   other.kind == SharedVehicleReference::Kind::Player ? "player" : "vehicle", other.id, ram.vehicleSlot,
                   ram.velocity.Length(), ram.viewTime);
    }
}

void ClientShotsManager::ForgetAll()
{
    ShotsManager::ForgetAll();
    queued.clear();
    queuedRams.clear();
    contacts.clear();
    predictions.clear();
    serverHealths.clear();
}

void ClientShotsManager::ForgetVehicle(int serverObjectId)
{
    queuedHits.erase(serverObjectId);
    predictions.erase(serverObjectId);
    serverHealths.erase(serverObjectId);
}

void ClientShotsManager::UpdateRole()
{
    if (!queued.empty() || !queuedRams.empty())
    {
        NetworkProtocol::ShotsPacket packet;
        packet.shots = std::move(queued);
        packet.rams = std::move(queuedRams);
        queued.clear();
        queuedRams.clear();
        clientSession.SendShots(packet);  // not playing: nothing to count them for
    }
    std::erase_if(contacts, [this](const auto& entry) { return now - entry.second > ContactGapSeconds; });
    for (auto entry = predictions.begin(); entry != predictions.end();)
    {
        std::deque<Prediction>& list = entry->second;
        while (!list.empty() && now - list.front().time > PredictionSeconds)
        {
            list.pop_front();
        }
        entry = list.empty() ? predictions.erase(entry) : std::next(entry);
    }
    for (auto entry = queuedHits.begin(); entry != queuedHits.end();)
    {
        std::deque<QueuedHit>& list = entry->second;
        while (!list.empty() && now - list.front().time > QueuedHitSeconds)
        {
            list.pop_front();
        }
        entry = list.empty() ? queuedHits.erase(entry) : std::next(entry);
    }
}

int ClientShotsManager::FindOwnHitTarget(const VehicleDamagedEvent& event) const
{
    const int ownTruckId = EngineGame::GetOwnPlayerVehicleId();
    const bool own = ownTruckId >= 0 && event.damageSourceObjectId == ownTruckId;
    return own ? worldVehicles->FindServerObjectId(event.objectId) : -1;
}

int ClientShotsManager::ToServerObjectId(int objectId) const
{
    return worldVehicles->FindServerObjectId(objectId);
}

std::pair<std::string, float> ClientShotsManager::DescribeServerHealth(int serverObjectId) const
{
    const auto known = serverHealths.find(serverObjectId);
    return known != serverHealths.end() ? std::pair(std::format("{:.1f}", known->second.health), known->second.hidden)
                                      : std::pair(std::string("?"), 0.0f);
}

// The own hit comes off the hidden health first, only the rest off the copy's.
void ClientShotsManager::OnOwnHitHealthLost(int serverObjectId, std::uint32_t shot, float damage, VehicleHealthLostEvent& event)
{
    std::deque<Prediction>& waiting = predictions[serverObjectId];
    const auto known = serverHealths.find(serverObjectId);
    float hidden = 0.0f;
    if (known != serverHealths.end())
    {
        hidden = waiting.empty() ? std::max(known->second.health - event.healthBefore, 0.0f) : known->second.hidden;
    }
    const float absorbed = std::min(hidden, damage);
    if (known != serverHealths.end())
    {
        known->second.hidden = hidden - absorbed;
    }
    waiting.push_back({shot, damage, now});
    event.healthAfter = std::max(event.healthAfter + absorbed, VehiclePuppetController::MinimumHealth);
}

// client: the own truck's guns' shots, as its game fires them (Fire's own: the host's).
void ClientShotsManager::OnOwnGunShot(const GunShotEvent& event)
{
    if (event.byApi != 0 || !session.IsStarted() || clientSession.GetJoinStep() != ClientSession::JoinStep::Playing)
    {
        return;
    }
    const int ownId = EngineGame::GetOwnPlayerVehicleId();
    if (ownId < 0 || ownId != event.vehicleObjectId)
    {
        return;
    }
    const EngineVehicle* const ownVehicle = EngineVehicle::Find(ownId);
    const std::vector<EngineGun*> guns = ownVehicle != nullptr ? ownVehicle->GetGuns() : std::vector<EngineGun*>();
    // the gun that shot: a CompoundGun's members are in the guns one by one (EngineVehicle::GetGuns)
    const auto weapon = std::ranges::find_if(guns, [&](const EngineGun* gun) { return gun->GetId() == event.gunObjectId; });
    if (weapon == guns.end() || weapon - guns.begin() > 255 || queued.size() >= NetworkProtocol::MaximumShotsPerPacket)
    {
        return;
    }
    NetworkProtocol::Shot shot;
    shot.number = ++lastShot;
    shot.weapon = static_cast<std::uint8_t>(weapon - guns.begin());
    shot.muzzle = {event.muzzle[0], event.muzzle[1], event.muzzle[2]};
    shot.direction = {event.direction[0], event.direction[1], event.direction[2]};
    if (const int serverObjectId = worldVehicles->FindServerObjectId(event.targetObjectId); serverObjectId >= 0)
    {
        shot.target = {SharedVehicleReference::Kind::World, serverObjectId};
    }
    else
    {
        shot.target = worldVehicles->ShareVehicle(event.targetObjectId, *players);  // another player's truck
    }
    // the newest state's time, plus the lead this game's copies are drawn ahead of it: what it showed
    const double shown = clientSession.EstimateServerTime(now) + session.GetStateLeadSeconds(session.GetLocalPlayerId());
    shot.viewTime = static_cast<std::uint32_t>(std::max(0.0, shown) * 1000.0);
    queued.push_back(shot);
    if (detailedLogs)
    {
        std::vector<NearVehicle> near;
        for (const auto& [serverObjectId, remote] : clientSession.GetWorldVehicles())
        {
            const int objectId = worldVehicles->FindSharedVehicle({SharedVehicleReference::Kind::World, serverObjectId},
                                                                  session.GetLocalPlayerId(), *players);
            const EnginePhysicObject* const vehicle = objectId >= 0 ? EnginePhysicObject::Find(objectId) : nullptr;
            const std::optional<Vector3> position = vehicle != nullptr ? vehicle->GetPosition() : std::nullopt;
            if (position)
            {
                near.emplace_back(serverObjectId, *position);
            }
        }
        Log::Write("shot {}: gun {} muzzle ({:.2f}, {:.2f}, {:.2f}) direction ({:.4f}, {:.4f}, {:.4f}) host time {} ping {:.0f} ms; near:{}",
                   shot.number, shot.weapon, shot.muzzle.x, shot.muzzle.y, shot.muzzle.z, shot.direction.x,
                   shot.direction.y, shot.direction.z, shot.viewTime,
                   session.GetPing(session.GetLocalPlayerId()).value_or(-1.0) * 1000.0,
                   DescribeNear(near, shot.muzzle, shot.direction));
    }
}

void ClientShotsManager::TakeResults(const NetworkProtocol::ShotResultsPacket& results)
{
    std::map<int, float> predicted;  // detailed logs: per vehicle, this game's damage of the answered shots
    for (auto entry = predictions.begin(); entry != predictions.end();)
    {
        std::deque<Prediction>& list = entry->second;
        while (!list.empty() && list.front().shot <= results.lastShot)
        {
            predicted[entry->first] += list.front().damage;
            list.pop_front();
        }
        entry = list.empty() ? predictions.erase(entry) : std::next(entry);
    }
    for (const NetworkProtocol::ShotTargetHealth& target : results.targets)
    {
        if (target.vehicle.kind != SharedVehicleReference::Kind::World)
        {
            continue;
        }
        ServerHealth& known = serverHealths[target.vehicle.id];
        if (detailedLogs && predicted.contains(target.vehicle.id))
        {
            // the host's damage of the same shots against this game's (they should match)
            Log::Write("shots: world vehicle {} by shot {}: the host's health {:.1f} (took {}), this game's hits {:.1f}",
                       target.vehicle.id, results.lastShot, target.health,
                       known.answered >= 0.0f ? std::format("{:.1f}", known.answered - target.health) : std::string("?"),
                       predicted[target.vehicle.id]);
        }
        known.answered = target.health;
        // the same millisecond: the answer (sent after its shots were counted) is the newer
        if (results.serverTime >= known.serverTime)
        {
            known.health = target.health;
            known.serverTime = results.serverTime;
        }
    }
}

float ClientShotsManager::AdjustWorldHealth(int serverObjectId, float health, std::uint32_t serverStateTime)
{
    const auto [entry, first] = serverHealths.try_emplace(serverObjectId, ServerHealth{health, serverStateTime});
    if (!first && serverStateTime > entry->second.serverTime)
    {
        entry->second.health = health;
        entry->second.serverTime = serverStateTime;
    }
    return queuedHits.contains(serverObjectId) || predictions.contains(serverObjectId) ? std::numeric_limits<float>::max()
                                                                                   : entry->second.health;
}
