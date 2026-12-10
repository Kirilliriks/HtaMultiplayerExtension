// WrappedPlayerVehicle.cpp

#include "multiplayer/objects/WrappedPlayerVehicle.h"

#include "multiplayer/objects/VehiclePuppetController.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineObject.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"

#include <string>
#include <utility>

namespace
{
    constexpr float MinimumCameraDistance = 0.5f;  // m: closer than this the aim is unknown
    constexpr float FallbackAimDistance = 100.0f;  // m along the camera's line of sight
}

WrappedPlayerVehicle WrappedPlayerVehicle::Find()
{
    // the own truck, also while another one stands in as the game's player truck (the story teller's)
    if (EngineGame::GetPlayerVehicleStandIn() >= 0)
    {
        const int ownId = EngineGame::GetOwnPlayerVehicleId();
        return WrappedPlayerVehicle(ownId >= 0 ? LuaGame::GetVehicleById(ownId) : LuaVehicle());
    }
    return WrappedPlayerVehicle(LuaGame::GetPlayerVehicle());
}

WrappedPlayerVehicle WrappedPlayerVehicle::FindGamePlayerTruck()
{
    return WrappedPlayerVehicle(LuaGame::GetPlayerVehicle());
}

std::optional<WrappedPlayerVehicle> WrappedPlayerVehicle::SpawnPuppet(PlayerId playerId, const VehicleSnapshot& state,
                                                                      unsigned spawnNumber, int side)
{
    // the way the game's scripts create a vehicle (LuaGame::CreateTeamOfOne, which names it); not reported as a
    // world vehicle
    const std::string logName = "player " + std::to_string(playerId) + " puppet";
    const std::string teamName =
        "MultiplayerExtensionPlayer" + std::to_string(playerId) + "_" + std::to_string(spawnNumber);
    const std::string vehicleName = LuaGame::GetTeamVehicleName(teamName);
    const WorldVehiclesListener::OwnCreationScope ownCreation;
    for (const std::string_view prototype : {std::string_view(state.prototypeName), FallbackPrototypeName})
    {
        const LuaGameObject team = LuaGame::CreateTeamOfOne(teamName, side, state.position, prototype);
        WrappedPlayerVehicle puppet(LuaGame::GetVehicleByName(vehicleName));
        if (team.IsValid() && puppet.IsValid())
        {
            puppet.ownTeam = WrappedTeam(team);
            puppet.SetUpPuppet(state, logName);
            Log::Write("{} {} created in its team ({})", logName, vehicleName, prototype);
#ifdef MULTIPLAYER_EXTENSION_DEBUG
            if (const EngineVehicle* const ownVehicle = Find().GetEngineVehicle())
            {
                Log::Write("diagnostic: own truck: {}", ownVehicle->Describe());
            }
#endif
            return puppet;
        }
        if (team.IsValid())
        {
            team.Remove();  // a team without its vehicle
        }
        Log::Write("{}: cannot create a '{}' in a team ({})", logName, prototype, LuaScript::GetLastError());
    }
    return std::nullopt;
}

std::optional<WrappedPlayerVehicle> WrappedPlayerVehicle::SpawnSerializedPuppet(PlayerId playerId,
                                                                                const std::string& serializedTruck,
                                                                                const VehicleSnapshot& state,
                                                                                unsigned spawnNumber, int side)
{
    const std::string logName = "player " + std::to_string(playerId) + " puppet";
    const std::string teamName =
        "MultiplayerExtensionPlayer" + std::to_string(playerId) + "_" + std::to_string(spawnNumber);
    const std::string vehicleName = LuaGame::GetTeamVehicleName(teamName);  // as SpawnPuppet's
    const WorldVehiclesListener::OwnCreationScope ownCreation;
    // made again as the game loads a saved truck: its guns' own fields carry its gadgets' changes already, which a
    // plain load would put on them again
    const int objectId = EngineObject::LoadSavedXml(serializedTruck, vehicleName);
    WrappedPlayerVehicle puppet(LuaGame::GetVehicleById(objectId));
    const LuaGameObject team = objectId >= 0 ? LuaGame::CreateTeamFor(LuaGame::GetObjectById(objectId), teamName, side)
                                             : LuaGameObject();
    if (!puppet.IsValid() || !team.IsValid())
    {
        Log::Write("{}: the serialized truck cannot be made ({})", logName,
                   objectId < 0 ? "the game made nothing of it" : "no team for it");
        if (objectId >= 0)
        {
            LuaGame::GetObjectById(objectId).Remove();
        }
        return std::nullopt;
    }
    // the rotation first: the game puts a vehicle on the ground as it is turned
    puppet.SetRotation(state.rotation);
    puppet.SetPositionOnGround(state.position);
    puppet.ownTeam = WrappedTeam(team);
    puppet.serialized = true;
    puppet.SetUpPuppet(state, logName);
    Log::Write("{} {} made of its serialized truck in its team ({})", logName, vehicleName, state.prototypeName);
    return puppet;
}

