// ClientPartDamageManager.h
//
// A client's part damage (PartDamageManager): its copy of the vehicle repeats each server hit with the game's own hit
// (the bullet holes, a group's change with its sparks, sound and flying pieces, a broken group's fire), not the ones of
// its own truck on other vehicles (they ran here already), then takes the values (Apply): the part's health and the
// groups' health and states. Its own shots damage their target here at once (the server's damage of them comes a moment
// later), so a value above its own is taken only after a repair on the server (ScenePartDamage::repaired). Damage of a
// vehicle not here yet (a late joiner's copies are made after the spawn's scene events) waits for the next vehicle
// that appears or gets a part, up to a minute; its hits wait without their damage (the values have it): the bullet
// holes and the broken groups' fire, as a saved game loads them. Its own shot wheels stay whole; the server's are
// broken here through the game's own break.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/PartDamageManager.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>

class ClientPartDamageManager final : public PartDamageManager
{
public:
    explicit ClientPartDamageManager(ClientSession& session) : PartDamageManager(session) {}

    // A scene event of the server's part damage (VehicleDamages) or hits (VehicleHits).
    void Apply(const SceneEvents::VehicleDamages& sceneEvent);
    void Apply(const SceneEvents::VehicleHits& sceneEvent);

    void ForgetAll() override;

private:
    // A server's vehicle damage that waits for its vehicle here (damage.vehicle: the vehicle), and its hits without
    // their damage.
    struct Pending
    {
        SceneVehicleDamage damage;
        std::vector<ScenePartHit> hits;
        double receivedTime = 0.0;
    };
    using VehicleKey = std::pair<std::uint8_t, std::int32_t>;  // SharedVehicleReference's kind, id

    void UpdateRole() override;
    void UpdateClient();
    void ApplyHits(const SceneVehicleHits& vehicleHits);
    // The server says something hit a vehicle: this game should have what did it (a hit kept for a late joiner names
    // no source).
    void ReportMissingSources(const SceneVehicleHits& vehicleHits);
    static void AddWaitingHits(Pending& waiting, const std::vector<ScenePartHit>& hits);
    // The parts' damage, then the hits; false: the vehicle is not here
    bool ApplyVehicle(const SharedVehicleReference& reference, const std::vector<ScenePartDamage>& parts,
                      const std::vector<ScenePartHit>& hits, std::uint32_t brokenWheels = 0);
    void ApplyPart(EngineVehicle& vehicle, int vehicleId, const ScenePartDamage& part);
    void ReplayHit(EngineVehicle& vehicle, int vehicleId, const ScenePartHit& hit);

    SharedVehicleReference ownTruck;  // the own truck as the server names it
    std::map<VehicleKey, Pending> pending;
    std::set<std::pair<int, std::string>> loggedMismatches;  // (vehicle, slot) logged once
    std::set<std::pair<int, std::string>> loggedReplayFailures;  // (vehicle, slot) logged once
};
