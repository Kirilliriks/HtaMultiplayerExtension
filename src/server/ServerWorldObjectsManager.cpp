// ServerWorldObjectsManager.cpp

#include "server/ServerWorldObjectsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"

#include <cmath>
#include <optional>
#include <string>

void ServerWorldObjectsManager::UpdateRole()
{
    listener.SetRecording(session.IsConnected());
    listener.SetBlocking(false);
    const std::vector<SceneBreakable> changes = listener.TakeChanges();
    for (const SceneEvent& part : NetworkProtocol::SplitBreakables(changes))
    {
        serverSession.SendSceneEvent(part);
    }
    sentCount += static_cast<unsigned>(changes.size());
    for (const WorldObjectsListener::Broken& made : listener.TakeBroken())
    {
        if (brokenFunction)
        {
            brokenFunction(made.objectName, ReadPieces(made.objectId));
        }
    }
}

SceneBreakables ServerWorldObjectsManager::CollectBreakables()
{
    SceneBreakables breakables;
    for (const auto& [objectId, kind] : listener.GetObjects())
    {
        const EngineBreakableObject* const object =
            kind == WorldObjectsListener::Kind::Breakable ? EngineBreakableObject::Find(objectId) : nullptr;
        if (object == nullptr || object->GetName().empty())
        {
            continue;
        }
        const std::string name(object->GetName());
        breakables.present.push_back(NetworkProtocol::HashObjectName(name));
        if (const EngineBreakableObject::State state = object->GetState(); state != EngineBreakableObject::State::Standing)
        {
            breakables.changed.push_back({name, static_cast<SceneBreakable::State>(state)});
        }
    }
    return breakables;
}