void WrappedPlayerVehicle::SetUpPuppet(const VehicleSnapshot& state, const std::string& logName)
{
    MakePuppet(state, logName, true);
    // far from the own truck the game turns a vehicle's physics off, and a puppet without it
    // cannot be driven: another player's truck counts like the own one for that
    if (EngineVehicle* const engineVehicle = GetEngineVehicle(); engineVehicle == nullptr || !engineVehicle->SetPhysicsAnchor(true))
    {
        Log::Write("{}: its physics may turn off far from the own truck", logName);
    }
    // the game lets only a player-controlled vehicle's hits anger the hit object's side: another
    // player's truck counts like the own one (on the host; a client changes no tolerance of its
    // own, RelationsManager)
    if (EngineVehicle* const engineVehicle = GetEngineVehicle(); engineVehicle == nullptr || !engineVehicle->SetAngersSides(true))
    {
        Log::Write("{}: its hits anger no side", logName);
    }
    // and multiplies only a player-controlled vehicle's rams: another player's truck rams as hard
    // in the host's game as in its own
    if (EngineVehicle* const engineVehicle = GetEngineVehicle(); engineVehicle == nullptr || !engineVehicle->SetRamsAsPlayer(true))
    {
        Log::Write("{}: its rams do a world vehicle's damage", logName);
    }
}

bool WrappedPlayerVehicle::Remove() const
{
    const bool removed = WrappedVehicle::Remove();
    if (ownTeam.IsValid())
    {
        ownTeam.Remove();
    }
    return removed;
}

EngineObject* WrappedPlayerVehicle::GetCursorTarget() const
{
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    return engineVehicle != nullptr ? engineVehicle->GetCursorTarget() : nullptr;
}

int WrappedPlayerVehicle::GetCursorTargetId() const
{
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    return engineVehicle != nullptr ? engineVehicle->GetCursorTargetId() : -1;
}

bool WrappedPlayerVehicle::ReadSnapshot(VehicleSnapshot& snapshot, std::string& failure) const
{
    if (!WrappedVehicle::ReadSnapshot(snapshot, failure))
    {
        return false;
    }
    const EngineVehicle* const engineVehicle = GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        return true;
    }
    // the engine's own aim point: exactly where the guns aim
    if (const std::optional<Vector3> aimPoint = engineVehicle->GetAimPoint())
    {
        snapshot.aimPoint = *aimPoint;
        snapshot.hasAimPoint = true;
        return true;
    }
    // otherwise far ahead along the camera's line of sight (through the point it looks at)
    const float cameraHeight = engineVehicle->GetCameraHeight();
    Vector3 cameraPosition;
    if (LuaGame::GetCameraPosition(cameraPosition))
    {
        const Vector3 lineOfSight = snapshot.position + Vector3(0.0f, cameraHeight, 0.0f) - cameraPosition;
        const float length = lineOfSight.Length();
        if (length > MinimumCameraDistance)
        {
            snapshot.aimPoint = snapshot.position + Vector3(0.0f, cameraHeight, 0.0f) +
                                lineOfSight * (FallbackAimDistance / length);
            snapshot.hasAimPoint = true;
        }
    }
    return true;
}
