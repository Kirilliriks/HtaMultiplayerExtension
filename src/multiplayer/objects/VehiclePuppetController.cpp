// VehiclePuppetController.cpp

#include "multiplayer/objects/VehiclePuppetController.h"

#include "listeners/PuppetListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaGameObject.h"
#include "data/VehiclePrototypes.h"
#include "lua/LuaScript.h"
#include "network/ObjectXmlCodec.h"
#include "objects/EngineGun.h"
#include "objects/EngineObject.h"

#include <algorithm>
#include <cmath>
#include <format>
#include <string>
#include <string_view>
#include <utility>

namespace
{
    constexpr double MaximumExtrapolationSeconds = 0.3;  // (a silent player's puppet stops then: VehiclesManager)
    constexpr float PositionCorrectionGain = 2.5f;     // 1/s: velocity per metre of error
    constexpr float RotationCorrectionGain = 3.0f;     // 1/s: angular velocity per radian of error
    constexpr float MaximumCorrectionSpeed = 12.0f;    // m/s
    constexpr float SnapDistance = 10.0f;              // m: place exactly beyond this error
    constexpr float SnapAngle = 1.2f;                  // rad (about 70 degrees)
    constexpr double SnapLogIntervalSeconds = 1.0;     // detailed logs: one snap line a second at most
    constexpr float AimDistance = 100.0f;              // m: how far ahead the guns aim without an aim point
    constexpr float AimHeight = 1.5f;                  // m above the puppet
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    constexpr double DiagnosticIntervalSeconds = 1.0;
    constexpr double CorrectionLogIntervalSeconds = 0.2;  // at most 5 correction lines a second
    constexpr float RadiansToDegrees = 57.2957795f;
#endif

    // Velocity mode. A moving puppet takes the whole motion (rise and fall, pitch and roll too):
    // with only the horizontal one set, it left a crest straight on, its front wheels in the air,
    // until a height error past a threshold pulled it down hard (a hop about once a second).
    // The other truck counts as parked: speed and throttle below these and the puppet in
    // place -> its velocity is not touched, so it stands on its own brake (setting it every
    // tick made a standing puppet bob whenever the real truck rocked, e.g. turning its turret).
    constexpr float ParkedSpeed = 0.5f;                // m/s
    constexpr float ParkedThrottle = 0.05f;
    constexpr float ParkedPositionError = 0.5f;        // m
    constexpr float ParkedYawError = 0.05f;            // rad (~3 deg)
    constexpr float ParkedTiltError = 0.45f;           // rad (~25 deg)
    // With throttle 0 the game brakes a rolling vehicle, which locks the puppet's wheels while
    // its body is moved. A throttle this small (above the game's 0.001 "zero") in the direction
    // of travel keeps the brake off without driving the truck.
    constexpr float RollingThrottle = 0.003f;
    constexpr float BrakingBrake = 0.5f;               // other truck's brake above this = braking
    constexpr float RollingSpeed = 0.5f;               // m/s
    // "follow route" with no route: the engine then keeps the throttle set here (see EngineVehicle::MoveStatus)
    constexpr EngineVehicle::MoveStatus PuppetMoveStatus = EngineVehicle::MoveStatus::FollowingRoute;

    // Engine mode: the truck is moved only by its own engine (so the wheels turn with the
    // ground). Its throttle is the other player's throttle plus a speed controller that
    // keeps it level with where the other truck is along the driving direction.
    constexpr float AlongTrackGain = 0.8f;             // 1/s: extra target speed per metre behind
    constexpr float MaximumCatchUpSpeed = 8.0f;        // m/s
    constexpr float ThrottlePerSpeedError = 0.25f;     // throttle per m/s of speed difference
    // Closer than this along the heading counts as "in place": no catch-up throttle. Without
    // it a few centimetres of error left a tiny throttle (0.01) on a standing puppet, which
    // also kept the game's parking brake off, so its wheels crept round forever.
    constexpr float AlongTrackDeadZone = 0.5f;         // m
    // The other truck counts as standing below this speed and throttle; the puppet then gets
    // throttle exactly 0 so the game parks it (brake) like a normal standing vehicle.
    constexpr float StandingSpeed = 0.3f;              // m/s
    constexpr float StandingThrottle = 0.05f;
    // Sideways drift and heading cannot be fixed with the throttle, so these are nudged
    // directly - sideways only, which leaves the forward motion (and the wheels) alone.
    constexpr float SidewaysCorrectionDistance = 1.0f; // m
    constexpr float SidewaysCorrectionGain = 1.5f;     // 1/s
    constexpr float EngineCorrectionAngle = 0.15f;     // rad (about 9 degrees)

