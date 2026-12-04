// WorldVehiclesManager.cpp

#include "multiplayer/WorldVehiclesManager.h"

#include "listeners/WorldVehiclesListener.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "lua/LuaGame.h"
#include "objects/EngineClass.h"
#include "objects/EngineGame.h"

#include <cmath>
#include <format>
#include <limits>
#include <utility>
#include <string>
#include <vector>

void WorldVehiclesManager::Update(const WorldVehiclesListener::Events& events, const std::set<int>& changedAppearances,
                                  const VehiclesManager& players, double now)
{
    UpdateRole(events, changedAppearances, players, now);
}

SharedVehicleReference WorldVehiclesManager::ShareVehicle(int objectId, const VehiclesManager& players) const
{
    using Kind = SharedVehicleReference::Kind;
    if (objectId < 0)
    {
        return SharedVehicleReference();
    }
    if (IsSentVehicle(objectId))
    {
        return {Kind::World, objectId};
    }
    if (const std::optional<PlayerId> player = players.FindPlayerOfPuppet(objectId))
    {
        return {Kind::Player, *player};
    }
    return SharedVehicleReference();  // not a vehicle (or not one the clients know)
}

int WorldVehiclesManager::FindSharedVehicle(const SharedVehicleReference& reference, PlayerId localPlayerId,
                                            const VehiclesManager& players) const
{
    switch (reference.kind)
    {
    case SharedVehicleReference::Kind::Player:
        return reference.id == localPlayerId ? GetOwnTruckId()
                                             : players.FindPuppetObjectId(static_cast<PlayerId>(reference.id));
    case SharedVehicleReference::Kind::World:
        return FindWorldObjectId(reference.id);
    case SharedVehicleReference::Kind::None:
        break;
    }
    return -1;
}

void WorldVehiclesManager::ForgetAll()
{
    WorldVehiclesListener::Forget();
}

// A player's own truck is synchronized as a player, not as a world vehicle; nor is any other
// truck the player object holds (e.g. one a workshop's truck deal or swap gave it), nor a copy
// of one: the workshop's try-on trucks hang on no player and keep the copied truck's name,
// whichever it is. Each game's copies are its own: the host does not send them, and a client
// does not remove them as vehicles the host lacks.
bool WorldVehiclesManager::IsPlayersTruck(const WrappedVehicle& vehicle, int ownTruckId)
{
    const int objectId = vehicle.GetObjectId();
    if (objectId >= 0 && objectId == ownTruckId)
    {
        return true;
    }
    const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        return false;
    }
    if (engineVehicle->IsPlayerControlled() || engineVehicle->HasPlayerVehicleName() ||
        engineVehicle->IsPlayerVehicleCopy())
    {
        return true;
    }
    const EngineObject* const parent = EngineObject::Find(engineVehicle->GetParentId());
    return parent != nullptr && parent->IsKindOf(EngineClasses::Player);
}

int WorldVehiclesManager::GetOwnTruckId()
{
    return WrappedPlayerVehicle::Find().GetObjectId();
}
