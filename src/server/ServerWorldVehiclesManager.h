// ServerWorldVehiclesManager.h
//
// The server's world vehicles (WorldVehiclesManager): its game runs them as usual, and it sends each one's spawn
// (reliable, with its look; to a client that comes into the level, every one) and then its states (unreliable, 10 a
// second) to the clients, with its guns' aims, its appearance as it changes, its death and its removal.

#pragma once

#include "multiplayer/WorldVehiclesManager.h"
#include "server/ServerSession.h"

#include <functional>
#include <map>
#include <string>
#include <vector>

class ServerWorldVehiclesManager final : public WorldVehiclesManager
{
public:
    explicit ServerWorldVehiclesManager(ServerSession& session) : WorldVehiclesManager(session), serverSession(session) {}

    // Whether a wreck at that place stays past the game's wreck lifetime (a player's truck near it); none: the game's
    // lifetime alone ([server] debris-removal)
    void SetWreckKeepFunction(std::function<bool(const Vector3& place)> keep) { wreckKeep = std::move(keep); }
    // The world vehicles it sends (object ids).
    std::vector<int> GetServerVehicleIds() const;
    // A client started getting the world: it gets every world vehicle at once (the session gives it their spawns,
    // their states come with the next send, the appearances not known yet are read soon).
    void OnClientJoined();

    std::size_t GetCount() const override { return serverVehicles.size(); }
    void NoteBelong(int objectId, int belong) override;
    std::set<int> GetBelongs() const override;
    void ForgetAll() override;

private:
    struct ServerVehicle
    {
        WrappedWorldVehicle vehicle;
        std::string objectName;
        int belong = 0;
        bool sent = false;          // its spawn went to the clients (WorldVehicleSpawn), then its states
        bool appearanceDue = true;  // read and sent soon (it appeared, or its appearance changed)
        bool hasAppearance = false;
        VehicleAppearance appearance;  // the last one read
        VehicleTeam team;              // read when it appeared and when its parent changed (WorldVehiclesListener)
        bool deathSent = false;        // its death went to the clients (WorldVehicleDestroyed)
        bool notReadyLogged = false;   // the log said it cannot be sent yet
        bool unsendableLogged = false;  // the log said what of its state a receiving game would refuse (detailed-logs)
    };
    // a gun's last aim (WorldVehiclesListener)
    struct GunTarget
    {
        Vector3 point;
        double time = 0.0;
    };

    void UpdateRole(const WorldVehiclesListener::Events& events, const std::set<int>& changedAppearances,
                    const VehiclesManager& players, double now) override;
    // only once its spawn went (the next send after its creation): a hit or death naming it before would reach the
    // players before the vehicle does
    bool IsSentVehicle(int objectId) const override
    {
        const auto serverVehicle = serverVehicles.find(objectId);
        return serverVehicle != serverVehicles.end() && serverVehicle->second.sent;
    }
    int FindWorldObjectId(int serverObjectId) const override { return serverVehicles.contains(serverObjectId) ? serverObjectId : -1; }
    void SendAppearances(const std::set<int>& changedAppearances);
    void ReadAimPoint(const EngineVehicle& engineVehicle, VehicleSnapshot& snapshot) const;

    ServerSession& serverSession;
    std::map<int, ServerVehicle> serverVehicles;  // by object id
    std::map<int, GunTarget> gunTargets;      // by the gun's object id
    double nextSendTime = 0.0;
    std::function<bool(const Vector3& place)> wreckKeep;
};
