// ServerBossesManager.cpp

#include "server/ServerBossesManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "multiplayer/VehiclesManager.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineBoss.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineVehicle.h"
#include "server/ServerSession.h"

#include <algorithm>
#include <iterator>
#include <limits>
#include <utility>

namespace
{
    bool SamePlace(const PhysicsMove& move, const Vector3& position, const Quaternion& rotation)
    {
        return move.position.x == position.x && move.position.y == position.y && move.position.z == position.z &&
               move.rotation.x == rotation.x && move.rotation.y == rotation.y && move.rotation.z == rotation.z &&
               move.rotation.w == rotation.w;
    }
}

ServerBossesManager::ServerBossesManager(ServerSession& session, const VehiclesManager& players)
    : BossesManager(session), serverSession(session), players(players)
{
}

void ServerBossesManager::ForgetAll()
{
    BossesManager::ForgetAll();
    objects.clear();
    damages.clear();
    actions.clear();
    exploded.clear();
    arms.clear();
    progress.clear();
    holds.clear();
}

// The game's own target (its player vehicle: the story teller's truck) would be one player's for every boss of the
// level; each boss object takes the nearest one, as a single player's game takes its only truck.
EventResult ServerBossesManager::OnBossUpdate(BossUpdateEvent& event)
{
    event.targetVehicleId = FindNearestTruck(event.objectId);
    return EventResult::Continue;
}

EventResult ServerBossesManager::OnBossDamage(const BossDamageEvent& event)
{
    const EngineObject* const object = EngineObject::Find(event.objectId);
    if (object == nullptr || !IsSharedBossObject(*object))
    {
        return EventResult::Continue;  // a boss's part: its damage reaches it through its boss's, which goes
    }
    SceneBossDamage& damage = damages.emplace_back();
    damage.serverObjectId = event.objectId;
    damage.amount = event.damage.amount;
    damage.type = event.damage.type;
    damage.partName = event.damage.partName != nullptr ? event.damage.partName : "";
    std::copy(std::begin(event.damage.hit), std::end(event.damage.hit), damage.hit.begin());
    damage.decal = event.damage.decal;
    return EventResult::Continue;
}

// a boss's walk, stand and attacks are its parts' model actions, which its logic plays: a client's boss runs none
void ServerBossesManager::OnBossAction(const BossActionEvent& event)
{
    if (objects.contains(event.objectId))
    {
        actions.push_back({event.objectId, event.partName != nullptr ? event.partName : "", event.action, event.force != 0});
    }
}

void ServerBossesManager::OnBossExplosion(const BossExplosionEvent& event)
{
    exploded.insert(event.objectId);
}

// the arm turns towards its target in its logic every update, which a client's boss does not run
void ServerBossesManager::OnBossArmTurn(const BossArmTurnEvent& event)
{
    if (objects.contains(event.objectId))
    {
        arms[event.objectId].direction = {event.direction[0], event.direction[1], event.direction[2]};
    }
}

// what the boss's health bar shows: its logic, which a client's boss does not run, keeps it
void ServerBossesManager::OnBossProgress(const BossProgressEvent& event)
{
    if (objects.contains(event.objectId))
    {
        // past its last state NextState set it dead: the clients' copies die with it (their bar goes, no more a target)
        const bool dead = static_cast<EngineObject*>(event.object)->IsDead();
        progress.push_back({event.objectId, event.state, event.explodedLoads, dead});
        Log::Write("bosses: object {} at state {} with {} exploded load(s){}", event.objectId, event.state,
                   event.explodedLoads, dead ? ", dead" : "");
    }
}

void ServerBossesManager::OnBossArmHold(const BossArmHoldEvent& event)
{
    if (objects.contains(event.objectId))
    {
        holds.push_back({event.objectId, event.loadId});
    }
}

std::vector<SceneBossProgress> ServerBossesManager::CollectProgress() const
{
    std::vector<SceneBossProgress> all;
    for (const auto& [objectId, lastMove] : objects)
    {
        EngineObject* const object = EngineObject::Find(objectId);
        SceneBossProgress current{objectId};
        if (object != nullptr && static_cast<EngineBoss*>(object)->GetProgress(current.state, current.explodedLoads))
        {
            current.dead = object->IsDead();
            all.push_back(current);
        }
    }
    return all;
}

int ServerBossesManager::FindNearestTruck(int objectId) const
{
    // a part (the boss's arm) aims from its boss's place
    const EngineObject* object = EngineObject::Find(objectId);
    if (object != nullptr && object->GetParentId() >= 0)
    {
        object = EngineObject::Find(object->GetParentId());
    }
    const EnginePhysicObject* const physicObject =
        object != nullptr ? EnginePhysicObject::Find(object->GetId()) : nullptr;
    const std::optional<Vector3> place = physicObject != nullptr ? physicObject->GetPosition() : std::nullopt;
    if (!place)
    {
        return -1;
    }
    int nearestId = -1;
    float nearestDistance = std::numeric_limits<float>::max();
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        if (session.IsPlayerAfk(playerId))
        {
            continue;
        }
        const int truckId = players.FindPuppetObjectId(playerId);
        const EngineVehicle* const truck = truckId >= 0 ? EngineVehicle::Find(truckId) : nullptr;
        const std::optional<float> health = truck != nullptr ? truck->GetHealth() : std::nullopt;
        const EnginePhysicObject* const truckBody = truck != nullptr ? EnginePhysicObject::Find(truckId) : nullptr;
        const std::optional<Vector3> truckPlace = truckBody != nullptr ? truckBody->GetPosition() : std::nullopt;
        if (!health || *health <= 0.0f || truck->IsDead() || !truckPlace)
        {
            continue;
        }
        const float distance = (*truckPlace - *place).Length();
        if (distance < nearestDistance)
        {
            nearestDistance = distance;
            nearestId = truckId;
        }
    }
    return nearestId;
}

