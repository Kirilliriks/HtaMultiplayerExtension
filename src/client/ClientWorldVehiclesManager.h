// ClientWorldVehiclesManager.h
//
// A client's world vehicles (WorldVehiclesManager): it only shows the server's. For every vehicle of the server spawned
// there it keeps a copy (a puppet, WrappedWorldVehicle::ObtainPuppet) - its own vehicle of the same name taken over, or
// a new one in the server vehicle's team (same name and prototype) - driven towards the server's state. Vehicles its
// own game creates that the server does not have are removed after a short grace time, so its world is the server's.

#pragma once

#include "client/ClientSession.h"
#include "client/objects/PhysicsPuppetController.h"
#include "multiplayer/WorldVehiclesManager.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

class ClientWorldVehiclesManager final : public WorldVehiclesManager
{
public:
    explicit ClientWorldVehiclesManager(ClientSession& session) : WorldVehiclesManager(session), clientSession(session) {}

    // Vehicles (object names) this game's run of a server's scene script is about to create (SceneManager): no copy
    // is created for them meanwhile - the script's own vehicle is taken over once it exists, so the script and the
    // copy are the same object.
    void SetAwaitedScriptVehiclesFunction(std::function<std::set<std::string>()> awaited)
    {
        awaitedScriptVehiclesFunction = std::move(awaited);
    }
    // What a copy's health shows of the server's (the server's vehicle id, its health in the snapshot, the
    // snapshot's time on this clock): ClientShotsManager::AdjustWorldHealth
    using AdjustHealthFunction = std::function<float(int serverObjectId, float health, std::uint32_t serverStateTime)>;
    void SetHealthAdjustment(AdjustHealthFunction adjust) { adjustHealth = std::move(adjust); }
    // Told with this game's vehicle when a copy dies as the server's did (destroyed) and when a copy is dropped (gone:
    // removed, or left to the game)
    using CopyFunction = std::function<void(int objectId)>;
    void SetCopyFunctions(CopyFunction destroyed, CopyFunction gone)
    {
        copyDestroyed = std::move(destroyed);
        copyGone = std::move(gone);
    }
    // Told with the server's vehicle id just before its copy is destroyed
    void SetCopyDyingFunction(std::function<void(int serverObjectId)> dying) { copyDying = std::move(dying); }
    // Whether the server's part losses still wait for that copy's death (DebrisManager::HoldsLosses): this game
    // carries out the server's removal of a destroyed copy once they are on it, at most DyingRemovalSeconds later
    // (a death that removed the server's vehicle removes the copy so without waiting for the removal's news)
    void SetLossesWaitFunction(std::function<bool(int objectId)> waits) { lossesWait = std::move(waits); }

    std::size_t GetCount() const override { return copies.size(); }
    int FindServerObjectId(int copyObjectId) const override;
    std::set<int> GetBelongs() const override;
    void ForgetAll() override;

private:
    struct Copy
    {
        WrappedWorldVehicle vehicle;
        int failedUpdates = 0;
        unsigned appliedAppearanceVersion = 0;
        bool destroyed = false;  // the server's vehicle was destroyed: this is its wreck
        bool adopted = false;    // this game's own vehicle taken over (not created by the mod)
        std::int32_t teamId = -1;  // the host's team of the copy team it was put into (-1: adopted, or its own team)
        std::string objectName;  // the server vehicle's
        bool silent = false;     // stopped in place: its last state was read too long ago
        // destroyed: its wreck where the server's is (the server's states go on until it removes it)
        std::optional<PhysicsPuppetController> wreck;
        double wreckStateTime = -1.0;  // of the last state given to the wreck
        // the server's own health of its last state and when the server read it (ms, its clock): a rise between two
        // of its states is a repair, a script's or an admin's (damage only lowers it)
        float serverHealth = -1.0f;
        std::uint32_t serverStateTime = 0;
        // the appearance version that lacks a part this copy has, and since when
        unsigned removalVersion = 0;
        double removalTime = 0.0;

        VehiclePuppetController& GetController() const { return *vehicle.GetPuppetController(); }
    };
    // This game's team of the server's name for copies - found here (the client's own scripts made it too) or created
    // for them, then removed with its last copy.
    struct CopyTeam
    {
        WrappedTeam team;
        std::string name;
        bool createdHere = false;
        std::set<std::int32_t> members;  // the server's object ids of the copies put into it
    };

    void UpdateRole(const WorldVehiclesListener::Events& events, const std::set<int>& changedAppearances,
                    const VehiclesManager& players, double now) override;
    int FindWorldObjectId(int serverObjectId) const override;
    // a server's script run here gets the copy instead of creating the vehicle again
    void ShareCopiesWithScripts() const;
    void RemoveClientOnlyVehicles(double now);
    // a destroyed copy is where the server's wreck is (its states until the server removes it)
    static void FollowWreck(Copy& copy, const RemoteWorldVehicle& remote, double now);
    void DestroyCopy(std::int32_t serverObjectId, Copy& copy, const WorldVehicleSnapshot& snapshot,
                     const VehiclesManager& players, double now);
    void RemoveCopy(std::int32_t serverObjectId, std::string_view reason);
    void ForgetCopy(std::map<std::int32_t, Copy>::iterator copy, std::string_view reason);
    void EraseCopy(std::map<std::int32_t, Copy>::iterator copy, std::string_view outcome, std::string_view reason);
    WrappedTeam ObtainCopyTeam(const WorldVehicleSnapshot& snapshot);
    // The copy left the team (or never joined it): a team created here goes with its last copy.
    void ReleaseCopyTeam(std::int32_t serverTeamId, std::int32_t serverObjectId);

    ClientSession& clientSession;
    std::map<std::int32_t, Copy> copies;           // by the server's object id
    std::map<int, double> clientOnlyVehicles;      // this game's own world vehicles: id -> when seen
    std::set<int> copyObjectIds;                   // local ids of the copies
    std::map<std::int32_t, CopyTeam> copyTeams;    // by the host's team object id
    std::function<std::set<std::string>()> awaitedScriptVehiclesFunction;
    std::set<std::string> awaitedScriptVehicles;  // read at each update
    AdjustHealthFunction adjustHealth;
    CopyFunction copyDestroyed;
    CopyFunction copyGone;
    std::function<void(int serverObjectId)> copyDying;
    std::function<bool(int objectId)> lossesWait;
    std::map<std::int32_t, double> dyingRemovals;  // server ids whose destroyed copy waits for its losses -> since
    std::map<std::int32_t, double> deletedHere;    // server ids whose copy this game deleted -> when
    double connectedSince = -1.0;
};
