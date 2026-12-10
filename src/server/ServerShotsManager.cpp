// ServerShotsManager.cpp

#include "server/ServerShotsManager.h"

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

namespace
{
    constexpr float MuzzleTolerance = 4.0f;      // metres between the client's muzzle and the puppet gun's
    constexpr float DirectionTolerance = 0.82f;  // cosine: the client's direction within ~35 degrees of the puppet gun's
    constexpr double RateBurst = 3.0;            // shots a gun may have saved up
    constexpr double PingJitterSeconds = 0.2;    // a view time this far from the ping's is the ping's
    // The rocket lock as the host follows it. A client's aim point lies on the vehicle its cursor is on: within
    // AimReach of its centre (its size, its motion between the two games). The aim points come with the States
    // (late, about 10 a second), so a hold counts after LockTimeMargin of the game's time, and a gap in it
    // shorter than AimGapSeconds does not end it. A lock whose target lies behind where the player aims (beyond
    // about 100 degrees) is off the player's screen, where the game's lock ends.
    constexpr float AimReach = 8.0f;
    constexpr double LockTimeMargin = 0.6;
    constexpr double AimGapSeconds = 0.3;
    constexpr double StaleAimSeconds = 0.5;      // a State older than this says nothing of the aim now
    constexpr float BehindCosine = -0.17f;
    constexpr double StatsSeconds = 10.0;
    // a shot's answer waits this long: its ray hits in the second pass after it and the health
    // falls a frame later still, an earlier answer would not have it
    constexpr std::uint32_t AnswerDelayTicks = 4;

    Quaternion Nlerp(const Quaternion& a, const Quaternion& b, float t)
    {
        const float sign = a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w < 0.0f ? -1.0f : 1.0f;
        Quaternion q{a.x + (b.x * sign - a.x) * t, a.y + (b.y * sign - a.y) * t, a.z + (b.z * sign - a.z) * t,
                     a.w + (b.w * sign - a.w) * t};
        const float length = std::sqrt(q.x * q.x + q.y * q.y + q.z * q.z + q.w * q.w);
        if (length > 0.0f)
        {
            q = {q.x / length, q.y / length, q.z / length, q.w / length};
        }
        return q;
    }
}

void ServerShotsManager::StartRole()
{
    serverSession.SetShotsHandler([this](PlayerId playerId, const NetworkProtocol::ShotsPacket& shots) { TakeShots(playerId, shots); });
    if (!RegisterListener<&ServerShotsManager::OnVehicleContact>())
    {
        Log::Write("shots: a client's rams do the damage of its puppet's own contacts (no VehicleContactEvent)");
    }
}

// a client's puppet's own contact with another vehicle: held for its Ram (a bot's with a world vehicle is the server's
// own: it drives both)
EventResult ServerShotsManager::OnVehicleContact(const VehicleContactEvent& event)
{
    const auto clientOf = [this](int objectId) -> std::optional<PlayerId>
    {
        const std::optional<PlayerId> playerId = players->FindPlayerOfPuppet(objectId);
        return playerId && !serverSession.IsServerDriven(*playerId) ? playerId : std::nullopt;
    };
    const std::optional<PlayerId> first = clientOf(event.vehicleObjectId);
    const std::optional<PlayerId> second = first ? std::nullopt : clientOf(event.otherVehicleObjectId);
    if (!first && !second)
    {
        return EventResult::Continue;
    }
    const std::pair<int, int> pair = std::minmax(event.vehicleObjectId, event.otherVehicleObjectId);
    const auto lastContact = ownContacts.find(pair);
    const bool newContact = lastContact == ownContacts.end() || now - lastContact->second > ContactGapSeconds;
    ownContacts[pair] = now;
    if (!newContact)
    {
        return EventResult::Block;  // the rest of a contact
    }
    if (const auto open = openRams.find(pair); open != openRams.end())
    {
        open->second.pop_front();  // a Ram taken before the puppet met the other: this contact is that ram
        if (open->second.empty())
        {
            openRams.erase(open);
        }
        return EventResult::Block;
    }
    // the puppet first, the normal from its side (as a Ram has it)
    const bool swap = !first;
    const float side = swap ? -1.0f : 1.0f;
    HeldContact held;
    held.time = now;
    held.playerId = first ? *first : *second;
    const char* const slot = swap ? event.otherSlotName : event.slotName;
    const char* const otherSlot = swap ? event.slotName : event.otherSlotName;
    held.slot = slot != nullptr ? slot : "";
    held.otherSlot = otherSlot != nullptr ? otherSlot : "";
    EngineProtocolVehicleContact& contact = held.contact;
    contact.vehicleObjectId = swap ? event.otherVehicleObjectId : event.vehicleObjectId;
    contact.otherVehicleObjectId = swap ? event.vehicleObjectId : event.otherVehicleObjectId;
    for (int axis = 0; axis < 3; ++axis)
    {
        contact.point[axis] = event.point[axis];
        contact.normal[axis] = event.normal[axis] * side;
        contact.linearVelocity[axis] = swap ? event.otherLinearVelocity[axis] : event.linearVelocity[axis];
        contact.otherLinearVelocity[axis] = swap ? event.linearVelocity[axis] : event.otherLinearVelocity[axis];
    }
    heldContacts.push_back(std::move(held));
    return EventResult::Block;
}

