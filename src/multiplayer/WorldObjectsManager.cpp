// WorldObjectsManager.cpp

#include "multiplayer/WorldObjectsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"

#include <cmath>
#include <optional>
#include <string>

void WorldObjectsManager::ForgetAll()
{
    listener.ForgetChanges();
    listener.TakeBroken();
}

void WorldObjectsManager::Update()
{
    if (!started)
    {
        return;
    }
    UpdateRole();
}

bool WorldObjectsManager::Start()
{
    started = listener.Start();
    return started;
}

bool WorldObjectsManager::IsStandingBreakableNear(const Vector3& place, float distance) const
{
    for (const auto& [objectId, kind] : listener.GetObjects())
    {
        const EngineBreakableObject* const object =
            kind == WorldObjectsListener::Kind::Breakable ? EngineBreakableObject::Find(objectId) : nullptr;
        const EnginePhysicObject* const physicObject = object != nullptr ? EnginePhysicObject::Find(objectId) : nullptr;
        if (physicObject == nullptr || object->GetState() != EngineBreakableObject::State::Standing)
        {
            continue;
        }
        const std::optional<Vector3> position = physicObject->GetPosition();
        if (position && std::hypot(position->x - place.x, position->z - place.z) < distance)
        {
            Log::Write("world objects: '{}' stands by the place ({:.1f}, {:.1f}, {:.1f})", object->GetName(), place.x, place.y,
                       place.z);
            return true;
        }
    }
    return false;
}

BreakablePieces WorldObjectsManager::ReadPieces(int objectId)
{
    BreakablePieces pieces;
    if (const EngineCompositeObject* const model = EngineCompositeObject::Find(objectId))
    {
        pieces.compositeId = objectId;
        pieces.pieceIds = model->GetMemberIds();
    }
    else
    {
        pieces.pieceIds.push_back(objectId);
    }
    return pieces;
}
