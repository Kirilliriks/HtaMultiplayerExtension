// TownPricesManager.h
//
// The towns' prices the level map shows away from a town: the game keeps a town's prices as its player
// leaves it (and saves them), and the map's town panel shows them. A client's game never loads the server's
// save, and each player leaves other towns, so they are the caravan's:
//  - a member's game tells the server the prices it kept (TownPrices); the server's game keeps them too (its
//    save has every member's towns) and tells the walker's other members, whose games keep them;
//  - a client that joins gets every town's prices the server's game keeps.
// The prices come from TownPricesRecordedEvent; the ones kept for another member (EngineGame::SetTownPrices)
// raise none and are not sent back. What each role does with them is its class's: ServerTownPricesManager,
// ClientTownPricesManager.

#pragma once

#include "listeners/EngineListener.h"
#include "multiplayer/Session.h"

class TownPricesManager : public EngineListener
{
public:
    explicit TownPricesManager(Session& session) : session(session) {}
    virtual ~TownPricesManager() = default;

    // Listens to the kept prices. False when the event is not available (each game keeps its own).
    bool Start();

protected:
    // A town's prices this game kept as its player left the town.
    virtual void OnOwnPrices([[maybe_unused]] const NetworkProtocol::TownPricesPacket& townPrices) {}
    // A town's prices that came over the network: the server's (a client), a member's own (the server).
    virtual void Take(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices) = 0;
    static bool Keep(const NetworkProtocol::TownPricesPacket& townPrices);

    Session& session;

private:
    void OnTownPricesRecorded(const TownPricesRecordedEvent& event);
};