void ServerShotsManager::RunHeldContacts()
{
    std::erase_if(ownContacts, [this](const auto& entry) { return now - entry.second > ContactGapSeconds; });
    for (auto open = openRams.begin(); open != openRams.end();)
    {
        while (!open->second.empty() && now - open->second.front() > CoverSeconds)
        {
            open->second.pop_front();
        }
        open = open->second.empty() ? openRams.erase(open) : std::next(open);
    }
    // a held contact whose Ram came is gone (TakeRam): the rest run once their Ram is late
    for (auto held = heldContacts.begin(); held != heldContacts.end();)
    {
        const std::pair<int, int> pair = std::minmax(held->contact.vehicleObjectId, held->contact.otherVehicleObjectId);
        const double wait = std::min(session.GetPing(held->playerId).value_or(0.1) + ContactWaitSeconds, CoverSeconds);
        if (now - held->time < wait)
        {
            ++held;
            continue;
        }
        held->contact.slotName = held->slot.c_str();
        held->contact.otherSlotName = held->otherSlot.c_str();
        const bool ran = EngineVehicle::RunContact(held->contact);
        rams[pair] = {now, std::nullopt};
        if (detailedLogs)
        {
            Log::Write("ram: no Ram of player {} for its truck {} and vehicle {} in {:.0f} ms: the server's own contact{}",
                       held->playerId, held->contact.vehicleObjectId, held->contact.otherVehicleObjectId,
                       (now - held->time) * 1000.0, ran ? "" : " (gone)");
        }
        held = heldContacts.erase(held);
    }
    std::erase_if(rams, [this](const auto& entry) { return now - entry.second.time > 2.0 * CoverSeconds; });
}

void ServerShotsManager::ForgetAll()
{
    ShotsManager::ForgetAll();
    poses.clear();
    shooters.clear();
    rams.clear();
    openRams.clear();
    ownContacts.clear();
    heldContacts.clear();
}

void ServerShotsManager::UpdateRole()
{
    RecordPoses();
    RunHeldContacts();
    UpdateLocks(lastLockTime >= 0.0 ? now - lastLockTime : 0.0);
    lastLockTime = now;
    SendAnswers();
    if (now - lastStatsTime >= StatsSeconds && (firedShots > 0 || !refusedShots.empty()))
    {
        std::string refused;
        for (const auto& [reason, count] : refusedShots)
        {
            refused += std::format(", {} refused: {}", count, reason);
        }
        Log::Write("shots: {} of the clients' shots fired in the last {:.0f} s{}", firedShots, now - lastStatsTime, refused);
        firedShots = 0;
        refusedShots.clear();
        lastStatsTime = now;
    }
}

