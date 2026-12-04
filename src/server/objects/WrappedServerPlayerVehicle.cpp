// WrappedServerPlayerVehicle.cpp

#include "server/objects/WrappedServerPlayerVehicle.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "objects/EngineVehicle.h"

#include <string>
#include <utility>

std::optional<WrappedPlayerVehicle> WrappedServerPlayerVehicle::TakeOverTruck(int objectId, const VehicleSnapshot& state)
{
    WrappedServerPlayerVehicle truck(LuaGame::GetVehicleById(objectId));
    if (!truck.IsValid() || !truck.Exists())
    {
        return std::nullopt;
    }
    const std::string logName = IsPuppet() ? GetPuppetController()->GetLogName() : "puppet";
    // the old one: the town's ordinary truck from now on
    StopPuppet();
    if (EngineVehicle* const engineVehicle = Exists() ? GetEngineVehicle() : nullptr)
    {
        engineVehicle->SetPhysicsAnchor(false);
        engineVehicle->SetAngersSides(false);
        engineVehicle->SetRamsAsPlayer(false);
    }
    // the new one, as SpawnPuppet makes one (its team: the old one's)
    truck.ownTeam = std::move(ownTeam);
    ownTeam = WrappedTeam();
    truck.SetUpPuppet(state, logName);
    Log::Write("{}: now truck {} ({}), traded for {}", logName, objectId, state.prototypeName, GetObjectId());
    return std::optional<WrappedPlayerVehicle>(std::move(truck));  // (no state of its own beyond the puppet's)
}