    Vector3 ClampLength(const Vector3& vector, float maximumLength)
    {
        const float length = vector.Length();
        return length > maximumLength && length > 0.0f ? vector * (maximumLength / length) : vector;
    }
}

VehiclePuppetController::VehiclePuppetController(WrappedVehicle vehicle, std::string prototypeName, std::string logName,
                                   bool writeDiagnostics)
    : PuppetController(std::move(logName)),
      vehicle(std::move(vehicle)),
      prototypeName(std::move(prototypeName)),
      writeDiagnostics(writeDiagnostics)
{
}

void VehiclePuppetController::Release()
{
    if (ignoredObjectId >= 0)
    {
        PuppetListener::AcceptOrders(ignoredObjectId);
        ignoredObjectId = -1;
    }
    if (ignoredTeamObjectId >= 0)
    {
        PuppetListener::AcceptTeam(ignoredTeamObjectId);
        ignoredTeamObjectId = -1;
    }
}

void VehiclePuppetController::TakeControl(const VehicleSnapshot& state)
{
    // No AI at all: its team does not think (no attack, no move, no tactic), the driving and fire
    // orders that still come are dropped (its own behaviours give them), driving is script
    // controlled (custom control) and the guns too (custom weapons control - otherwise the AI
    // gunners aim at whatever they see): all of it comes only from the other vehicle.
    ignoredObjectId = vehicle.GetObjectId();
    if (ignoredObjectId >= 0)
    {
        PuppetListener::IgnoreOrders(ignoredObjectId);
    }
    int teamObjectId = -1;
    if (const WrappedTeam team = vehicle.GetTeam(); team.IsValid() && team.GetId(teamObjectId))
    {
        PuppetListener::IgnoreTeam(teamObjectId);
        ignoredTeamObjectId = teamObjectId;
    }
    else
    {
        Log::Write("{}: no team found; its AI may still give it orders", logName);
    }
    vehicle.SetCustomControlEnabled(true);
    weaponsUnderControl = vehicle.SetCustomControlWeapons(true);
    vehicle.SetThrottle(0.0f);
    PlaceExactly(state, state.position);
    if (!vehicle.GetEngineVehicle())
    {
        Log::Write("{}: not found in the engine ({}); its wheels will not be driven", logName,
                   LuaScript::GetLastError());
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    else
    {
        Log::Write("diagnostic: {} under control: {}", logName, vehicle.GetEngineVehicle()->Describe());
    }
#endif
    TakeThrottleControl("when taking control");
}

void VehiclePuppetController::StopInPlace()
{
    vehicle.StopInPlace();
    UpdateFiring(0);
}

VehiclePuppetController::DriveResult VehiclePuppetController::Drive(const VehicleSnapshot& state, double stateAge,
                                                                       const Settings& settings, double now)
{
    double age = stateAge + settings.leadSeconds;
    if (age > MaximumExtrapolationSeconds)
    {
        age = MaximumExtrapolationSeconds;  // the other game stalled: do not run away
    }
    const Vector3 target = state.position + state.linearVelocity * static_cast<float>(age);

    Vector3 currentPosition;
    Quaternion currentRotation;
    if (!vehicle.GetPosition(currentPosition) ||
        !vehicle.GetRotation(currentRotation))
    {
        return DriveResult::Failed;
    }

    const Vector3 positionError = target - currentPosition;
    const Vector3 rotationError = (state.rotation * currentRotation.Conjugate()).ToRotationVector();

    // beyond this game's physics distance the vehicle has no physics body and setting its velocity
    // does nothing: it is placed at the extrapolated position every tick, so it moves smoothly as
    // the game's own far vehicles do, until it is near enough to get its body back
    const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    const bool withoutPhysics = engineVehicle != nullptr && !engineVehicle->HasPhysicsBody();
    if (withoutPhysics != placedWithoutPhysics)
    {
        placedWithoutPhysics = withoutPhysics;
        if (settings.detailedLogs)
        {
            Log::Write("{}: {} (error {:.2f} m)", logName,
                       withoutPhysics ? "no physics body: placed every tick" : "physics body back: driven",
                       positionError.Length());
        }
    }
    if (withoutPhysics)
    {
        PlaceExactly(state, target);
    }
    else if (positionError.Length() > SnapDistance || rotationError.Length() > SnapAngle)
    {
        if (settings.detailedLogs)
        {
            ++unloggedSnaps;
            if (now >= nextSnapLogTime)
            {
                Log::Write("{}: placed exactly ({} snap(s) since the last line): error {:.2f} m, {:.2f} rad, "
                           "state {:.3f} s old, speed {:.1f} m/s", logName, unloggedSnaps, positionError.Length(),
                           rotationError.Length(), stateAge, state.linearVelocity.Length());
                unloggedSnaps = 0;
                nextSnapLogTime = now + SnapLogIntervalSeconds;
            }
        }
        PlaceExactly(state, target);
        TakeThrottleControl("after snap");
        return DriveResult::Snapped;
    }

    // guns: always under the mod's control (no AI gunners); aimed at the other vehicle's aim
    // point (so they take its angles), or straight ahead when it sends none (world vehicles),
    // firing when it fires
    if (!weaponsUnderControl)
    {
        weaponsUnderControl = vehicle.SetCustomControlWeapons(true);
    }
    Vector3 heading;
    std::optional<Vector3> aim;
    if (state.hasAimPoint)
    {
        aim = state.aimPoint;
    }
    else if (vehicle.GetDirection(heading))
    {
        aim = currentPosition + Vector3(0.0f, AimHeight, 0.0f) + heading * AimDistance;
    }
    if (aim)
    {
        vehicle.SetCustomControlWeaponsTarget(*aim);
        if (EngineVehicle* const aimingVehicle = vehicle.GetEngineVehicle())
        {
            aimingVehicle->SetAimPoint(*aim);  // the point a gun's fire order checks its barrel against
        }
    }
    UpdateFiring(settings.gunsEnabled ? state.firingWeapons : 0);
    if (settings.followSupplies)
    {
        UpdateAmmunition(state.weaponsAmmunition);
        UpdateFuel(state.fuel);
    }
    else
    {
        // host: it counts the client's fuel, and the game burns only its own player's truck's: the
        // copy burns as that truck does, while it drives (a step this long at most: a pause in its
        // driving, its player without control, burns nothing)
        constexpr double MaximumBurnStep = 0.5;
        if (EngineVehicle* const burningVehicle = vehicle.GetEngineVehicle(); burningVehicle != nullptr && lastFuelBurnTime >= 0.0)
        {
            burningVehicle->BurnFuel(static_cast<float>(std::min(now - lastFuelBurnTime, MaximumBurnStep)));
        }
        lastFuelBurnTime = now;
    }
    UpdateLights(state.headlights, state.horn);
    if (withoutPhysics)
    {
        return DriveResult::Placed;
    }

    const Vector3 correction = ClampLength(positionError * PositionCorrectionGain, MaximumCorrectionSpeed);
    if (settings.driveMode == DriveMode::Velocity)
    {
        return DriveByVelocity(state, now, positionError, rotationError, correction) ? DriveResult::Driven
                                                                                     : DriveResult::Failed;
    }

    // wheels: the same controls as the other player's truck
    SetPuppetThrottle(state.throttle, now);
    vehicle.SetSteer(state.steer);

    // engine: throttle = other player's throttle + speed controller along the puppet's heading
    Vector3 forward;
    Vector3 currentVelocity;
    if (!vehicle.GetDirection(forward) ||
        !vehicle.GetLinearVelocity(currentVelocity))
    {
        return DriveResult::Failed;
    }
    const float distanceAhead = positionError.Dot(forward);  // > 0: the puppet is behind
    const float distanceOutsideDeadZone =
        std::abs(distanceAhead) <= AlongTrackDeadZone ? 0.0f : distanceAhead - std::copysign(AlongTrackDeadZone, distanceAhead);
    const float catchUpSpeed =
        std::clamp(distanceOutsideDeadZone * AlongTrackGain, -MaximumCatchUpSpeed, MaximumCatchUpSpeed);
    const float wantedSpeed = state.linearVelocity.Dot(forward) + catchUpSpeed;
    const float currentSpeed = currentVelocity.Dot(forward);
    const bool otherTruckStanding =
        state.linearVelocity.Length() < StandingSpeed && std::abs(state.throttle) < StandingThrottle;
    const float throttle = otherTruckStanding && catchUpSpeed == 0.0f
                               ? 0.0f
                               : state.throttle + (wantedSpeed - currentSpeed) * ThrottlePerSpeedError;
    vehicle.SetThrottle(std::clamp(throttle, -1.0f, 1.0f));

    // sideways drift: correct only the sideways part of the velocity (not up/down, not forward)
    Vector3 sideways = positionError - forward * distanceAhead;
    sideways.y = 0.0f;
    const bool correctSideways = sideways.Length() > SidewaysCorrectionDistance;
    const bool correctRotation = rotationError.Length() > EngineCorrectionAngle;
    if (correctSideways)
    {
        const Vector3 currentSideways = currentVelocity - forward * currentSpeed;
        Vector3 sidewaysChange = ClampLength(sideways * SidewaysCorrectionGain, MaximumCorrectionSpeed) - currentSideways;
        sidewaysChange.y = 0.0f;
        vehicle.SetLinearVelocity(currentVelocity + sidewaysChange);
    }
    if (correctRotation)
    {
        vehicle.SetAngularVelocity(state.angularVelocity + rotationError * RotationCorrectionGain);
    }

#ifdef MULTIPLAYER_EXTENSION_DEBUG
    // every correction (rate limited), and the error once a second
    const bool logCorrection = writeDiagnostics && (correctSideways || correctRotation) && now >= nextCorrectionLogTime;
    const bool logError = writeDiagnostics && now >= nextErrorLogTime;
    if (logCorrection || logError)
    {
        if (logCorrection)
        {
            nextCorrectionLogTime = now + CorrectionLogIntervalSeconds;
        }
        if (logError)
        {
            nextErrorLogTime = now + DiagnosticIntervalSeconds;
        }
        Log::Write("diagnostic: {} {}: error {:.2f} m (ahead {:.2f}, sideways {:.2f}, height {:.2f}), "
                   "rotation error {:.1f} deg ({:.1f}, {:.1f}, {:.1f}), other truck speed {:.1f}, puppet speed {:.1f}, "
                   "state age {:.2f} s{}{}",
                   logName, logCorrection ? "CORRECTION" : "error", positionError.Length(), distanceAhead,
                   sideways.Length(), positionError.y, rotationError.Length() * RadiansToDegrees,
                   rotationError.x * RadiansToDegrees, rotationError.y * RadiansToDegrees,
                   rotationError.z * RadiansToDegrees, state.linearVelocity.Length(), currentVelocity.Length(),
                   stateAge, correctSideways ? ", sideways velocity set" : "",
                   correctRotation ? ", angular velocity set" : "");
    }
#endif
    return DriveResult::Driven;
}

// Velocity mode: the body follows the other truck (horizontal motion and heading set every
// tick), the wheels get the other player's throttle and steering.
bool VehiclePuppetController::DriveByVelocity(const VehicleSnapshot& state, double now, const Vector3& positionError,
                                                 const Vector3& rotationError, const Vector3& correction)
{
    Vector3 currentVelocity;
    Vector3 forward;
    if (!vehicle.GetLinearVelocity(currentVelocity) ||
        !vehicle.GetDirection(forward))
    {
        return false;
    }

    // wheels
    const float forwardSpeed = currentVelocity.Dot(forward);
    float throttle = state.throttle;
    const bool otherTruckBraking = state.brake > BrakingBrake;
    if (std::abs(throttle) < ParkedThrottle && std::abs(forwardSpeed) > RollingSpeed && !otherTruckBraking)
    {
        throttle = std::copysign(RollingThrottle, forwardSpeed);  // coasting: roll freely, no brake
    }
    // braking: throttle 0 lets the game brake the puppet as well (brake lights)
    SetPuppetThrottle(throttle, now);
    vehicle.SetSteer(state.steer);

    const float yawError = rotationError.y;
    const float tiltError = std::sqrt(rotationError.x * rotationError.x + rotationError.z * rotationError.z);
    const bool parked = state.linearVelocity.Length() < ParkedSpeed && std::abs(state.throttle) < ParkedThrottle &&
                        positionError.Length() < ParkedPositionError && std::abs(yawError) < ParkedYawError &&
                        tiltError < ParkedTiltError;
    if (!parked)
    {
        vehicle.SetLinearVelocity(state.linearVelocity + correction);
        vehicle.SetAngularVelocity(state.angularVelocity + rotationError * RotationCorrectionGain);
    }

#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (writeDiagnostics && now >= nextErrorLogTime)
    {
        nextErrorLogTime = now + DiagnosticIntervalSeconds;
        Log::Write("diagnostic: {}: error {:.2f} m (height {:.2f}), yaw error {:.1f} deg, "
                   "tilt error {:.1f} deg, other truck speed {:.1f}, other brake {:.2f}, puppet forward speed {:.1f}, "
                   "throttle {:.3f}, aim point {:.1f} m from the other truck, fuel here {:.2f}, its game's {:.2f}{}",
                   logName, positionError.Length(), positionError.y, yawError * RadiansToDegrees,
                   tiltError * RadiansToDegrees, state.linearVelocity.Length(), state.brake, forwardSpeed, throttle,
                   state.hasAimPoint ? (state.aimPoint - state.position).Length() : 0.0f,
                   vehicle.GetEngineVehicle() != nullptr ? vehicle.GetEngineVehicle()->GetFuel().value_or(-1.0f) : -1.0f,
                   state.fuel, parked ? ", parked" : "");
    }
#endif
    return true;
}

// Sets the puppet's throttle (after making sure the game keeps it). With MULTIPLAYER_EXTENSION_DEBUG, once a
// second also logs what the engine object holds just before (what is left of the throttle set
// the tick before) and just after setting it.
void VehiclePuppetController::SetPuppetThrottle(float throttle, [[maybe_unused]] double now)
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    const bool logNow = writeDiagnostics && vehicle.GetEngineVehicle() && now >= nextDiagnosticTime;
    std::string before;
    if (logNow)
    {
        before = vehicle.GetEngineVehicle()->Describe();
    }
#endif

    CheckThrottleControl();

    vehicle.SetThrottle(throttle);

#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (logNow)
    {
        nextDiagnosticTime = now + DiagnosticIntervalSeconds;
        const std::string after = vehicle.GetEngineVehicle()->Describe();
        float throttleFromLua = 0.0f;
        const bool luaRead = vehicle.GetThrottle(throttleFromLua);
        Vector3 velocity;
        vehicle.GetLinearVelocity(velocity);
        Log::Write("diagnostic: {}: set {:.2f} last tick | before setting: {} | after setting {:.2f}: {} | "
                   "GetThrottle {} | speed {:.1f} m/s",
                   logName, lastThrottleSet, before, throttle, after,
                   luaRead ? std::format("{:.2f}", throttleFromLua) : std::string("failed"), velocity.Length());
    }
    lastThrottleSet = throttle;
#endif
}