int ServerShotsManager::FindOwnHitTarget(const VehicleDamagedEvent& event) const
{
    const bool world = worldVehicles->ShareVehicle(event.objectId, *players).kind == SharedVehicleReference::Kind::World;
    return world && players->FindPlayerOfPuppet(event.damageSourceObjectId).has_value() ? event.objectId : -1;
}

// where every vehicle a shot may hit was, each tick.
void ServerShotsManager::RecordPoses()
{
    std::vector<int> ids = serverWorldVehicles.GetServerVehicleIds();
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        const int puppetId = players->FindPuppetObjectId(playerId);
        if (puppetId >= 0)
        {
            ids.push_back(puppetId);
        }
    }
    std::set<int> seen;
    for (const int id : ids)
    {
        const EnginePhysicObject* const vehicle = EnginePhysicObject::Find(id);
        const std::optional<Vector3> position = vehicle != nullptr ? vehicle->GetPosition() : std::nullopt;
        const std::optional<Quaternion> rotation = vehicle != nullptr ? vehicle->GetRotation() : std::nullopt;
        if (!position || !rotation)
        {
            continue;
        }
        seen.insert(id);
        std::deque<Pose>& list = poses[id];
        list.push_back({now, *position, *rotation});
        while (!list.empty() && now - list.front().time > HistorySeconds)
        {
            list.pop_front();
        }
    }
    for (auto entry = poses.begin(); entry != poses.end();)
    {
        entry = seen.contains(entry->first) ? std::next(entry) : poses.erase(entry);
    }
}

double ServerShotsManager::FindViewTime(PlayerId playerId, std::uint32_t viewTime) const
{
    const double expectedAge = session.GetPing(playerId).value_or(0.1) / 2.0;
    double age = now - viewTime / 1000.0;
    if (std::abs(age - expectedAge) > PingJitterSeconds)
    {
        age = expectedAge;
    }
    return now - std::clamp(age, 0.0, MaximumRewindSeconds);
}

