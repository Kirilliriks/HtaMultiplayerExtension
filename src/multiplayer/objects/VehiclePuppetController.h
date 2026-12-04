// VehiclePuppetController.h
//
// What makes a vehicle a puppet (WrappedVehicle::MakePuppet): the vehicle copies a vehicle of
// another game instead of following this game's logic. It gets that vehicle's throttle and
// steering (so its wheels turn and steer) and its velocity is nudged towards where the other
// vehicle is, extrapolated from the last snapshot. Only when it drifts too far, or turns over,
// is it placed exactly; and every tick while it has no physics body (beyond this game's physics
// distance its velocity cannot be set). Its guns point along the other vehicle's aim, and every frame each gets the
// game's fire order (the player's fire of one gun) for the trigger the other vehicle holds on it.
//
// Puppets: another player's truck (WrappedPlayerVehicle::SpawnPuppet) and, on a client, a world
// vehicle the host owns (WrappedWorldVehicle::ObtainPuppet).

#pragma once

#include "configuration/MultiplayerExtensionConfiguration.h"
#include "multiplayer/objects/PuppetController.h"
#include "multiplayer/objects/WrappedVehicle.h"

#include <cstdint>
#include <map>
#include <string>
#include <string_view>
#include <vector>

class VehiclePuppetController : public PuppetController
{
public:
    using DriveMode = MultiplayerExtensionConfiguration::PuppetDriveMode;

    struct Settings
    {
        DriveMode driveMode = DriveMode::Velocity;
        bool gunsEnabled = true;
        // takes the other vehicle's fuel and shells; false: counts its own (the host's puppet of a
        // client's truck: the host decides them, the client's word is not taken)
        bool followSupplies = true;
        // detailed-logs: a line for each change between driven and placed, and for the snaps (at
        // most one a second per vehicle, with their count)
        bool detailedLogs = false;
        // how far ahead of the snapshot the vehicle is drawn (Session::GetStateLeadSeconds)
        double leadSeconds = 0.0;
    };

    enum class DriveResult
    {
        Driven,   // moved towards the snapshot
        Snapped,  // too far off: placed exactly
        Placed,   // no physics body: placed at the extrapolated position
        Failed,   // the vehicle could not be read (e.g. the game deleted it)
    };

    static constexpr float MinimumHealth = 1.0f;
    static constexpr float HealthTolerance = 0.01f;  // a smaller difference is not set

    // vehicle: its own view of the puppet's game object. writeDiagnostics: the once-a-second
    // driving diagnostics of MULTIPLAYER_EXTENSION_DEBUG (off for the many world vehicles).
    VehiclePuppetController(WrappedVehicle vehicle, std::string prototypeName, std::string logName, bool writeDiagnostics);

    // Puts the vehicle under the mod's control (no AI, throttle kept) at the snapshot.
    void TakeControl(const VehicleSnapshot& state);

    // Gives back what TakeControl set up outside the vehicle - driving orders dropped, its team
    // kept from thinking - without touching the vehicle (it may be deleted already: a deleted
    // object's Lua methods make the game assert). WrappedVehicle::Remove does it first.
    void Release() override;

    // The other vehicle's states are not taken for a while (its player does not control it): it
    // stops at once where it is, and stops firing.
    void StopInPlace();

    // One tick: drives the puppet towards the snapshot, which is stateAge seconds old.
    DriveResult Drive(const VehicleSnapshot& state, double stateAge, const Settings& settings, double now);

    // Rebuilds it like the other vehicle: skin, body parts, guns; a gun or gadget that comes with
    // its own save (a player's truck as the host shares it) is built of that save once, so it has
    // the affixes of the other game's. True when something changed.
    bool ApplyAppearance(const VehicleAppearance& appearance);
    // The vehicle has a part in a slot that this appearance leaves empty.
    bool RemovesPart(const VehicleAppearance& appearance) const;

