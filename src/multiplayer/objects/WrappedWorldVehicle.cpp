// WrappedWorldVehicle.cpp

#include "multiplayer/objects/WrappedWorldVehicle.h"

#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"

#include <format>
#include <string>
#include <utility>

std::optional<WrappedWorldVehicle> WrappedWorldVehicle::ObtainPuppet(const WorldVehicleSnapshot& snapshot,
                                                                    const std::set<int>& takenObjectIds,
                                                                    const WrappedTeam& team, bool& adopted)
{
    const std::string logName = std::format("world vehicle {} '{}'", snapshot.objectId, snapshot.objectName);
    adopted = false;
    LuaVehicle luaVehicle;
    if (!snapshot.objectName.empty())
    {
        // only the same kind of vehicle: names are not unique (every caravan truck of the game
        // has the same one), and a different one would have to be rebuilt down to its chassis
        luaVehicle = LuaGame::GetVehicleByName(snapshot.objectName);
        int localObjectId = -1;
        std::string localPrototypeName;
        adopted = luaVehicle.IsValid() && luaVehicle.GetId(localObjectId) && !takenObjectIds.contains(localObjectId) &&
                  luaVehicle.GetPrototypeName(localPrototypeName) &&
                  localPrototypeName == snapshot.vehicle.prototypeName;
    }
    if (!adopted)
    {
        luaVehicle = Create(snapshot.vehicle.prototypeName, snapshot.objectName, snapshot.belong, team, logName);
        if (!luaVehicle.IsValid())
        {
            return std::nullopt;
        }
    }

    WrappedWorldVehicle vehicle(std::move(luaVehicle));
    vehicle.MakePuppet(snapshot.vehicle, logName, false);
    Log::Write("{}: {} ({}, side {}, team '{}') at ({:.1f}, {:.1f}, {:.1f})", logName, adopted ? "taken over" : "created",
               snapshot.vehicle.prototypeName, snapshot.belong, snapshot.team.name, snapshot.vehicle.position.x,
               snapshot.vehicle.position.y, snapshot.vehicle.position.z);
    return vehicle;
}

LuaVehicle WrappedWorldVehicle::Create(std::string_view prototypeName, std::string_view objectName, int belong,
                                       const WrappedTeam& team, std::string_view logName)
{
    const WorldVehiclesListener::OwnCreationScope ownCreation;  // not a world vehicle of this game
    const auto createVehicle = [&](std::string_view prototype) {
        return team.IsValid() ? LuaVehicle(LuaGame::CreateObject(prototype, objectName, belong).GetLuaValue())
                              : LuaGame::CreateVehicle(prototype, objectName, belong);
    };
    LuaVehicle luaVehicle = createVehicle(prototypeName);
    if (!luaVehicle.IsValid())
    {
        Log::Write("{}: cannot create a '{}' ({}); using {}", logName, prototypeName, LuaScript::GetLastError(),
                   FallbackPrototypeName);
        luaVehicle = createVehicle(FallbackPrototypeName);
    }
    if (!luaVehicle.IsValid())
    {
        Log::Write("{}: creation failed: {}", logName, LuaScript::GetLastError());
        return luaVehicle;
    }
    if (team.IsValid() && !team.AddVehicle(WrappedVehicle(luaVehicle)))
    {
        Log::Write("{}: cannot put it into its team: {}", logName, LuaScript::GetLastError());
    }
    return luaVehicle;
}