// The client's ram, checked against the host's record: the other vehicle was near the contact's point at the client's
// view time and so was the truck in one of its States of the last RamStateSeconds - the ram's frame and the ones just
// before -; the truck's velocity is the one of those States nearest the client's (the client's own may point anywhere).
// Another player's truck: not a ghost (it passes through vehicles).
void ServerShotsManager::TakeRam(PlayerId playerId, const NetworkProtocol::Ram& ram)
{
    constexpr float RamReach = 12.0f;        // m from a vehicle's centre to a point of its body (the largest trucks)
    constexpr double RamGapSeconds = 0.3;    // one Ram of a pair by one player in this time: the rest is the bounce
    constexpr double RamStateSeconds = 0.3;  // the truck's States this recent: its ram's frame's and the ones before
    constexpr double VelocityStepSeconds = 0.1;  // the vehicle's velocity: its record's move over this time
    const int puppetId = players->FindPuppetObjectId(playerId);
    const int otherId = worldVehicles->FindSharedVehicle(ram.vehicle, session.GetLocalPlayerId(), *players);
    if (puppetId < 0 || otherId < 0 || otherId == puppetId || EngineVehicle::Find(otherId) == nullptr)
    {
        Refuse("ram: no such truck or vehicle");
        return;
    }
    if (const std::optional<PlayerId> otherPlayer = players->FindPlayerOfPuppet(otherId);
        otherPlayer && playersWithoutGuns.contains(*otherPlayer))
    {
        Refuse("ram: the other player's truck is a ghost");
        return;
    }
    const std::pair<int, int> pair = std::minmax(puppetId, otherId);
    if (const auto last = rams.find(pair); last != rams.end())
    {
        // the same player's next Ram is another contact; the other player's or the server's own this near is this one
        const bool own = last->second.by == playerId;
        if (now - last->second.time < (own ? RamGapSeconds : CoverSeconds))
        {
            Refuse(own ? "ram: another of the same pair too soon" : "ram: the pair's ram is done");
            return;
        }
    }
    const float normalLength = ram.normal.Length();
    if (normalLength < 0.5f)
    {
        Refuse("ram: no normal");
        return;
    }
    const double viewTime = FindViewTime(playerId, ram.viewTime);
    Pose pose;
    Pose before;
    if (!FindPose(otherId, viewTime, pose) || !FindPose(otherId, viewTime - VelocityStepSeconds, before) ||
        (ram.point - pose.position).Length() > RamReach)
    {
        Refuse("ram: away from the vehicle as it was");
        return;
    }
    bool near = false;
    std::optional<Vector3> stateVelocity;
    for (const ServerSession::TimedState& state : serverSession.GetRecentStates(playerId))
    {
        if (now - state.time > RamStateSeconds)
        {
            continue;
        }
        near = near || (ram.point - state.position).Length() <= RamReach;
        if (!stateVelocity || (state.velocity - ram.velocity).Length() < (*stateVelocity - ram.velocity).Length())
        {
            stateVelocity = state.velocity;
        }
    }
    if (!near || !stateVelocity)
    {
        Refuse("ram: away from the truck's last States");
        return;
    }
    const Vector3 velocity = *stateVelocity;
    const float speed = ram.velocity.Length();
    const float step = static_cast<float>(std::max(pose.time - before.time, 0.001));
    const Vector3 vehicleVelocity = (pose.position - before.position) * (1.0f / step);
    EngineProtocolVehicleContact contact{};
    contact.vehicleObjectId = puppetId;
    contact.slotName = ram.slot.c_str();
    contact.otherVehicleObjectId = otherId;
    contact.otherSlotName = ram.vehicleSlot.c_str();
    contact.point[0] = ram.point.x;
    contact.point[1] = ram.point.y;
    contact.point[2] = ram.point.z;
    contact.normal[0] = ram.normal.x / normalLength;
    contact.normal[1] = ram.normal.y / normalLength;
    contact.normal[2] = ram.normal.z / normalLength;
    contact.linearVelocity[0] = velocity.x;
    contact.linearVelocity[1] = velocity.y;
    contact.linearVelocity[2] = velocity.z;
    contact.otherLinearVelocity[0] = vehicleVelocity.x;
    contact.otherLinearVelocity[1] = vehicleVelocity.y;
    contact.otherLinearVelocity[2] = vehicleVelocity.z;
    if (!EngineVehicle::RunContact(contact))
    {
        Refuse("ram: no such parts");
        return;
    }
    rams[pair] = {now, playerId};
    // the puppet's own contact of this ram: held already (the oldest of the pair), or the next to come
    const auto held = std::ranges::find_if(heldContacts, [&pair](const HeldContact& entry)
    {
        return std::pair<int, int>(std::minmax(entry.contact.vehicleObjectId, entry.contact.otherVehicleObjectId)) == pair;
    });
    if (held != heldContacts.end())
    {
        heldContacts.erase(held);
    }
    else
    {
        openRams[pair].push_back(now);
    }
    if (detailedLogs)
    {
        Log::Write("ram: player {} truck {} ({}) at {:.1f} m/s (sent {:.1f}) and vehicle {} ({}) at {:.1f} m/s, {:.0f} ms back",
                   playerId, puppetId, ram.slot, velocity.Length(), speed, otherId, ram.vehicleSlot,
                   vehicleVelocity.Length(), (now - viewTime) * 1000.0);
    }
}

