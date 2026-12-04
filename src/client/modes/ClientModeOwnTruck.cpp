// ClientModeOwnTruck.cpp - ClientMode's the player's own truck: its place, camera, look, health and supplies as the server keeps them (ClientMode.h)

#include "client/modes/ClientMode.h"

#include "debug/DesyncReport.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePrototype.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <initializer_list>
#include <optional>
#include <set>
#include <string>
#include <vector>

namespace
{
    // the own truck's guns differ from the server's puppet's longer than an appearance on its way takes: a desync
    constexpr double GunCountDesyncSeconds = 5.0;
    // the camera the player had (Spawn) is turned back this long after the truck is placed (the game may still set
    // its own while it settles the new truck)
    constexpr double CameraRestoreSeconds = 0.5;
}

bool ClientMode::ReadOwnTruck(VehicleSnapshot& localVehicle, double now)
{
    // the world goes on behind the level map (UpdateGamePause), and the game moves its marks only as it opens
    if (session.IsConnected())
    {
        EngineGame::UpdateShownLevelMap();
    }
    speedometerLines.SetPing(session.IsConnected() ? session.GetPing(NetworkProtocol::ServerPlayerId) : std::nullopt);
    std::string localVehicleFailure;
    const bool hasLocalVehicle = WrappedPlayerVehicle::Find().ReadSnapshot(localVehicle, localVehicleFailure);
    // the trigger per weapon, as the player's fire orders give it (a tap shorter than a frame of states still goes
    // out once); the server's copy shoots with it
    if (hasLocalVehicle)
    {
        if (heldWeaponsVehicleId != EngineGame::GetOwnPlayerVehicleId())
        {
            heldWeapons = pressedWeapons = 0;  // another truck: its guns' orders start off
            heldWeaponsVehicleId = EngineGame::GetOwnPlayerVehicleId();
        }
        localVehicle.firingWeapons = heldWeapons | pressedWeapons;
        pressedWeapons = 0;
    }
    ReportLocalVehicleProblems(localVehicleFailure);
    RestoreOwnCamera(now);
    CameraAngles camera;
    camera.known = EngineGame::GetCameraAngles(camera.yaw, camera.pitch);
    clientSession.SetLocalCamera(camera);
    return hasLocalVehicle;
}

#ifdef MULTIPLAYER_EXTENSION_DEBUG
// Once a second, the aim sent for the own truck (compare with what its
// turret does on screen).
void ClientMode::WriteAimDiagnostic(double now, const VehicleSnapshot& vehicle)
{
    if (now < nextAimDiagnosticTime)
    {
        return;
    }
    nextAimDiagnosticTime = now + 1.0;
    const Vector3& aim = vehicle.aimPoint;
    const std::optional<ServerHealthReport>& report = clientSession.GetServerHealthReport();
    Log::Write("diagnostic: own aim point ({:.1f}, {:.1f}, {:.1f}), {:.1f} m away{}, own fuel {:.2f}{}", aim.x, aim.y,
               aim.z, (aim - vehicle.position).Length(), vehicle.hasAimPoint ? "" : " (unknown)", vehicle.fuel,
               report ? std::format(" (the host's count {:.2f})", report->fuel) : std::string());
}
#endif

#ifdef MULTIPLAYER_EXTENSION_DEBUG
// The own truck's guns once per level, and every change of the firing flag that is sent.
void ClientMode::WriteFiringDiagnostic(const VehicleSnapshot& vehicle)
{
    if (!ownGunsLogged)
    {
        ownGunsLogged = true;
        std::string description;
        if (const EngineVehicle* const engineVehicle = WrappedPlayerVehicle::Find().GetEngineVehicle())
        {
            for (const EngineGun* gun : engineVehicle->GetGuns())
            {
                description += std::format(" {} {}{}", gun->GetId(), gun->GetClass().GetName(),
                                           gun->IsFiring() ? " (firing)" : "");
            }
        }
        Log::Write("diagnostic: own guns:{}", description.empty() ? " none found" : description);
    }
    if (vehicle.IsFiring() != lastOwnFiring)
    {
        lastOwnFiring = vehicle.IsFiring();
        Log::Write("diagnostic: own truck {} firing (guns 0x{:X})", lastOwnFiring ? "started" : "stopped",
                   vehicle.firingWeapons);
    }
}
#endif

