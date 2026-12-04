// ServerDebrisManager.cpp

#include "server/ServerDebrisManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "data/VehiclePrototypes.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"
#include "objects/EngineVehicle.h"

#include <format>
#include <string>
#include <utility>

void ServerDebrisManager::ForgetAll()
{
    DebrisManager::ForgetAll();
    sent.clear();
    breakables.clear();
    composites.clear();
}

void ServerDebrisManager::UpdateRole(double now)
{
    listener.SetBlocking(false);
    UpdateServer(now);
}

void ServerDebrisManager::UpdateServer(double now)
{
    constexpr double KeepCheckSeconds = 1.0;
    // the pieces this game removed (its dead timers ran out): the clients' copies go with them
    std::vector<std::int32_t> removed;
    for (const int objectId : listener.TakeRemoved())
    {
        if (sent.erase(objectId) != 0)
        {
            removed.push_back(objectId);
        }
    }
    if (keepNear && now >= nextKeepTime)
    {
        nextKeepTime = now + KeepCheckSeconds;
        KeepNearPlayers();
    }
    std::vector<DebrisListener::Loss> losses = listener.TakeLosses();
    if (!session.IsConnected() || !shareVehicle)
    {
        listener.TakeMoves();
        breakables.clear();
        return;  // nobody to tell (the pieces of these losses are never followed)
    }

    std::vector<ScenePartLoss> partLosses;
    for (DebrisListener::Loss& loss : losses)
    {
        const SharedVehicleReference vehicle = shareVehicle(loss.vehicleObjectId);
        if (vehicle.kind == SharedVehicleReference::Kind::None)
        {
            continue;  // a vehicle the clients do not know
        }
        ScenePartLoss& partLoss = partLosses.emplace_back();
        partLoss.vehicle = vehicle;
        partLoss.kind = loss.kind;
        partLoss.slotName = std::move(loss.slotName);
        partLoss.wheelIndex = loss.wheelIndex;
        partLoss.force = loss.force;
        for (const int debrisId : loss.debrisIds)
        {
            if (partLoss.debrisIds.size() < NetworkProtocol::MaximumLossDebris && listener.Watch(debrisId))
            {
                sent.insert(debrisId);
            }
            partLoss.debrisIds.push_back(debrisId);
        }
        Log::Write("debris: vehicle {}: {}, {} piece(s) follow", loss.vehicleObjectId, DescribeLoss(partLoss),
                   partLoss.debrisIds.size());
    }

    // the moves of this tick go out at once (one datagram set); a piece that came to rest also
    // goes as a scene event (reliably: its last place)
    std::vector<PhysicsMove> physicsMoves;
    for (const auto& [objectId, move] : listener.TakeMoves())
    {
        if (sent.contains(objectId))
        {
            physicsMoves.push_back({PhysicsMove::Kind::Debris, objectId, move.position, move.rotation,
                                    move.linearVelocity, move.angularVelocity, move.moving});
        }
    }
    const std::uint32_t sequence = serverSession.SendPhysicsMoves(physicsMoves);
    std::vector<SceneDebrisRest> rests;
    for (const PhysicsMove& move : physicsMoves)
    {
        if (!move.moving)
        {
            rests.push_back({move.serverObjectId, move.position, move.rotation, sequence});
        }
    }

    const std::vector<SceneBreakableDebris> broken = std::exchange(breakables, {});
    if (partLosses.empty() && rests.empty() && removed.empty() && broken.empty())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitDebris(partLosses, rests, removed, broken))
    {
        serverSession.SendSceneEvent(part);
    }
}

void ServerDebrisManager::AddBreakable(const std::string& objectName, const BreakablePieces& pieces)
{
    SceneBreakableDebris& debris = breakables.emplace_back();
    debris.objectName = objectName;
    for (const int pieceId : pieces.pieceIds)
    {
        if (debris.debrisIds.size() < NetworkProtocol::MaximumBreakableDebris && listener.Watch(pieceId))
        {
            sent.insert(pieceId);
        }
        debris.debrisIds.push_back(pieceId);
    }
    if (pieces.compositeId >= 0 && keepNear)
    {
        composites.insert(pieces.compositeId);
    }
    Log::Write("debris: '{}' {}, {} piece(s) follow", objectName,
               pieces.compositeId >= 0 ? std::format("broke into its broken model {}", pieces.compositeId)
                                       : std::string("was knocked loose"),
               pieces.pieceIds.size());
}

// A piece near a player's truck when its dead timer is about to run out gets a few seconds more, checked again then:
// it stays while a player is near and goes by the game's own timer once none is. A broken model's timer likewise, by
// where its first member is.
void ServerDebrisManager::KeepNearPlayers()
{
    constexpr float KeepSeconds = 3.0f;
    for (const int objectId : sent)
    {
        EnginePhysicObject* const piece = EnginePhysicObject::Find(objectId);
        const std::optional<float> left = piece != nullptr ? piece->GetDeadTimer() : std::nullopt;
        if (!left || *left >= KeepSeconds - 1.0f)
        {
            continue;
        }
        if (const std::optional<Vector3> place = piece->GetPosition(); place && keepNear(*place))
        {
            piece->SetDeadTimer(KeepSeconds);
        }
    }
    for (auto composite = composites.begin(); composite != composites.end();)
    {
        EngineCompositeObject* const model = EngineCompositeObject::Find(*composite);
        if (model == nullptr || model->IsRemoved())
        {
            composite = composites.erase(composite);
            continue;
        }
        const std::optional<float> left = model->GetLifetime();
        const std::vector<int> members = model->GetMemberIds();
        const EnginePhysicObject* const member = members.empty() ? nullptr : EnginePhysicObject::Find(members.front());
        const std::optional<Vector3> place = member != nullptr ? member->GetPosition() : std::nullopt;
        if (left && *left < KeepSeconds - 1.0f && place && keepNear(*place))
        {
            model->SetLifetime(KeepSeconds);
        }
        ++composite;
    }
}