// The cursor of the game's lock (RocketLock) is here the aim point of the client's last State, on the vehicles
// as they were when its game showed them (its ping's half ago).
void ServerShotsManager::UpdateLocks(double step)
{
    if (lockTimeout == 0.0f)
    {
        lockTimeout = EngineGame::GetRocketLockTimeout();
        if (lockTimeout <= 0.0f)
        {
            lockTimeout = -1.0f;
            Log::Write("shots: the game's rocket lock time is not known: a client's rocket target is not checked "
                       "against its aim");
        }
    }
    if (lockTimeout < 0.0f)
    {
        return;
    }
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        Shooter& shooter = shooters[playerId];
        const int ownId = players->FindPuppetObjectId(playerId);
        const bool aiming = player.hasVehicle && player.vehicle.hasAimPoint && now - player.lastStateTime < StaleAimSeconds;
        const double viewTime = now - session.GetPing(playerId).value_or(0.1) / 2.0;
        int aimed = -1;
        float nearest = AimReach;
        for (const auto& [objectId, list] : poses)
        {
            Pose pose;
            if (!aiming || objectId == ownId || !FindPose(objectId, viewTime, pose))
            {
                continue;
            }
            if (const float distance = (pose.position - player.vehicle.aimPoint).Length(); distance <= nearest)
            {
                nearest = distance;
                aimed = objectId;
            }
        }
        RocketLock& lock = shooter.lock;
        lock.Update(aimed, step, lockTimeout * LockTimeMargin, AimGapSeconds);
        // a lock far behind where the player aims is off its screen
        Pose locked;
        if (lock.locked >= 0 && !FindPose(lock.locked, viewTime, locked))
        {
            lock.locked = -1;  // gone
        }
        else if (lock.locked >= 0 && aiming)
        {
            const Vector3 toAim = player.vehicle.aimPoint - player.vehicle.position;
            const Vector3 toTarget = locked.position - player.vehicle.position;
            const float lengths = toAim.Length() * toTarget.Length();
            if (lengths > 0.001f && toAim.Dot(toTarget) / lengths < BehindCosine)
            {
                lock.locked = -1;
            }
        }
    }
}

bool ServerShotsManager::FindPose(int objectId, double time, Pose& pose) const
{
    const auto entry = poses.find(objectId);
    if (entry == poses.end() || entry->second.empty())
    {
        return false;
    }
    const std::deque<Pose>& list = entry->second;
    if (time <= list.front().time)
    {
        pose = list.front();
        return true;
    }
    for (std::size_t index = 1; index < list.size(); ++index)
    {
        const Pose& before = list[index - 1];
        const Pose& after = list[index];
        if (time <= after.time)
        {
            const float t = after.time > before.time ? static_cast<float>((time - before.time) / (after.time - before.time))
                                                     : 1.0f;
            pose.time = time;
            pose.position = {before.position.x + (after.position.x - before.position.x) * t,
                             before.position.y + (after.position.y - before.position.y) * t,
                             before.position.z + (after.position.z - before.position.z) * t};
            pose.rotation = Nlerp(before.rotation, after.rotation, t);
            return true;
        }
    }
    pose = list.back();
    return true;
}

void ServerShotsManager::Refuse(const char* reason)
{
    ++refusedShots[reason];
}

void ServerShotsManager::TakeShots(PlayerId playerId, const NetworkProtocol::ShotsPacket& shots)
{
    Shooter& shooter = shooters[playerId];
    const bool mayFire = !playersWithoutControl.contains(playerId) && !playersWithoutGuns.contains(playerId);
    for (const NetworkProtocol::Shot& shot : shots.shots)
    {
        if (shot.number <= shooter.lastShot)
        {
            Refuse("an older number");  // counted already
            continue;
        }
        shooter.lastShot = shot.number;
        if (!mayFire)
        {
            Refuse("its player may not fire now (no control of its truck, or a ghost)");
            continue;
        }
        FireShot(playerId, shooter, shot);
    }
    for (const NetworkProtocol::Ram& ram : shots.rams)
    {
        if (!mayFire)
        {
            Refuse("ram: its player does not control its truck, or it is a ghost");
            continue;
        }
        TakeRam(playerId, ram);
    }
    if (!shots.shots.empty())
    {
        shooter.unanswered.emplace_back(tick, shooter.lastShot);
    }
}