// Logs when the reason the local truck cannot be read changes (not every tick).
void ClientMode::ReportLocalVehicleProblems(const std::string& failure)
{
    if (failure == lastLocalVehicleFailure)
    {
        return;
    }
    lastLocalVehicleFailure = failure;
    if (lastLocalVehicleFailure.empty())
    {
        Log::Write("local truck readable");
    }
    else
    {
        Log::Write("local truck not readable: {}", lastLocalVehicleFailure);
    }
}

// client: the own truck becomes the host's at the host's place: the serialized truck of the spawn
// (the co-op save's, the level's own, or a new one the host made), every part, gun and trunk item
// as the host's puppet of it has them.
bool ClientMode::TakePlace(const SpawnOrder& spawn)
{
    if (spawn.serializedTruck.empty())
    {
        Log::Write("own truck: the host's spawn has no serialized truck");
        return false;
    }
    LuaVehicle created;
    int objectId = -1;
    {
        // the own truck, not a world vehicle (those come from the host)
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        objectId = EngineObject::LoadXml(spawn.serializedTruck, std::string());
        created = objectId >= 0 ? LuaGame::GivePlayerVehicle(LuaGame::GetObjectById(objectId)) : LuaVehicle();
    }
    if (!created.IsValid())
    {
        Log::Write("own truck: the host's serialized truck cannot be made: {}", LuaScript::GetLastError());
        if (objectId >= 0)
        {
            LuaGame::GetObjectById(objectId).Remove();
        }
        return false;  // FollowServer tries again a moment later
    }
    // the rotation first: the game puts a vehicle on the ground as it is turned
    created.SetRotation(spawn.rotation);
    created.SetPositionOnGround(spawn.position);
    if (spawn.money >= 0)
    {
        // the player's own money, as the host keeps it (the fresh level has its own)
        if (LuaGame::SetPlayerMoney(spawn.money))
        {
            Log::Write("own money: {} (the host's record)", spawn.money);
        }
    }
    if (spawn.camera.known)
    {
        // the aim the player had (co-op save): the level load set the camera behind the truck
        ownCameraToRestore = spawn.camera;
        ownCameraRestoreUntil = GetSecondsSinceStart() + CameraRestoreSeconds;
        EngineGame::SetCameraAngles(spawn.camera.yaw, spawn.camera.pitch);
        Log::Write("own camera: turned back to yaw {:.2f}, pitch {:.2f}", spawn.camera.yaw, spawn.camera.pitch);
    }
    std::string prototypeName;
    WrappedVehicle(created).GetPrototypeName(prototypeName);
    Log::Write("own truck: the serialized '{}' at the host's place ({:.1f}, {:.1f}, {:.1f})", prototypeName,
               spawn.position.x, spawn.position.y, spawn.position.z);
    if (session.HasPlayerNoCollision(session.GetLocalPlayerId()))
    {
        ApplyGhosts();  // an admin's ghost: the new own truck too
    }
    return true;
}

// client: keeps the camera at the player's own (TakePlace) while the game settles the new truck.
void ClientMode::RestoreOwnCamera(double now)
{
    if (ownCameraRestoreUntil < 0.0)
    {
        return;
    }
    if (now >= ownCameraRestoreUntil)
    {
        ownCameraRestoreUntil = -1.0;
        return;
    }
    EngineGame::SetCameraAngles(ownCameraToRestore.yaw, ownCameraToRestore.pitch);
}

// client: the host decided the own truck is destroyed: it is destroyed here too, by what destroyed
// it there (the game's own death is blocked, OnPlayerVehicleDestroyed).
void ClientMode::DestroyOwnTruck()
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    float health = 0.0f;
    if (!truck.GetHealth(health) || health <= 0.0f)
    {
        return;  // destroyed here already
    }
    for (const NetworkProtocol::DestroyedPlayer& destroyed : session.GetDestroyedPlayers())
    {
        if (destroyed.playerId == session.GetLocalPlayerId())
        {
            const std::string damageSource = truck.Destroy(
                worldVehiclesManager.FindSharedVehicle(destroyed.damageSource, session.GetLocalPlayerId(), vehiclesManager),
                static_cast<EngineVehicle::DeathKind>(destroyed.deathKind));
            Log::Write("own truck: destroyed as in the host's game (damage source {}, death kind {})", damageSource,
                       destroyed.deathKind);
            int truckId = -1;
            if (truck.GetId(truckId))
            {
                clientSceneManager.GetClientDebris().VehicleDestroyed(truckId);
            }
            return;
        }
    }
}

