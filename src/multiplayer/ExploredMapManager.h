// ExploredMapManager.h
//
// The level map's explored squares (its fog of war: the game shows each 128 x 128 m square its
// player's truck drives into, and keeps them in its save). A client's game never loads the server's
// save, so without this its map starts hidden at every join. The server's map-visibility-sharing decides:
//  - caravan: a member's game tells the server each square it shows (MapCells); the server's game shows
//    it too (its save keeps them all) and tells the walker's other members, whose games show it; a
//    client that joins gets every square the server's game shows, of every level;
//  - personal: the server keeps each player's own squares (CoopSave, by player name: saved with the
//    game) and gives a joining player its own;
//  - off: the server takes none; each game keeps what it showed while it plays.
// The squares come from MapCellOpenedEvent; the ones shown for another member (EngineGame::
// OpenMapCell) raise none and are not sent back. A level's squares can be shown only once that
// level was loaded in the client's game (the game needs its size): a join in each level sends them
// all again. What each role does with them is its class's: ServerExploredMapManager, ClientExploredMapManager.

#pragma once

#include "listeners/EngineListener.h"
#include "multiplayer/Session.h"

#include <string_view>

class ExploredMapManager : public EngineListener
{
public:
    explicit ExploredMapManager(Session& session) : session(session) {}
    virtual ~ExploredMapManager() = default;

    // Listens to the shown squares. False when the event is not available (each game keeps its own).
    bool Start();

protected:
    // A square this game's map showed of itself (its player's truck drove into it).
    virtual void OnOwnSquare([[maybe_unused]] std::string_view levelName, [[maybe_unused]] std::uint16_t cell) {}
    // Squares that came over the network: the server's (a client), a member's own (the server).
    virtual void Take(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells) = 0;
    // The number shown here (a square already shown or of a level whose size this game does not know
    // yet is not).
    static int Show(const NetworkProtocol::MapCellsPacket& mapCells);

    Session& session;

private:
    void OnMapCellOpened(const MapCellOpenedEvent& event);
};