// Sets the puppet's move status so the engine keeps the throttle set here (see EngineVehicle::MoveStatus).
void VehiclePuppetController::TakeThrottleControl(std::string_view occasion)
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        Log::Write("{}: move status NOT set ({}): its engine object is gone; its wheels will not be driven",
                   logName, occasion);
        return;
    }
    engineVehicle->SetMoveStatus(PuppetMoveStatus);
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (writeDiagnostics)
    {
        Log::Write("diagnostic: {}: move status {} {}: written", logName,
                   static_cast<int>(PuppetMoveStatus), occasion);
    }
#endif
}

// Every tick: only reads the move status; if the game changed it, logs that and sets it again.
void VehiclePuppetController::CheckThrottleControl()
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        return;
    }
    const EngineVehicle::MoveStatus moveStatus = engineVehicle->GetMoveStatus();
    if (moveStatus == PuppetMoveStatus)
    {
        return;
    }
    ++moveStatusChangesByGame;
    Log::Write("{}: the game changed the move status to {} (time #{}), setting it back", logName,
               static_cast<int>(moveStatus), moveStatusChangesByGame);
    engineVehicle->SetMoveStatus(PuppetMoveStatus);
}

// The other vehicle's trigger, per weapon: each of the puppet's guns gets the game's fire order for
// it every frame, as the player's fire gives its own truck's guns theirs (EngineVehicle::FireGun,
// Vehicle::FireGunByPart): a held gun shoots when ready, at most once a frame, and a plain gun only
// once turned to the aim point (set in Drive); a released one stops. The shots are this game's,
// as many as its frames give, as for its own player.
void VehiclePuppetController::UpdateFiring(std::uint16_t otherVehicleFiringWeapons)
{
    if (otherVehicleFiringWeapons == 0 && firingWeapons == 0)
    {
        return;  // every gun's last order was off
    }
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        return;
    }
    const std::vector<std::string>& slots = GetWeaponSlots();
    const std::vector<EngineGun*> weapons = gunsFromShots ? vehicle.GetWeapons() : std::vector<EngineGun*>();
    for (std::size_t index = 0; index < slots.size() && index < 16; ++index)
    {
        if (!slots[index].empty() && !(index < weapons.size() && IsFiredByShots(*weapons[index])))
        {
            engineVehicle->FireGun(slots[index], (otherVehicleFiringWeapons & (1u << index)) != 0);
        }
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if ((otherVehicleFiringWeapons != 0) != (firingWeapons != 0))
    {
        Log::Write("diagnostic: {}: {} firing (guns 0x{:X} of {})", logName,
                   otherVehicleFiringWeapons != 0 ? "started" : "stopped", otherVehicleFiringWeapons, slots.size());
    }
#endif
    firingWeapons = otherVehicleFiringWeapons;
}

