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
#include <deque>
#include <format>
#include <initializer_list>
#include <iterator>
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
        // made again as the game loads a saved truck: its guns' own fields carry its gadgets' changes already, which a
        // plain load would put on them again
        objectId = EngineObject::LoadSavedXml(spawn.serializedTruck, std::string());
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
// comes first, the host's answer brings it). Shells: the host's count has the own shots up to its
// lastShot, and this game fires on meanwhile, so the count is compared with this game's own record of
// that moment (ownShellsRecords: each tick's shells with the last shot then) and the difference - a shot
// the host's gun did not fire (still recharging there, or empty), a shell spent here alone - goes onto
// the shells as they are now, also in the middle of a burst. The charge follows the host's too, while
// this gun has not recharged since that moment (a recharge fills the charge at another moment in each
// game): a recharge the host's gun started and this one did not starts here (the game's reload, with
// the host's charge), so this gun fires no shot the host's would refuse; else the charge takes the
// difference of the host's and the pool the rest. A recharge both guns run takes the host's progress
// (and the time its count took to arrive), so this one ends when the host's does, not before it.
void ClientMode::FollowOwnSupplies(const WrappedPlayerVehicle& truck, double now)
{
    const std::vector<EngineGun*> weapons = truck.GetWeapons();
    std::vector<OwnShellsRecord::Gun> current;
    current.reserve(weapons.size());
    for (const EngineGun* const gun : weapons)
    {
        const int charge = gun->GetShellsInCharge();
        current.push_back({charge + gun->GetShellsInPool(), charge, gun->IsRecharging()});
    }
    if (!ownShellsRecords.empty() && ownShellsRecords.back().guns.size() != current.size())
    {
        ownShellsRecords.clear();  // other guns: the old records count other shells
    }
    const std::uint32_t lastShot = clientShotsManager.GetLastShot();
    if (!ownShellsRecords.empty() && ownShellsRecords.back().lastShot == lastShot)
    {
        // no shot since: the newest shells of that moment, and whether it recharged at any tick of it
        for (std::size_t index = 0; index < current.size(); ++index)
        {
            OwnShellsRecord::Gun& gun = ownShellsRecords.back().guns[index];
            gun.total = current[index].total;
            gun.charge = current[index].charge;
            gun.recharged = gun.recharged || current[index].recharged;
        }
    }
    else
    {
        constexpr std::size_t MaximumRecords = 1024;  // ticks with shots the host has not counted yet
        ownShellsRecords.push_back({lastShot, current});
        if (ownShellsRecords.size() > MaximumRecords)
        {
            ownShellsRecords.pop_front();
        }
    }

    const std::optional<ServerHealthReport>& report = clientSession.GetServerHealthReport();
    if (!report || clientSession.GetServerHealthVersion() == appliedOwnSupplies || clientSession.HasPendingTownDeals())
    {
        return;
    }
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
    // this game's record of the moment the host's count has: its lastShot; none kept for it (no shot this
    // level, or the host has every one) - the shells as they are
    auto record = std::ranges::find_if(ownShellsRecords, [&](const OwnShellsRecord& entry)
                                       { return entry.lastShot == report->lastShot; });
    if (record == ownShellsRecords.end())
    {
        if (!clientShotsManager.AreOwnShotsCounted(report->lastShot))
        {
            return;  // a count from before a shot this game kept no record of: the next one
        }
        record = std::prev(ownShellsRecords.end());
    }
    for (std::size_t index = 0; index < report->weaponsAmmunition.size(); ++index)
    {
        const WeaponAmmunition& host = report->weaponsAmmunition[index];
        const OwnShellsRecord::Gun& then = record->guns[index];
        const OwnShellsRecord::Gun& here = current[index];
        EngineGun* const gun = weapons[index];
        const int serverTotal = std::max(host.shellsInCharge, 0) + std::max(host.shellsInPool, 0);
        const int difference = serverTotal - then.total;
        if (difference != 0 && syncInspector)
        {
            syncInspector->ReportDesync(
                DesyncReport::ShellsDiffer(EnginePrototype::GetName(gun->GetPrototypeId()), serverTotal, then.total));
        }
        const int total = std::max(here.total + difference, 0);
        int charge = std::min(here.charge, total);
        const bool follow = !then.recharged && !here.recharged;  // neither recharge filled this charge
        const bool startRecharging = follow && host.recharging;
        if (startRecharging)
        {
            charge = std::min(std::max(host.shellsInCharge, 0), total);
        }
        else if (follow)
        {
            charge = std::clamp(here.charge + std::max(host.shellsInCharge, 0) - then.charge, 0,
                                std::min(total, gun->GetChargeSize()));
        }
        if (total != here.total || charge != here.charge)
        {
            gun->SetShellsInCharge(charge);
            gun->SetShellsInPool(total - charge);
        }
        if (startRecharging)
        {
            gun->Reload();
        }
        if (host.recharging && gun->IsRecharging())
        {
            gun->SetRechargedSeconds(host.rechargedSeconds + static_cast<float>(clientSession.GetStateLeadSeconds(
                                                                 clientSession.GetLocalPlayerId())));
        }
        if (startRecharging)
        {
            Log::Write("guns: the host's gun {} recharges, this one did not: its recharging started (charge {}, pool {}, "
                       "{:.2f} s recharged as the host's)",
                       index, charge, total - charge, gun->GetRechargedSeconds());
        }
        // the later records had the same shells too few or too many: the next counts compare with what is here now
        for (auto later = record; later != ownShellsRecords.end(); ++later)
        {
            later->guns[index].total += total - here.total;
            later->guns[index].charge += charge - here.charge;
            later->guns[index].recharged = later->guns[index].recharged || startRecharging;
        }
    }
    ownShellsRecords.erase(ownShellsRecords.begin(), record);  // older than the host's count: never asked again
    appliedOwnSupplies = clientSession.GetServerHealthVersion();
}
