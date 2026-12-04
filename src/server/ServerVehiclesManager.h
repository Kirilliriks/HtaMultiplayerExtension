// ServerVehiclesManager.h
//
// The server's puppets of its players' trucks (VehiclesManager). They can be hurt, burn fuel and fire shells of
// their own: their health, fuel and shells are the players' (session SetPlayerHealth). The server decides a
// client's whole truck (the client reports none of it): a new puppet (a joined, respawned or traded truck) is made as
// its record of that truck (its spawn's, a checked truck trade's); after that its parts change only by what the
// server checks (the inventory window, chests, town deals), which then share the puppet's (SharePuppetAppearance). A
// puppet that dies (or loses its chassis) is how a client's truck gets destroyed (TakeDestroyedPlayers).

#pragma once

#include "multiplayer/VehiclesManager.h"
#include "objects/EngineTown.h"
#include "objects/EngineTradeWindow.h"
#include "server/ServerSession.h"

#include <string>

class ServerVehiclesManager final : public VehiclesManager
{
public:
    explicit ServerVehiclesManager(ServerSession& session) : VehiclesManager(session), serverSession(session) {}

    // The latest of the player's shots the server fired (its health report carries it with the shells).
    void SetLastShotFunction(std::function<std::uint32_t(PlayerId playerId)> function) { lastShotFunction = std::move(function); }

    // A client's truck destroyed in this game since the last call: its puppet died or lost its chassis, or the
    // client's own State has no health left (its truck died there first).
    struct DestroyedPuppet
    {
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
        int damageSourceObjectId = -1;  // what damaged the puppet last (-1: unknown)
        EngineVehicle::DeathKind deathKind = EngineVehicle::DeathKind::Removed;  // the puppet's
    };
    std::vector<DestroyedPuppet> TakeDestroyedPlayers();

    // Its workshop gave the puppet this much health for the client's repair (a TownDeal): that much of the healing
    // the client reports is counted as given, not added again. Healing it did not pay for is not added either (the
    // server decides); left UnpaidHealingSeconds, it counts as given, so the client's truck takes the puppet's health
    // again. False without a puppet.
    bool ApproveHealing(PlayerId playerId, float health);
    static constexpr double UnpaidHealingSeconds = 5.0;

    // The players who do not control their trucks now (PlayerControls): their states are not taken - their puppets
    // stop at once where they are, not driven and not firing, until they do again.
    void SetPlayersWithoutControl(std::set<PlayerId> players);
    // The players whose trucks are ghosts after a gate (PlayerControls Ghost): their puppets' guns do not fire,
    // whatever their states say.
    void SetPlayersWithoutGuns(std::set<PlayerId> players) { playersWithoutGuns = std::move(players); }

    // The player's truck traded for the town's truck for sale (a checked truck deal) by the game's own deal with the
    // exchange window's stand-in (EngineTradeWindow::Deal: the puppet's team takes the truck as the Player takes the
    // player's): that truck becomes the player's puppet, the old one goes to the town with what it carries, the trunk
    // items the window listed at its opening first. The caller records the new truck (session.SetPlayerTruck). False
    // when there is no puppet or the game's deal did not do it (the puppet is then as it was).
    bool ExchangeTruck(PlayerId playerId, EngineTown& town, const EngineVehicle& truck, const EngineTradeWindow& window);
    // The puppet's slots and skin changed by the server (a checked request): the others see them, its guns and
    // gadgets as they are (ReadPuppetAppearance).
    static void SharePuppetAppearance(ServerSession& session, PlayerId playerId, const WrappedPlayerVehicle& puppet);
    // The puppet's appearance with each gun's and gadget's own save (its affixes): the other games build their
    // copy's of it. False when the puppet cannot be read.
    static bool ReadPuppetAppearance(const WrappedPlayerVehicle& puppet, VehicleAppearance& appearance);

private:
    // a puppet's record of the player's truck
    struct PuppetState
    {
        bool appearanceTaken = false;   // the server's record of this truck applied
        bool healthStarted = false;     // set from the client's once
        float appliedHealing = 0.0f;    // the client's healing counted so far
        float healingAllowance = 0.0f;  // given by its workshop (ApproveHealing), not counted yet
        double unpaidHealingSince = -1.0;  // the client's healing waits for its payment since then
        // its record of the truck's fuel and shells (the co-op save's) put on it; until then nothing is sent of it
        // (its health neither)
        bool suppliesTaken = false;
        int suppliesTries = 0;
    };

    void BeforeSynchronize() override;
    bool FollowsSupplies() const override { return false; }  // the puppets count a client's fuel and shells
    bool IsDestroyedHere(PlayerId playerId, const Puppet& puppet, const RemotePlayer& player) override;
    std::string TakeSerializedTruck(PlayerId playerId) override { return serverSession.TakeSerializedTruck(playerId); }
    // so this game's damage to it shows (and is sent)
    void OnPuppetSpawned(WrappedPlayerVehicle& vehicle) override { vehicle.SetImmortalMode(false); }
    void UpdatePuppet(PlayerId playerId, Puppet& puppet, const RemotePlayer& player, double now) override;
    bool IsHeld(PlayerId playerId, Puppet& puppet) override;
    PlayerId GetLeadPlayer(PlayerId playerId) const override { return playerId; }
    bool AreGunsOff(PlayerId playerId) const override { return playersWithoutGuns.contains(playerId); }
    void OnPuppetGone(PlayerId playerId) override { states.erase(playerId); }
    void OnForgetAll() override { stoppedPuppets.clear(); }

    void UpdateClientHealth(PlayerId playerId, Puppet& puppet, PuppetState& state, const RemotePlayer& player,
                            double now);
    void TakeNewTruckAppearance(PlayerId playerId, Puppet& puppet, PuppetState& state, const RemotePlayer& player);
    void TakeSupplies(PlayerId playerId, Puppet& puppet, PuppetState& state);
    bool IsClientTruckDestroyed(PlayerId playerId, const Puppet& puppet, const RemotePlayer& player);

    ServerSession& serverSession;
    std::function<std::uint32_t(PlayerId)> lastShotFunction;
    std::map<PlayerId, PuppetState> states;
    std::set<PlayerId> playersWithoutControl;  // SetPlayersWithoutControl
    std::set<PlayerId> playersWithoutGuns;     // SetPlayersWithoutGuns
    std::set<PlayerId> stoppedPuppets;         // ... whose puppets were stopped
    std::set<PlayerId> resumedPuppets;         // ... that control their trucks again (taken back next)
    std::vector<DestroyedPuppet> destroyedPuppets;  // not taken yet
};