std::optional<SceneBossObject> ServerBossesManager::Describe(int objectId)
{
    const EnginePhysicObject* const object = EnginePhysicObject::Find(objectId);
    const std::optional<Vector3> position = object != nullptr ? object->GetPosition() : std::nullopt;
    const std::optional<Quaternion> rotation = object != nullptr ? object->GetRotation() : std::nullopt;
    if (!position || !rotation || object->IsRemoved())
    {
        return std::nullopt;
    }
    SceneBossObject described;
    described.serverObjectId = objectId;
    described.objectName = std::string(object->GetName());
    described.prototypeName = std::string(EnginePrototype::GetName(object->GetPrototypeId()));
    if (!LuaGame::GetObjectById(objectId).GetBelong(described.belong))
    {
        described.belong = -1;
    }
    described.position = *position;
    described.rotation = *rotation;
    return described;
}

std::vector<SceneBossObject> ServerBossesManager::CollectAll() const
{
    std::vector<SceneBossObject> all;
    for (const auto& [objectId, lastMove] : objects)
    {
        if (std::optional<SceneBossObject> described = Describe(objectId))
        {
            all.push_back(std::move(*described));
        }
    }
    return all;
}

void ServerBossesManager::UpdateRole([[maybe_unused]] double now)
{
    std::vector<SceneBossObject> changed;
    for (const int objectId : removed)
    {
        arms.erase(objectId);
        if (objects.erase(objectId) != 0)
        {
            SceneBossObject& gone = changed.emplace_back();
            gone.serverObjectId = objectId;
            gone.removed = true;
            gone.exploded = exploded.erase(objectId) != 0;
            Log::Write("bosses: object {} {}", objectId, gone.exploded ? "exploded" : "removed");
        }
    }
    for (const int objectId : created)
    {
        const EngineObject* const object = EngineObject::Find(objectId);
        if (object == nullptr || !IsSharedBossObject(*object) || objects.contains(objectId))
        {
            continue;
        }
        objects.emplace(objectId, std::nullopt);
        if (std::optional<SceneBossObject> described = Describe(objectId))
        {
            Log::Write("bosses: object {} '{}' of '{}' appeared", objectId, described->objectName, described->prototypeName);
            changed.push_back(std::move(*described));
        }
    }
    std::erase_if(exploded, [this](int objectId) { return !objects.contains(objectId); });
    if (!session.IsConnected())
    {
        damages.clear();
        actions.clear();
        progress.clear();
        holds.clear();
        return;  // nobody to tell: a client entering the level gets every one (CollectAll)
    }

    // the moves of this tick at once; one that stood still since its last move sends that place once more as its rest
    std::vector<PhysicsMove> moves;
    for (auto& [objectId, lastMove] : objects)
    {
        const EnginePhysicObject* const object = EnginePhysicObject::Find(objectId);
        const std::optional<Vector3> position = object != nullptr ? object->GetPosition() : std::nullopt;
        const std::optional<Quaternion> rotation = object != nullptr ? object->GetRotation() : std::nullopt;
        if (!position || !rotation)
        {
            continue;
        }
        const bool moved = !lastMove || !SamePlace(*lastMove, *position, *rotation);
        if (!moved && !lastMove->moving)
        {
            continue;
        }
        PhysicsMove move{PhysicsMove::Kind::Boss, objectId, *position, *rotation, {}, {}, moved};
        moves.push_back(move);
        lastMove = move;
    }
    // an arm's way as a boss object's place: each update it turned, and once more when it stopped
    for (auto& [objectId, arm] : arms)
    {
        const bool turned = !arm.lastMove || !SamePlace(*arm.lastMove, arm.direction, {});
        if (!turned && !arm.lastMove->moving)
        {
            continue;
        }
        PhysicsMove move{PhysicsMove::Kind::BossArm, objectId, arm.direction, {}, {}, {}, turned};
        moves.push_back(move);
        arm.lastMove = move;
    }
    serverSession.SendPhysicsMoves(moves);

    for (const SceneEvent& part : NetworkProtocol::SplitBossObjects(changed))
    {
        serverSession.SendSceneEvent(part);
    }
    for (const SceneEvent& part : NetworkProtocol::SplitBossDamages(std::exchange(damages, {})))
    {
        serverSession.SendSceneEvent(part);
    }
    for (const SceneEvent& part : NetworkProtocol::SplitBossActions(std::exchange(actions, {})))
    {
        serverSession.SendSceneEvent(part);
    }
    for (const SceneEvent& part : NetworkProtocol::SplitBossProgress(std::exchange(progress, {})))
    {
        serverSession.SendSceneEvent(part);
    }
    // after the actions: the arm takes its load at one of its action's frames
    for (const SceneEvents::BossArmHold& hold : std::exchange(holds, {}))
    {
        serverSession.SendSceneEvent(SceneEvent{hold});
    }
}
