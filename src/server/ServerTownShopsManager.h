// ServerTownShopsManager.h
//
// The server's shops (TownShopsManager): a town's articles are read when its shop changed one by itself
// (TownArticlesListener: a stock regenerated, an article made for a new ware); those whose stock or price factors
// changed go to the clients as scene events (SceneManager's stream: numbered, acknowledged, in order). A client's
// trade sends its town's at once (SendChanges). When a client's truck spawns, it gets every town's (CollectArticles),
// and the server reads every town's once as what the clients have.

#pragma once

#include "listeners/TownArticlesListener.h"
#include "multiplayer/TownShopsManager.h"
#include "network/packets/SceneEventPackets.h"
#include "server/ServerSession.h"

#include <map>
#include <set>
#include <string>
#include <vector>

class ServerTownShopsManager final : public TownShopsManager
{
public:
    explicit ServerTownShopsManager(ServerSession& session) : TownShopsManager(session), serverSession(session) {}

    // Every town's articles, for a client whose truck spawns.
    static std::vector<SceneTownArticles> CollectArticles();
    // Every article of that town goes to the clients again at the next update.
    void ResendTown(const std::string& townName);
    // That town's changed articles go to the clients now: a client's trade changed them, and the client applies
    // articles only once its trade's answer came (ClientTownShopsManager), so they go before that answer.
    void SendChanges(const std::string& townName);

    bool Start() override { return listener.Start(); }
    void ForgetAll() override;

private:
    void UpdateRole(double now) override;
    void UpdateServer();
    // The town's articles the clients do not have yet (all with resend), noted as theirs; none while the first
    // reading is not made (the clients got those at their spawn).
    SceneTownArticles TakeChanges(const SceneTownArticles& town);
    void Send(const std::vector<SceneTownArticles>& changes);

    ServerSession& serverSession;
    // what the clients have of each town (by town name, then prototype id)
    TownArticlesListener listener;
    bool firstReadMade = false;  // every town's read since a client is connected
    std::map<std::string, std::map<int, SceneTownArticle>> sent;
    std::set<std::string> resend;  // towns whose articles all go again
};