// The client's shot, checked against the puppet's gun, fired from it: a ray with its targets as the
// client saw them, a shell as it is.
void ServerShotsManager::FireShot(PlayerId playerId, Shooter& shooter, const NetworkProtocol::Shot& shot)
{
    const WrappedPlayerVehicle* const puppet = players->FindPuppet(playerId);
    const EngineVehicle* const puppetVehicle = puppet != nullptr ? puppet->GetEngineVehicle() : nullptr;
    const std::vector<EngineGun*> guns = puppetVehicle != nullptr ? puppetVehicle->GetGuns() : std::vector<EngineGun*>();
    EngineGun* const gun = shot.weapon < guns.size() ? guns[shot.weapon] : nullptr;
    Vector3 muzzle;
    Vector3 barrel;
    if (gun == nullptr || !VehiclePuppetController::IsFiredByShots(*gun) || !gun->GetMuzzle(muzzle, barrel))
    {
        Refuse("no such gun");
        return;
    }
    const bool ray = gun->IsKindOf(EngineClasses::BulletLauncher);
    const float directionLength = shot.direction.Length();
    if (directionLength < 0.001f)
    {
        Refuse("no direction");
        return;
    }
    const Vector3 direction{shot.direction.x / directionLength, shot.direction.y / directionLength,
                            shot.direction.z / directionLength};
    if ((shot.muzzle - muzzle).Length() > MuzzleTolerance)
    {
        Refuse("muzzle too far from the puppet's");
        return;
    }
    if (direction.Dot(barrel) < DirectionTolerance)
    {
        Refuse("direction too far from the puppet's barrel");
        return;
    }
    // no faster than the gun's rate
    const int gunId = gun->GetId();
    const double rate = gun->GetFiringRate() / 60.0;  // (RateBurst takes shots that arrive bunched)
    double& tokens = shooter.tokens.try_emplace(gunId, RateBurst).first->second;
    double& tokenTime = shooter.tokenTimes.try_emplace(gunId, now).first->second;
    tokens = std::min(RateBurst, tokens + (now - tokenTime) * rate);
    tokenTime = now;
    if (rate > 0.0 && tokens < 1.0)
    {
        Refuse("faster than the gun's rate");
        return;
    }
    tokens -= 1.0;
    if (!ray)
    {
        // a shell flies in this world as it is: nothing to rewind, its hit comes with the states
        if (gun->IsKindOf(EngineClasses::RocketLauncher))
        {
            // the client's lock, kept only when the game's own lock would keep that object (its screen test aside);
            // another one is not taken: the rocket flies straight
            int targetId = worldVehicles->FindSharedVehicle(shot.target, session.GetLocalPlayerId(), *players);
            const EngineObject* const target = targetId >= 0 ? EngineObject::Find(targetId) : nullptr;
            if (targetId >= 0 && (target == nullptr || targetId == players->FindPuppetObjectId(playerId) ||
                                  !target->IsLockableTarget()))
            {
                Refuse("a rocket target the game's lock does not keep (it flies straight)");
                targetId = -1;
            }
            // a volley's rockets take the targets its own fire gathered from the truck's (RocketVolleyLauncher,
            // [gun] rocket-launcher-shoot), not the player's lock
            else if (targetId >= 0 && lockTimeout > 0.0f && targetId != shooter.lock.locked &&
                     !gun->IsKindOf(EngineClasses::RocketVolleyLauncher))
            {
                Refuse("a rocket target the player's aim did not hold or that lies behind it (it flies straight)");
                targetId = -1;
            }
            gun->SetTargetObject(targetId);
        }
        if (detailedLogs)
        {
            Log::Write("shot {} on the host, player {}: launcher {} muzzle ({:.2f}, {:.2f}, {:.2f}) {:.2f} m from the puppet's, direction ({:.4f}, {:.4f}, {:.4f}) {:.3f} to its barrel, target ({} {})",
                       shot.number, playerId, shot.weapon, shot.muzzle.x, shot.muzzle.y, shot.muzzle.z,
                       (shot.muzzle - muzzle).Length(), direction.x, direction.y, direction.z, direction.Dot(barrel),
                       static_cast<int>(shot.target.kind), shot.target.id);
        }
        if (!gun->FireShot(shot.muzzle, direction, nullptr, 0))
        {
            Refuse("the puppet's gun is empty or recharging");
            return;
        }
        ++firedShots;
        return;
    }
    const double viewTime = FindViewTime(playerId, shot.viewTime);
    // the vehicles near the ray, as they were then
    const int shooterId = players->FindPuppetObjectId(playerId);
    std::vector<EngineProtocolShotRewindTarget> targets;
    for (const auto& [objectId, list] : poses)
    {
        if (objectId == shooterId || list.empty() || targets.size() >= NetworkProtocol::MaximumShotTargets)
        {
            continue;
        }
        Pose pose;
        if (!FindPose(objectId, viewTime, pose))
        {
            continue;
        }
        const Vector3 offset = pose.position - shot.muzzle;
        const float along = offset.Dot(direction);
        const Vector3 nearest{shot.muzzle.x + direction.x * along, shot.muzzle.y + direction.y * along,
                              shot.muzzle.z + direction.z * along};
        if (along < -RayReach || along > RayLength || (pose.position - nearest).Length() > RayReach)
        {
            continue;
        }
        EngineProtocolShotRewindTarget target{};
        target.vehicleObjectId = objectId;
        target.position[0] = pose.position.x;
        target.position[1] = pose.position.y;
        target.position[2] = pose.position.z;
        target.rotation[0] = pose.rotation.x;
        target.rotation[1] = pose.rotation.y;
        target.rotation[2] = pose.rotation.z;
        target.rotation[3] = pose.rotation.w;
        targets.push_back(target);
        shooter.targets.insert(objectId);
    }
    if (detailedLogs)
    {
        std::vector<NearVehicle> near;
        for (const EngineProtocolShotRewindTarget& target : targets)
        {
            const SharedVehicleReference reference = worldVehicles->ShareVehicle(target.vehicleObjectId, *players);
            if (reference.kind == SharedVehicleReference::Kind::World)
            {
                near.emplace_back(reference.id, Vector3{target.position[0], target.position[1], target.position[2]});
            }
        }
        Log::Write("shot {} on the host, player {}: gun {} muzzle ({:.2f}, {:.2f}, {:.2f}) {:.2f} m from the puppet's, direction ({:.4f}, {:.4f}, {:.4f}) {:.3f} to its barrel, rewound {:.0f} ms to host time {:.0f}; near:{}",
                   shot.number, playerId, shot.weapon, shot.muzzle.x, shot.muzzle.y, shot.muzzle.z,
                   (shot.muzzle - muzzle).Length(), direction.x, direction.y, direction.z, direction.Dot(barrel),
                   (now - viewTime) * 1000.0, viewTime * 1000.0, DescribeNear(near, shot.muzzle, direction));
        if (!targets.empty())
        {
            firedByGun[gunId].push_back(shot.number);  // GunShotResolved comes only for a shot with targets
        }
    }
    if (!gun->FireShot(shot.muzzle, direction, targets.data(), static_cast<int>(targets.size())))
    {
        if (detailedLogs && !targets.empty())
        {
            firedByGun[gunId].pop_back();
        }
        Refuse("the puppet's gun is empty or recharging");
        return;
    }
    ++firedShots;
}

