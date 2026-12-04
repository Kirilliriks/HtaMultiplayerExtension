// ClientTownShopsManager.h
//
// A client's shops (TownShopsManager): the server's articles are written into its own towns' shops (Apply), and its
// own stock does not regenerate (the server's does, and is sent). This game trades at once and the server checks each
// trade after it: an article the server read before it did a trade this game made is older than this game's stock, so
// the articles wait while a trade of this game waits for the server's answer (ApplyHeld, in the order they came).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/TownShopsManager.h"
#include "network/packets/SceneEventPackets.h"

#include <vector>

class ClientTownShopsManager final : public TownShopsManager
{
public:
    explicit ClientTownShopsManager(ClientSession& session) : TownShopsManager(session) {}

    // A scene event of a server's shop (TownArticles): kept for ApplyHeld while this game's trades go to the server
    // (HoldForTrades), else into the shops at once.
    void Apply(const SceneEvents::TownArticles& sceneEvent);
    // This game's trades go to the server (ClientTownDealsManager listens to them): the articles wait for ApplyHeld.
    void HoldForTrades() { holdForTrades = true; }
    // The kept ones into the shops, once no trade of this game waits for the server's answer (TownDealsManager, after
    // this tick's trades went out): the server sends a trade's articles before its answer, so the last of them has
    // every trade answered.
    void ApplyHeld();

    void ForgetAll() override { held.clear(); }

private:
    void ApplyNow(const SceneEvents::TownArticles& sceneEvent);

    bool holdForTrades = false;
    std::vector<SceneEvents::TownArticles> held;
};