    // Takes the health the other vehicle's game decides (the host's: it decides every vehicle's
    // health, a client cannot destroy one), at once, higher or lower.
    // It is never set below MinimumHealth: a vehicle brought to 0 through the "hp" modifier dies
    // without a damage source, and the game's death handling then fails an assertion ("param is
    // ID but an object type is expected").
    void UpdateHealth(float otherVehicleHealth);
    // A world vehicle's copy on a client: serverHealth the host's health, no limit while this game's
    // hits wait for the host's answer (ShotsManager::AdjustWorldHealth). A lower one is shown at once; a higher one
    // is not: the copy's health never rises, the difference is its hidden health, which this game's
    // next hits come off first (ShotsManager::OnVehicleHealthLost). healed: how much the host's own
    // health rose since its last state (a repair, a script's or an admin's health), the only rise
    // shown. Never below MinimumHealth (as UpdateHealth).
    void FollowHealth(float serverHealth, float healed);
    // host: a gun of a client's puppet whose shots the host fires (IsFiredByShots) fires only the
    // client's shots (ShotsManager: each as the client's game fired it), not its trigger; set every tick
    static void SetGunsFromShots(bool fromShots) { gunsFromShots = fromShots; }
    // a ray gun (BulletLauncher) or a launcher whose shell flies (rockets, plasma, mortars, mines), or
    // a CompoundGun of them: the guns whose shots ShotsManager carries
    static bool IsFiredByShots(const EngineGun& gun);

    // The other vehicle was destroyed: this one is destroyed too (WrappedVehicle::Destroy), so it
    // explodes and leaves its wreck like the original. damageSourceObjectId: this game's copy of
    // what destroyed the original (-1: unknown); deathKind: how the original's death ended it.
    void Destroy(int damageSourceObjectId, std::optional<EngineVehicle::DeathKind> deathKind = std::nullopt);

    // The prototype of the vehicle it copies (the puppet may be a fallback one if that is unknown here).
    const std::string& GetRequestedPrototypeName() const { return prototypeName; }

private:
    bool DriveByVelocity(const VehicleSnapshot& state, double now, const Vector3& positionError,
                         const Vector3& rotationError, const Vector3& correction);
    void SetPuppetThrottle(float throttle, double now);
    void TakeThrottleControl(std::string_view occasion);
    void CheckThrottleControl();
    void UpdateFiring(std::uint16_t otherVehicleFiringWeapons);
    // The slot of each weapon (WrappedVehicle::GetWeapons order), read again after a new appearance.
    const std::vector<std::string>& GetWeaponSlots();
    static inline bool gunsFromShots = false;
    void UpdateAmmunition(const std::vector<WeaponAmmunition>& weaponsAmmunition);
    void UpdateFuel(float otherVehicleFuel);
    void UpdateLights(bool otherVehicleHeadlights, bool otherVehicleHorn);
    void PlaceExactly(const VehicleSnapshot& state, const Vector3& position) const;

    WrappedVehicle vehicle;
    std::string prototypeName;
    std::map<std::string, std::vector<std::uint8_t>> serializedParts;  // by slot: what its part was built of
    [[maybe_unused]] bool writeDiagnostics = true;  // MULTIPLAYER_EXTENSION_DEBUG only
    bool weaponsUnderControl = false;
    int ignoredObjectId = -1;      // its driving orders dropped (PuppetListener)
    int ignoredTeamObjectId = -1;  // its team, kept from thinking (PuppetListener)
    std::uint16_t firingWeapons = 0;  // the fire orders given last frame
    std::vector<std::string> weaponSlots;  // by weapon; empty: to be read
    double lastFuelBurnTime = -1.0;  // host: the copy's fuel burnt up to then
    unsigned moveStatusChangesByGame = 0;
    bool placedWithoutPhysics = false;  // the last tick placed it (no physics body)
    unsigned unloggedSnaps = 0;         // detailed logs: snaps since the last snap line
    double nextSnapLogTime = 0.0;

#ifdef MULTIPLAYER_EXTENSION_DEBUG
    float lastThrottleSet = 0.0f;
    double nextDiagnosticTime = 0.0;
    double nextCorrectionLogTime = 0.0;
    double nextErrorLogTime = 0.0;
#endif
};
