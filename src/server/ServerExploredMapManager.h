// ServerExploredMapManager.h
//
// The server's explored squares (ExploredMapManager), by its map-visibility-sharing: the caravan's (shown in its game
// too, to the walker's other members, every one to a joining client) or each player's own (kept in the co-op save,
// given back at each join). Its game's own squares are its game's: its save keeps them.

#pragma once

#include "configuration/MultiplayerExtensionConfiguration.h"
#include "multiplayer/ExploredMapManager.h"
#include "server/ServerSession.h"

class CoopSave;
class StoryManager;

class ServerExploredMapManager final : public ExploredMapManager
{
public:
    using Mode = MultiplayerExtensionConfiguration::ExploredMap;

    explicit ServerExploredMapManager(ServerSession& session) : ExploredMapManager(session), serverSession(session) {}

    // Before Start: mode is the server's map-visibility-sharing.
    void SetUp(StoryManager& storyManager, CoopSave& coopSave, Mode mode);
    // A client joined: the squares it gets (the caravan's or its own).
    void SendAll(PlayerId playerId);

private:
    void Take(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells) override;

    ServerSession& serverSession;
    StoryManager* storyManager = nullptr;
    CoopSave* coopSave = nullptr;
    Mode mode = Mode::Caravan;
};
