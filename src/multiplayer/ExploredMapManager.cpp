// ExploredMapManager.cpp

#include "multiplayer/ExploredMapManager.h"

#include "objects/EngineGame.h"

bool ExploredMapManager::Start()
{
    if (!RegisterListener<&ExploredMapManager::OnMapCellOpened>())
    {
        return false;
    }
    session.SetMapCellsHandler([this](PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells)
                               { Take(playerId, mapCells); });
    return true;
}

void ExploredMapManager::OnMapCellOpened(const MapCellOpenedEvent& event)
{
    if (event.levelName != nullptr && event.cell >= 0 && event.cell <= 0xFFFF)
    {
        OnOwnSquare(event.levelName, static_cast<std::uint16_t>(event.cell));
    }
}

int ExploredMapManager::Show(const NetworkProtocol::MapCellsPacket& mapCells)
{
    int shown = 0;
    for (const std::uint16_t cell : mapCells.cells)
    {
        shown += EngineGame::OpenMapCell(mapCells.levelName, cell) ? 1 : 0;
    }
    return shown;
}
