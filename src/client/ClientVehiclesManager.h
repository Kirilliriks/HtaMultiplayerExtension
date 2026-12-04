// ClientVehiclesManager.h
//
// A client's puppets of the other players' trucks (VehiclesManager): they show the appearance the server sends of
// each, and the health their players' states tell; the server decides what happens to them.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/VehiclesManager.h"

class ClientVehiclesManager final : public VehiclesManager
{
public:
    explicit ClientVehiclesManager(ClientSession& session) : VehiclesManager(session) {}

private:
    void UpdatePuppet(PlayerId playerId, Puppet& puppet, const RemotePlayer& player, double now) override;
    PlayerId GetLeadPlayer([[maybe_unused]] PlayerId playerId) const override { return session.GetLocalPlayerId(); }
    void OnPuppetGone(PlayerId playerId) override { appliedAppearanceVersions.erase(playerId); }

    std::map<PlayerId, unsigned> appliedAppearanceVersions;  // the server's appearance applied to each puppet
};
