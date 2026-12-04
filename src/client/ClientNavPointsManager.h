// ClientNavPointsManager.h
//
// A client's nav points (NavPointsManager): its player's change goes to the server, another member's change from
// the server is made on its map.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/NavPointsManager.h"

class ClientNavPointsManager final : public NavPointsManager
{
public:
    explicit ClientNavPointsManager(ClientSession& session) : NavPointsManager(session), clientSession(session) {}

private:
    void OnOwnChange(const NetworkProtocol::NavPointPacket& navPoint) override;
    void Take(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint) override;

    ClientSession& clientSession;
};