bool VehiclePuppetController::IsFiredByShots(const EngineGun& gun)
{
    const EngineGun* const member = gun.IsKindOf(EngineClasses::CompoundGun) ? gun.GetMember(0) : &gun;
    return member != nullptr &&
           (member->IsKindOf(EngineClasses::BulletLauncher) || member->IsKindOf(EngineClasses::RocketLauncher) ||
            member->IsKindOf(EngineClasses::PlasmaBunchLauncher) || member->IsKindOf(EngineClasses::Mortar) ||
            member->IsKindOf(EngineClasses::MinePusher));
}

const std::vector<std::string>& VehiclePuppetController::GetWeaponSlots()
{
    const std::vector<EngineGun*> weapons = vehicle.GetWeapons();
    const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (weaponSlots.size() == weapons.size() || engineVehicle == nullptr)
    {
        return weaponSlots;
    }
    weaponSlots.assign(weapons.size(), std::string());
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        const EngineObject* const part = engineVehicle->GetPart(slotName);
        for (std::size_t index = 0; part != nullptr && index < weapons.size(); ++index)
        {
            // a CompoundGun's members are weapons one by one; the slot holds the CompoundGun, which fires them all
            if (weapons[index]->GetId() == part->GetId() ||
                (part->IsKindOf(EngineClasses::CompoundGun) && weapons[index]->GetParentId() == part->GetId()))
            {
                weaponSlots[index] = slotName;
            }
        }
    }
    return weaponSlots;
}

