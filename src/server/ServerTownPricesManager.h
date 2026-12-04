// ServerTownPricesManager.h
//
// The server's town prices (TownPricesManager): a member's town is kept in its game too (its save has every member's
// towns) and goes to the walker's other members; a joining client gets every town its game keeps. Its game's own are
// its game's.

#pragma once

#include "multiplayer/TownPricesManager.h"
#include "server/ServerSession.h"

class StoryManager;

class ServerTownPricesManager final : public TownPricesManager
{
public:
    explicit ServerTownPricesManager(ServerSession& session) : TownPricesManager(session), serverSession(session) {}

    // Before Start.
    void SetUp(StoryManager& newStoryManager) { storyManager = &newStoryManager; }
    // A client joined: every town's prices of the server's game.
    void SendAll(PlayerId playerId);

private:
    void Take(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices) override;

    ServerSession& serverSession;
    StoryManager* storyManager = nullptr;
};
