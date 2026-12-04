// ClientExploredMapManager.h
//
// A client's explored squares (ExploredMapManager): each square its map shows goes to the server, the squares the
// server sends are shown on its map.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/ExploredMapManager.h"

class ClientExploredMapManager final : public ExploredMapManager
{
public:
    explicit ClientExploredMapManager(ClientSession& session) : ExploredMapManager(session), clientSession(session) {}

private:
    void OnOwnSquare(std::string_view levelName, std::uint16_t cell) override;
    void Take(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells) override;

    ClientSession& clientSession;
};