// AnswerDelayTicks after the shots, the health of every vehicle they could hit.
void ServerShotsManager::SendAnswers()
{
    for (auto& [playerId, shooter] : shooters)
    {
        std::uint32_t answered = 0;
        while (!shooter.unanswered.empty() && tick - shooter.unanswered.front().first >= AnswerDelayTicks)
        {
            answered = shooter.unanswered.front().second;
            shooter.unanswered.pop_front();
        }
        if (answered == 0)
        {
            continue;
        }
        NetworkProtocol::ShotResultsPacket results;
        results.lastShot = answered;
        results.serverTime = static_cast<std::uint32_t>(now * 1000.0);
        for (const int objectId : shooter.targets)
        {
            const EngineVehicle* const vehicle = EngineVehicle::Find(objectId);
            const std::optional<float> health = vehicle != nullptr ? vehicle->GetHealth() : std::nullopt;
            const SharedVehicleReference reference = worldVehicles->ShareVehicle(objectId, *players);
            if (health && reference.kind != SharedVehicleReference::Kind::None &&
                results.targets.size() < NetworkProtocol::MaximumShotTargets)
            {
                results.targets.push_back({reference, *health});
            }
        }
        serverSession.SendShotResultsTo(playerId, results);
        if (shooter.unanswered.empty())
        {
            shooter.targets.clear();
        }
    }
}