// The puppet's guns keep the other vehicle's shells (its own shots and recharges only fill the
// time until the next snapshot). Different guns (an appearance not applied yet), or none sent
// (a client's truck the host has not counted yet): left alone.
void VehiclePuppetController::UpdateAmmunition(const std::vector<WeaponAmmunition>& weaponsAmmunition)
{
    const std::vector<EngineGun*> weapons = vehicle.GetWeapons();
    if (weapons.size() != weaponsAmmunition.size())
    {
        return;
    }
    for (std::size_t index = 0; index < weapons.size(); ++index)
    {
        weapons[index]->SetShellsInPool(weaponsAmmunition[index].shellsInPool);
        weapons[index]->SetShellsInCharge(weaponsAmmunition[index].shellsInCharge);
    }
}

// The puppet burns fuel driving like any vehicle (and slows down when it runs out), so it keeps
// the other vehicle's.
void VehiclePuppetController::UpdateFuel(float otherVehicleFuel)
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle != nullptr && otherVehicleFuel >= 0.0f)
    {
        engineVehicle->SetFuel(otherVehicleFuel);
    }
}

// Headlights and horn like the other vehicle's. The engine's own changes (its night lights for
// every vehicle that is not the player's, a script's horn) are blocked for puppets
// (PuppetListener).
void VehiclePuppetController::UpdateLights(bool otherVehicleHeadlights, bool otherVehicleHorn)
{
    EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    if (engineVehicle == nullptr)
    {
        return;
    }
    if (engineVehicle->AreHeadlightsOn() != otherVehicleHeadlights)
    {
        engineVehicle->SetHeadlights(otherVehicleHeadlights);
    }
    if (engineVehicle->IsHornSounding() != otherVehicleHorn)
    {
        engineVehicle->SetHorn(otherVehicleHorn);
    }
}

