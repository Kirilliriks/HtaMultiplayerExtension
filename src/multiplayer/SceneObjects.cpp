// SceneObjects.cpp

#include "multiplayer/SceneObjects.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "network/ObjectXmlCodec.h"
#include "objects/EngineSceneObject.h"
#include "objects/EngineStaticAutoGun.h"

#include <algorithm>
#include <map>
#include <optional>
#include <string>

namespace
{
    // One of this game's scene objects.
    struct OwnObject
    {
        int objectId = -1;
        SceneObject::Kind kind = SceneObject::Kind::Dummy;
        std::string modelName;
        bool kept = false;
    };

    // A top object of the scene object classes with a name, saved with the game: its kind and
    // model (or node).
    bool Identify(const EngineObject* object, SceneObject::Kind& kind, std::string& modelName)
    {
        if (object == nullptr || object->GetParentId() != -1 || object->IsExcludedFromSave() ||
            object->GetName().empty())
        {
            return false;
        }
        if (const EngineDummyObject* dummy = object->As<EngineDummyObject>())
        {
            kind = SceneObject::Kind::Dummy;
            modelName = dummy->GetModelName();
            return true;
        }
        if (const EngineSgNodeObject* node = object->As<EngineSgNodeObject>())
        {
            kind = SceneObject::Kind::SgNode;
            modelName = node->GetNodeName();
            return true;
        }
        if (object->As<EngineBarricade>() != nullptr)
        {
            kind = SceneObject::Kind::Barricade;
            modelName.clear();
            return true;
        }
        return false;
    }

    // Its place, size and skin as on the host, in the order data\scripts\server.lua sets them.
    void Place(const LuaGameObject& object, const SceneObject& serverObject)
    {
        if (serverObject.kind == SceneObject::Kind::Barricade)
        {
            return;  // its children stand where the text put them: moving the barricade alone would leave them
        }
        object.SetRotation(serverObject.rotation);
        if (serverObject.kind == SceneObject::Kind::SgNode)
        {
            object.SetScale(serverObject.scale);
        }
        object.SetPosition(serverObject.position);
        if (serverObject.kind == SceneObject::Kind::Dummy)
        {
            object.SetSkin(serverObject.skin);
        }
    }

    // As CreateNewDummyObject / CreateNewSgNodeObject do it, with the host's prototype; a barricade
    // from the host's text, with its walls and turret as the host's game has them.
    bool CreateBarricade(const SceneObject& serverObject, bool& creating)
    {
        const std::optional<std::string> text = ObjectXmlCodec::Decode(serverObject.serialized);
        creating = true;
        const int objectId = text ? EngineObject::LoadXml(*text, serverObject.objectName) : -1;
        creating = false;
        if (objectId < 0)
        {
            Log::Write("scene: could not make the host's barricade '{}' ({})", serverObject.objectName,
                       serverObject.prototypeName);
            return false;
        }
        return true;
    }

    bool Create(const SceneObject& serverObject)
    {
        const LuaGameObject object = LuaGame::CreateObject(serverObject.prototypeName, serverObject.objectName, serverObject.belong);
        if (!object.IsValid())
        {
            Log::Write("scene: could not create the host's '{}' ({})", serverObject.objectName, serverObject.prototypeName);
            return false;
        }
        if (!serverObject.modelName.empty())
        {
            if (serverObject.kind == SceneObject::Kind::Dummy)
            {
                object.SetModelName(serverObject.modelName);
            }
            else
            {
                object.SetSgNode(serverObject.modelName);
            }
        }
        Place(object, serverObject);
        return true;
    }
}

std::vector<SceneObject> SceneObjects::Collect()
{
    std::vector<SceneObject> objects;
    for (const int objectId : EngineObject::GetAllIds())
    {
        SceneObject sceneObject;
        const EngineObject* const engineObject = EngineObject::Find(objectId);
        if (!Identify(engineObject, sceneObject.kind, sceneObject.modelName))
        {
            continue;
        }
        sceneObject.objectName = engineObject->GetName();
        if (sceneObject.kind == SceneObject::Kind::SgNode)
        {
            sceneObject.scale = static_cast<const EngineSgNodeObject*>(engineObject)->GetScale();
        }
        const LuaGameObject object = LuaGame::GetObjectById(objectId);
        if (!object.IsValid() || !object.GetPrototypeName(sceneObject.prototypeName) ||
            !object.GetPosition(sceneObject.position) || !object.GetRotation(sceneObject.rotation))
        {
            continue;
        }
        object.GetBelong(sceneObject.belong);
        if (sceneObject.kind == SceneObject::Kind::Dummy)
        {
            object.GetSkin(sceneObject.skin);
        }
        if (sceneObject.kind == SceneObject::Kind::Barricade)
        {
            const std::optional<std::string> text = engineObject->SaveXml();
            sceneObject.serialized = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
            if (sceneObject.serialized.empty() ||
                sceneObject.serialized.size() > NetworkProtocol::MaximumObjectDataBytes)
            {
                Log::Write("scene: barricade '{}' not sent (it could not be serialized)", sceneObject.objectName);
                continue;
            }
        }
        objects.push_back(std::move(sceneObject));
    }
    return objects;
}

void SceneObjects::Mirror(const std::vector<SceneObject>& serverObjects)
{
    std::map<std::string, std::vector<OwnObject>, std::less<>> ownObjects;  // by name
    for (const int objectId : EngineObject::GetAllIds())
    {
        OwnObject own;
        own.objectId = objectId;
        const EngineObject* const engineObject = EngineObject::Find(objectId);
        if (Identify(engineObject, own.kind, own.modelName))
        {
            ownObjects[std::string(engineObject->GetName())].push_back(std::move(own));
        }
    }

    unsigned kept = 0;
    unsigned created = 0;
    unsigned removed = 0;
    for (const SceneObject& serverObject : serverObjects)
    {
        LuaGameObject match;
        if (const auto sameName = ownObjects.find(serverObject.objectName); sameName != ownObjects.end())
        {
            for (OwnObject& own : sameName->second)
            {
                std::string prototypeName;
                if (own.kept || own.kind != serverObject.kind || own.modelName != serverObject.modelName)
                {
                    continue;
                }
                const LuaGameObject object = LuaGame::GetObjectById(own.objectId);
                if (object.IsValid() && object.GetPrototypeName(prototypeName) &&
                    prototypeName == serverObject.prototypeName)
                {
                    own.kept = true;
                    match = object;
                    break;
                }
            }
        }
        if (match.IsValid())
        {
            Place(match, serverObject);
            ++kept;
        }
        else if (serverObject.kind == SceneObject::Kind::Barricade ? CreateBarricade(serverObject, creatingBarricade)
                                                                  : Create(serverObject))
        {
            ++created;
            Log::Write("scene: created the host's '{}' ({} '{}')", serverObject.objectName, serverObject.prototypeName,
                       serverObject.modelName);
        }
    }
    for (const auto& [name, objects] : ownObjects)
    {
        for (const OwnObject& own : objects)
        {
            if (own.kept)
            {
                continue;
            }
            if (const LuaGameObject object = LuaGame::GetObjectById(own.objectId); object.IsValid() && object.Remove())
            {
                ++removed;
                Log::Write("scene: removed '{}' ('{}'): not in the host's game", name, own.modelName);
            }
        }
    }
    Log::Write("scene: the host's {} scene objects: {} here already, {} created, {} of this game's removed",
               serverObjects.size(), kept, created, removed);
}