// The own truck: its health (clients: the host's, see UpdateOwnHealth), and its appearance. The
// host decides every truck (a client reports none of it): a client's truck takes the
// host's appearance of it (FollowOwnAppearance); the host's own is read when the truck is new or
// its parts or skin changed (AppearanceListener) and sent at once (the session sends it only when
// it changed, and to a truck that spawns).
// client: the own truck follows the host's word (its health, its appearance, its fuel and shells).
void ClientMode::UpdateLocalTruck(double now)
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    UpdateOwnHealth(truck);
    FollowOwnAppearance(truck);
    FollowOwnSupplies(truck, now);
}

// client: the host decides the truck's health (its puppet there takes the hits): the truck
// has the host's every tick, a hit in this game shows when the host's game counts it. Health
// the truck gains here (repairs) is counted for the host to add. Never below MinimumHealth here:
// dying through the "hp" modifier (without a damage source) fails an assertion in the game's
// death handling; the host's word that the truck is destroyed destroys it (DestroyOwnTruck).
// client: the host's appearance of the own truck (sent when the host changed it: a checked
// request, a truck trade), put on it once the player's own work waits for nothing (an open
// inventory window, its work, a town deal: the host's answer brings the appearance after them).
void ClientMode::FollowOwnAppearance(const WrappedPlayerVehicle& truck)
{
    const VehicleAppearance* const appearance = clientSession.GetOwnAppearance();
    // (a new truck that waits to be taken: the host's appearance is that one's)
    if (appearance == nullptr || clientSession.GetOwnAppearanceVersion() == appliedOwnAppearance ||
        clientInventoryManager.IsWindowOpen() || clientSession.HasPendingInventoryChanges() || clientSession.HasPendingTownDeals() ||
        clientSession.HasSpawn() || !truck.IsValid())
    {
        return;
    }
    appliedOwnAppearance = clientSession.GetOwnAppearanceVersion();
    VehicleAppearance before;
    truck.ReadAppearance(before);
    // its guns and gadgets as the host serialized them (their affixes): a new truck has none built
    if (int truckId = -1; truck.GetId(truckId) && truckId != ownSerializedPartsTruckId)
    {
        ownSerializedPartsTruckId = truckId;
        ownSerializedParts.clear();
    }
    const unsigned changes = truck.ApplyAppearance(*appearance, "own truck (the host's)") +
                             truck.ApplySerializedParts(*appearance, ownSerializedParts, "own truck (the host's)");
    if (changes > 0)
    {
        // what differed (a part this game had another of is a sign the two games went apart)
        std::string differences;
        const auto partIn = [](const VehicleAppearance& source, const std::string& slotName)
        {
            const auto part = std::ranges::find(source.parts, slotName, &VehicleAppearance::Part::slotName);
            return part != source.parts.end() ? part->prototypeName : std::string();
        };
        std::set<std::string> slotNames;
        for (const VehicleAppearance* const side : std::initializer_list<const VehicleAppearance*>{&before, appearance})
        {
            for (const VehicleAppearance::Part& part : side->parts)
            {
                slotNames.insert(part.slotName);
            }
        }
        for (const std::string& slotName : slotNames)
        {
            if (const std::string here = partIn(before, slotName), host = partIn(*appearance, slotName); here != host)
            {
                differences += std::format(", {} '{}' -> '{}'", slotName, here, host);
            }
        }
        if (appearance->skin >= 0 && appearance->skin != before.skin)
        {
            differences += std::format(", skin {} -> {}", before.skin, appearance->skin);
        }
        Log::Write("own truck: {} part(s) or skin set as the host has them{}", changes, differences);
    }
}

