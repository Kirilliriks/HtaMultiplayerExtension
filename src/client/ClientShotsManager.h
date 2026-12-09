// ClientShotsManager.h
//
// A client's part of the players' shots (ShotsManager): every shot of its own truck's guns
// (GunShotEvent) goes to the server (Shots, once a tick): its number, the gun, the muzzle, the
// direction with its spread, a rocket's target, and the server time of the world its game showed:
// the newest state's time plus the lead its copies are drawn with. Its own game shoots too and
// damages the target here at once, and its hits wait for the server's answer (ShotResults) that
// counts their shots. While one waits, the server's health says nothing of it and is not taken. Once
// none waits: a lower health is shown at once, what a higher one is above the copy's health is its
// hidden health (VehiclePuppetController::FollowHealth). An own hit comes off the hidden health first
// and only the rest off the copy's, where the engine lowers the health (VehicleHealthLostEvent),
// before a frame shows it. Each contact its truck starts with another vehicle (a world vehicle, another player's truck)
// goes to the server too (Ram, with the shots), which works out the ram's damage of both; this game's damage of it is
// not done (ClientMode::FilterDamage).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/ShotsManager.h"

class ClientShotsManager final : public ShotsManager
{
public:
    explicit ClientShotsManager(ClientSession& session) : ShotsManager(session), clientSession(session) {}

    // The server's vehicle died there, its copy is destroyed here: its shots' bookkeeping goes, so the destroy's loss
    // of health is taken for none of them.
    void ForgetVehicle(int serverObjectId);
    // The most a world vehicle's copy may show: the newer of the snapshot's health (read at serverStateTime) and the
    // server's last answer, by the server's own clock (ms, as both are sent: placed on this clock, a later packet's
    // time can come out before an earlier one's); no limit while an own hit waits for the server's answer, whose
    // health does not have it yet.
    float AdjustWorldHealth(int serverObjectId, float health, std::uint32_t serverStateTime);
    // The server's count of this truck's shells has every shot of this level's here: none fired since the level's
    // start (the server counts from it too), or its report's last shot (PlayerHealth) is the latest. Its numbers keep
    // rising over levels, so a number from before never comes again.
    bool AreOwnShotsCounted(std::uint32_t reportedLastShot) const
    {
        return lastShot == levelFirstShot || reportedLastShot >= lastShot;
    }
    // The own truck's last shot's number (the server's count of shells names the last it has).
    std::uint32_t GetLastShot() const { return lastShot; }

    void ForgetAll() override;

private:
    struct Prediction
    {
        std::uint32_t shot = 0;   // the last shot before the hit
        float damage = 0.0f;
        double time = 0.0;
    };
    struct ServerHealth
    {
        float health = 0.0f;         // the newest the server told, by a state or an answer
        std::uint32_t serverTime = 0;  // the server's clock (ms), as sent
        float answered = -1.0f;      // detailed logs: the last answer's (-1: none yet)
        float hidden = 0.0f;         // what is left of the hidden health while own hits wait
    };

    void StartRole() override;
    void UpdateRole() override;
    void OnOwnGunShot(const GunShotEvent& event) override;
    int FindOwnHitTarget(const VehicleDamagedEvent& event) const override;
    int ToServerObjectId(int objectId) const override;
    void OnOwnHitHealthLost(int serverObjectId, std::uint32_t shot, float damage, VehicleHealthLostEvent& event) override;
    std::pair<std::string, float> DescribeServerHealth(int serverObjectId) const override;
    void TakeResults(const NetworkProtocol::ShotResultsPacket& results);
    void OnVehicleContact(const VehicleContactEvent& event);

    ClientSession& clientSession;
    std::vector<NetworkProtocol::Shot> queued;
    std::vector<NetworkProtocol::Ram> queuedRams;
    std::map<int, double> contacts;  // per vehicle (this game's id): the own truck's last contact with it
    std::map<int, std::deque<Prediction>> predictions;  // by the server's vehicle id
    std::map<int, ServerHealth> serverHealths;              // by the server's vehicle id
};
