// ServerExploredMapManager.cpp

#include "server/ServerExploredMapManager.h"

#include "multiplayer/StoryManager.h"
#include "logging/Log.h"
#include "multiplayer/CoopSave.h"
#include "objects/EngineGame.h"

#include <vector>

void ServerExploredMapManager::SetUp(StoryManager& newStoryManager, CoopSave& newCoopSave, Mode newMode)
{
    storyManager = &newStoryManager;
    coopSave = &newCoopSave;
    mode = newMode;
}

void ServerExploredMapManager::Take(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells)
{
    if (mode == Mode::Personal)
    {
        const std::string name = session.GetPlayerName(playerId);
        for (const std::uint16_t cell : mapCells.cells)
        {
            coopSave->AddExplored(name, mapCells.levelName, cell);
        }
        return;
    }
    if (mode != Mode::Caravan)
    {
        return;
    }
    // shown in the server's game (its save keeps them); only the squares it did not show yet go on: the other members
    // have the ones it showed already
    NetworkProtocol::MapCellsPacket fresh;
    fresh.levelName = mapCells.levelName;
    for (const std::uint16_t cell : mapCells.cells)
    {
        if (EngineGame::OpenMapCell(mapCells.levelName, cell))
        {
            fresh.cells.push_back(cell);
        }
    }
    const StoryWalker* const story = storyManager->FindStory(playerId);
    if (story == nullptr || fresh.cells.empty())
    {
        return;
    }
    for (const PlayerId memberId : story->GetMembers())
    {
        if (memberId != playerId)
        {
            serverSession.SendMapCellsTo(memberId, fresh);
        }
    }
}

void ServerExploredMapManager::SendAll(PlayerId playerId)
{
    std::size_t levels = 0;
    std::size_t squares = 0;
    const auto send = [&](NetworkProtocol::MapCellsPacket& mapCells)
    {
        if (!mapCells.cells.empty())
        {
            squares += mapCells.cells.size();
            ++levels;
            serverSession.SendMapCellsTo(playerId, mapCells);
        }
    };
    if (mode == Mode::Caravan)
    {
        std::string levelName;
        std::vector<std::uint8_t> cells;
        for (int index = 0; EngineGame::GetMapCells(index, levelName, cells); ++index)
        {
            NetworkProtocol::MapCellsPacket mapCells;
            mapCells.levelName = levelName;
            for (std::size_t cell = 0; cell < cells.size() && cell <= NetworkProtocol::MaximumMapCells; ++cell)
            {
                if (cells[cell] != 0)
                {
                    mapCells.cells.push_back(static_cast<std::uint16_t>(cell));
                }
            }
            send(mapCells);
        }
    }
    else if (const CoopSave::ExploredLevels* const explored =
                 mode == Mode::Personal && coopSave != nullptr ? coopSave->FindExplored(session.GetPlayerName(playerId))
                                                               : nullptr)
    {
        for (const auto& [levelName, cells] : *explored)
        {
            NetworkProtocol::MapCellsPacket mapCells;
            mapCells.levelName = levelName;
            mapCells.cells.assign(cells.begin(), cells.end());
            send(mapCells);
        }
    }
    if (levels > 0)
    {
        Log::Write("explored map: player {} gets {} square(s) of {} level(s) ({})", playerId, squares, levels,
                   mode == Mode::Caravan ? "the caravan's" : "its own");
    }
}
