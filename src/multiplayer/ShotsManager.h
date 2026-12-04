// ShotsManager.h
//
// The shots of the players' trucks are the server's to count, as their game fired them: the ray
// guns' (BulletLaunchers: machine guns, cannons; their bullet is a ray whose hit is found at once)
// and the launchers' whose shell flies (rockets, plasma, mortars, mines: the hit is where the
// flying shell meets something). A client's game sends every shot of its own truck's guns
// (ClientShotsManager); the server fires each from the puppet's gun (ServerShotsManager).
// The ThunderboltLauncher (no muzzle, it strikes the targets its gun picks) and the world vehicles'
// own shots are not handled here.
//
// Both games follow the hits of the players' shots on the world vehicles as the engine takes them
// (VehicleDamagedEvent: the hit decided, its health loss queued; VehicleHealthLostEvent: the loss, before a
// frame shows it) and, with the detailed logs, how each hit came off the armor, in the same form in the
// server's log and a client's.

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"
#include "multiplayer/Session.h"

#include <cstdint>
#include <deque>
#include <map>
#include <string>
#include <utility>
#include <vector>

class EngineVehicle;
class VehiclesManager;
class WorldVehiclesManager;

class ShotsManager : public EngineListener
{
public:
    explicit ShotsManager(Session& session) : session(session) {}
    virtual ~ShotsManager() = default;

    // False when the shots cannot be followed (GunShotEvent not available): every game shoots for
    // itself then.
    bool Start(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players);
    // Once a tick.
    void Update(double now);
    // A level is being loaded, or another session starts.
    virtual void ForgetAll();
    // detailed logs: each server answer against this game's damage of the same shots
    void SetDetailedLogs(bool on) { detailedLogs = on; }

protected:
    static constexpr float RayLength = 2000.0f;  // no ray gun reaches further
    static constexpr float RayReach = 30.0f;     // a vehicle this near the ray may be hit (its size and its motion)

    // this game's hits on a world vehicle whose health loss the engine has not done yet, in order:
    // an own hit waits for the server's answer from here on too
    struct QueuedHit
    {
        std::uint32_t shot = 0;  // the last shot before it
        float amount = 0.0f;
        std::string slot;
        double time = 0.0;
    };

    // Start's part of the role, once the listeners are registered.
    virtual void StartRole() {}
    // Update's part while the session runs.
    virtual void UpdateRole() = 0;
    // The puppets' guns fire only the shots their players' games send (the server's: it fires them itself).
    virtual bool FiresFromShots() const { return false; }
    // This game's own gun's shot (GunShotEvent).
    virtual void OnOwnGunShot([[maybe_unused]] const GunShotEvent& event) {}
    // The world vehicle (its server's id) a player's hit counts for in this game's bookkeeping (the server: any
    // player's puppet's, a client: its own truck's); -1: none.
    virtual int FindOwnHitTarget(const VehicleDamagedEvent& event) const = 0;
    // The server's id of this game's vehicle.
    virtual int ToServerObjectId(int objectId) const { return objectId; }
    // An own hit's health loss as the engine does it (a client: its hidden health takes it first).
    virtual void OnOwnHitHealthLost([[maybe_unused]] int serverObjectId, [[maybe_unused]] std::uint32_t shot,
                                    [[maybe_unused]] float damage, [[maybe_unused]] VehicleHealthLostEvent& event)
    {
    }
    // detailed logs: the server's last health of the vehicle and its hidden health here, as this game knows them
    virtual std::pair<std::string, float> DescribeServerHealth([[maybe_unused]] int serverObjectId) const
    {
        return {"?", 0.0f};
    }

    // detailed logs: the vehicles near a shot's ray: "id (x, y, z) off N m", for a line of each
    // game that compares where the target was in each
    using NearVehicle = std::pair<int, Vector3>;  // its id every game knows, its position
    static std::string DescribeNear(const std::vector<NearVehicle>& vehicles, const Vector3& muzzle, const Vector3& direction);

    Session& session;
    const WorldVehiclesManager* worldVehicles = nullptr;
    const VehiclesManager* players = nullptr;
    bool started = false;
    double now = 0.0;
    std::uint32_t tick = 0;
    std::uint32_t lastShot = 0;  // a client: its own truck's last shot's number
    std::uint32_t levelFirstShot = 0;  // ... at this level's start (ForgetAll)
    bool detailedLogs = false;
    std::map<int, std::deque<QueuedHit>> queuedHits;       // by the server's vehicle id
    std::map<int, std::deque<std::uint32_t>> firedByGun;  // the server, detailed logs: the shots not resolved yet

private:
    struct ArmorHit
    {
        int objectId = -1;  // the hit in progress; -1: none
        float amount = 0.0f;
        std::string slot;  // the part hit
    };

    void OnGunShot(const GunShotEvent& event) { OnOwnGunShot(event); }
    EventResult OnVehicleDamage(const VehicleDamageEvent& event);
    void OnVehicleDamaged(const VehicleDamagedEvent& event);
    EventResult OnVehicleHealthLost(VehicleHealthLostEvent& event);
    // detailed logs: a hit of a player's shot on a world vehicle as this game took it, in the same
    // form in the server's log and a client's: compared, they tell whether the armor is the same
    void LogArmor(const QueuedHit& hit, int serverObjectId, const EngineVehicle& vehicle, float damage, float health) const;
    void OnVehiclePartHealthChanged(const VehiclePartHealthChangedEvent& event);
    void OnGunShotResolved(const GunShotResolvedEvent& event);

    ArmorHit armorHit;
};
