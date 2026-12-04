// ClientExploredMapManager.cpp

#include "client/ClientExploredMapManager.h"

#include "logging/Log.h"

#include <string>

void ClientExploredMapManager::OnOwnSquare(std::string_view levelName, std::uint16_t cell)
{
    NetworkProtocol::MapCellsPacket mapCells;
    mapCells.levelName = std::string(levelName);
    mapCells.cells.push_back(cell);
    clientSession.SendMapCells(mapCells);
}

void ClientExploredMapManager::Take([[maybe_unused]] PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells)
{
    const int shown = Show(mapCells);
    if (mapCells.cells.size() > 1)  // a join's (a member's new square comes alone, often)
    {
        Log::Write("explored map: {} of {} square(s) of '{}' shown here", shown, mapCells.cells.size(), mapCells.levelName);
    }
}