bool VehiclePuppetController::ApplyAppearance(const VehicleAppearance& appearance)
{
    const unsigned changes = vehicle.ApplyAppearance(appearance, logName) + vehicle.ApplySerializedParts(appearance, serializedParts, logName);
    if (changes > 0)
    {
        weaponsUnderControl = false;  // new guns: hand them to the mod again
        weaponSlots.clear();
        Log::Write("{}: appearance applied ({} change(s), {} part(s), skin {})", logName, changes,
                   appearance.parts.size(), appearance.skin);
    }
    return changes > 0;
}

bool VehiclePuppetController::RemovesPart(const VehicleAppearance& appearance) const
{
    VehicleAppearance current;
    return vehicle.ReadAppearance(current) &&
           std::ranges::any_of(current.parts, [&appearance](const VehicleAppearance::Part& part)
                               { return std::ranges::find(appearance.parts, part.slotName, &VehicleAppearance::Part::slotName) == appearance.parts.end(); });
}

void VehiclePuppetController::UpdateHealth(float otherVehicleHealth)
{
    const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    const std::optional<float> health = engineVehicle != nullptr ? engineVehicle->GetHealth() : std::nullopt;
    if (!health || *health <= 0.0f)
    {
        return;  // gone, or destroyed in this game
    }
    const float wanted = std::max(otherVehicleHealth, MinimumHealth);
    if (std::abs(wanted - *health) > HealthTolerance)
    {
        vehicle.SetHealth(wanted);
    }
}

