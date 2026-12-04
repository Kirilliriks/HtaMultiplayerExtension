// WrappedTeam.cpp

#include "multiplayer/objects/WrappedTeam.h"

#include "objects/EngineObject.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "lua/LuaGame.h"

#include <utility>

namespace
{
    constexpr std::string_view PlainTeamPrototypeName = "team";

    bool IsTeamObject(const LuaGameObject& object)
    {
        int objectId = -1;
        if (!object.IsValid() || !object.GetId(objectId))
        {
            return false;
        }
        const EngineObject* const engineObject = EngineObject::Find(objectId);
        return engineObject != nullptr && engineObject->IsKindOf(EngineClasses::Team);
    }
}

WrappedTeam::WrappedTeam(LuaGameObject teamObject) : object(std::move(teamObject))
{
    if (!object.GetId(objectId))
    {
        objectId = -1;
    }
}

WrappedTeam WrappedTeam::FromObject(LuaGameObject object)
{
    return IsTeamObject(object) ? WrappedTeam(std::move(object)) : WrappedTeam();
}

bool WrappedTeam::Exists() const
{
    return object.IsValid() && objectId >= 0 && EngineObject::Find(objectId) != nullptr;
}

bool WrappedTeam::GetId(int& teamObjectId) const
{
    teamObjectId = objectId;
    return objectId >= 0;
}

bool WrappedTeam::Remove() const
{
    return Exists() && object.Remove();
}

WrappedTeam WrappedTeam::FindByName(std::string_view teamName)
{
    return teamName.empty() ? WrappedTeam() : FromObject(LuaGame::GetObjectByName(teamName));
}

WrappedTeam WrappedTeam::Create(const VehicleTeam& description, int belong)
{
    if (description.name.empty())
    {
        return WrappedTeam();
    }
    if (!description.prototypeName.empty())
    {
        WrappedTeam team = FromObject(LuaGame::CreateObject(description.prototypeName, description.name, belong));
        if (team.IsValid())
        {
            return team;
        }
    }
    return FromObject(LuaGame::CreateObject(PlainTeamPrototypeName, description.name, belong));
}

bool WrappedTeam::ReadDescription(VehicleTeam& description) const
{
    description = VehicleTeam();
    description.objectId = objectId;
    return Exists() && object.GetName(description.name) && object.GetPrototypeName(description.prototypeName);
}

bool WrappedTeam::AddVehicle(const WrappedVehicle& vehicle) const
{
    return Exists() && object.AddChild(vehicle.GetLuaObject());
}
