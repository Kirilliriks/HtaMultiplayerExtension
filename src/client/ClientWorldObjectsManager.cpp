// ClientWorldObjectsManager.cpp

#include "client/ClientWorldObjectsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"

#include <cmath>
#include <optional>
#include <string>

void ClientWorldObjectsManager::ForgetAll()
{
    WorldObjectsManager::ForgetAll();
    serverPresent.clear();
    ownPieces.clear();
}

void ClientWorldObjectsManager::UpdateRole()
{
    listener.SetRecording(false);
    listener.SetBlocking(session.IsConnected());
}

std::optional<BreakablePieces> ClientWorldObjectsManager::TakeOwnPieces(const std::string& objectName)
{
    const auto found = ownPieces.find(objectName);
    if (found == ownPieces.end())
    {
        return std::nullopt;
    }
    BreakablePieces pieces = std::move(found->second);
    ownPieces.erase(found);
    return pieces;
}

void ClientWorldObjectsManager::Apply(const SceneEvents::Breakables& sceneEvent)
{
    for (const SceneBreakable& breakable : sceneEvent.breakables)
    {
        ApplyChange(breakable);
    }
}

void ClientWorldObjectsManager::Apply(const SceneEvents::PresentBreakables& sceneEvent)
{
    serverPresent.insert(sceneEvent.presentBreakables.begin(), sceneEvent.presentBreakables.end());
    if (sceneEvent.presentComplete)
    {
        RemoveAbsent();
        serverPresent.clear();
    }
}

// One the host's game changed; gone here already (removed by this game, or not in this level) is fine.
void ClientWorldObjectsManager::ApplyChange(const SceneBreakable& breakable)
{
    const int objectId = listener.FindBreakable(breakable.objectName);
    if (objectId < 0)
    {
        return;
    }
    if (breakable.state == SceneBreakable::State::Removed)
    {
        if (const LuaGameObject object = LuaGame::GetObjectById(objectId); object.IsValid() && object.Remove())
        {
            ++appliedCount;
        }
        return;
    }
    if (EngineBreakableObject* const object = EngineBreakableObject::Find(objectId))
    {
        // (read first: a destroyable one removes itself as its broken model takes its place)
        const bool fallsItself = breakable.state == SceneBreakable::State::Loose && !object->IsDestroyable();
        listener.SetApplying(breakable.objectName);
        object->SetState(static_cast<EngineBreakableObject::State>(breakable.state));
        listener.SetApplying({});
        ++appliedCount;
        // the pieces this made here, for the host's debris event that follows (the copies of the host's pieces)
        for (const WorldObjectsListener::Broken& made : listener.TakeBroken())
        {
            ownPieces[made.objectName] = ReadPieces(made.objectId);
        }
        if (fallsItself)
        {
            ownPieces[breakable.objectName] = ReadPieces(objectId);
        }
    }
}

// The breakable objects of this game's level the host does not have.
void ClientWorldObjectsManager::RemoveAbsent()
{
    std::vector<int> absent;
    std::size_t count = 0;
    for (const auto& [objectId, kind] : listener.GetObjects())
    {
        const EngineObject* const object =
            kind == WorldObjectsListener::Kind::Breakable ? EngineObject::Find(objectId) : nullptr;
        if (object == nullptr || object->GetName().empty())
        {
            continue;
        }
        ++count;
        if (!serverPresent.contains(NetworkProtocol::HashObjectName(object->GetName())))
        {
            absent.push_back(objectId);
        }
    }
    unsigned removed = 0;
    for (const int objectId : absent)  // Remove deletes objects: by id, one after another
    {
        if (const LuaGameObject object = LuaGame::GetObjectById(objectId); object.IsValid() && object.Remove())
        {
            ++removed;
        }
    }
    Log::Write("world objects: {} breakable objects here, the host has {}; {} removed here", count, serverPresent.size(),
               removed);
}