void VehiclePuppetController::FollowHealth(float serverHealth, float healed)
{
    const EngineVehicle* const engineVehicle = vehicle.GetEngineVehicle();
    const std::optional<float> health = engineVehicle != nullptr ? engineVehicle->GetHealth() : std::nullopt;
    if (!health || *health <= 0.0f)
    {
        return;  // gone, or destroyed in this game
    }
    // the engine's health already has this game's own hits, less what the hidden health took
    // (ShotsManager); only a heal raises it
    const float shown = std::max(std::min(*health + healed, serverHealth), MinimumHealth);
    if (std::abs(shown - *health) > HealthTolerance)
    {
        vehicle.SetHealth(shown);
    }
}

void VehiclePuppetController::Destroy(int damageSourceObjectId, std::optional<EngineVehicle::DeathKind> deathKind)
{
    const std::string damageSource = vehicle.Destroy(damageSourceObjectId, deathKind);
    Log::Write("{}: destroyed (the original was destroyed; damage source {}; death kind {})", logName, damageSource,
               deathKind ? std::to_string(static_cast<int>(*deathKind)) : std::string("its own"));
}

// Puts the puppet exactly where (and as) the snapshot says, at the given position.
void VehiclePuppetController::PlaceExactly(const VehicleSnapshot& state, const Vector3& position) const
{
    vehicle.SetPosition(position);
    vehicle.SetRotation(state.rotation);
    vehicle.SetLinearVelocity(state.linearVelocity);
    vehicle.SetAngularVelocity(state.angularVelocity);
}