void ClientMode::UpdateOwnHealth(const WrappedPlayerVehicle& truck)
{
    float health = 0.0f;
    if (!truck.GetHealth(health) || health <= 0.0f)
    {
        return;  // destroyed in this game (a real hit)
    }
    if (ownLastHealth >= 0.0f && health > ownLastHealth + VehiclePuppetController::HealthTolerance)
    {
        ownHealing += health - ownLastHealth;
        Log::Write("own truck: repaired by {:.1f} ({:.1f} -> {:.1f})", health - ownLastHealth, ownLastHealth,
                   health);
    }
    if (const std::optional<ServerHealthReport>& report = clientSession.GetServerHealthReport())
    {
        // the repairs the host has not added yet still count
        const float serverHealth = report->health + std::max(ownHealing - report->healing, 0.0f);
        const float wanted = std::max(serverHealth, VehiclePuppetController::MinimumHealth);
        if (std::abs(health - wanted) > VehiclePuppetController::HealthTolerance && truck.SetHealth(wanted))
        {
            health = wanted;
        }
    }
    ownLastHealth = health;
    clientSession.SetLocalHealing(ownHealing);
}

// client: the host counts the truck's fuel and shells (its puppet burns and fires them there, a
// refill is a town deal it checks) and sends them when they change: the truck takes each new count.
// This game burns no fuel of its own (SetPlayerFuelBurn), so the fuel is the last count; between
// counts it fires as the game does. Not while a town deal waits (a refill here
// comes first, the host's answer brings it). Shells: only the gun's total (charge + pool) is
// compared, the charge is kept where it can be (a recharge runs at another moment in each game)
// and the pool takes the difference; only a count that has every shot of this game in it (the
// report's lastShot: the host fires each as it comes) - an older one leaves the shells alone, so
// its own shots show at once and no count of the host's lacks them.
void ClientMode::FollowOwnSupplies(const WrappedPlayerVehicle& truck, double now)
{
    const std::optional<ServerHealthReport>& report = clientSession.GetServerHealthReport();
    if (!report || clientSession.GetServerHealthVersion() == appliedOwnSupplies || clientSession.HasPendingTownDeals())
    {
        return;
    }
    const std::vector<EngineGun*> weapons = truck.GetWeapons();
    if (weapons.size() != report->weaponsAmmunition.size() && !report->weaponsAmmunition.empty())
    {
        // its guns are not the host's puppet's yet (an appearance on its way)
        if (ownGunsDifferSince < 0.0)
        {
            ownGunsDifferSince = now;
        }
        if (syncInspector && now - ownGunsDifferSince >= GunCountDesyncSeconds)
        {
            syncInspector->ReportDesync(DesyncReport::GunCountDiffers(static_cast<std::int64_t>(report->weaponsAmmunition.size()),
                                                                      static_cast<std::int64_t>(weapons.size())));
        }
        return;
    }
    ownGunsDifferSince = -1.0;
    if (EngineVehicle* const vehicle = truck.GetEngineVehicle(); vehicle != nullptr && report->fuel >= 0.0f)
    {
        vehicle->SetFuel(report->fuel);
    }
    const bool shotsCounted = clientShotsManager.AreOwnShotsCounted(report->lastShot);
    bool waits = false;
    for (std::size_t index = 0; index < report->weaponsAmmunition.size(); ++index)
    {
        EngineGun* const gun = weapons[index];
        const int charge = gun->GetShellsInCharge();
        const int total = charge + gun->GetShellsInPool();
        const int serverTotal = std::max(report->weaponsAmmunition[index].shellsInCharge, 0) +
                              std::max(report->weaponsAmmunition[index].shellsInPool, 0);
        if (serverTotal == total)
        {
            continue;
        }
        if (!shotsCounted)
        {
            waits = true;
            continue;
        }
        if (syncInspector)
        {
            syncInspector->ReportDesync(
                DesyncReport::ShellsDiffer(EnginePrototype::GetName(gun->GetPrototypeId()), serverTotal, total));
        }
        const int newCharge = std::min(charge, serverTotal);
        gun->SetShellsInCharge(newCharge);
        gun->SetShellsInPool(serverTotal - newCharge);
    }
    if (!waits)
    {
        appliedOwnSupplies = clientSession.GetServerHealthVersion();
    }
}
