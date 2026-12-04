// ClientTownPricesManager.h
//
// A client's town prices (TownPricesManager): the prices its game kept as its player left a town go to the server,
// the towns' prices the server sends are kept for its map.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/TownPricesManager.h"

class ClientTownPricesManager final : public TownPricesManager
{
public:
    explicit ClientTownPricesManager(ClientSession& session) : TownPricesManager(session), clientSession(session) {}

private:
    void OnOwnPrices(const NetworkProtocol::TownPricesPacket& townPrices) override;
    void Take(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices) override;

    ClientSession& clientSession;
};
