// ServerTownShopsManager.cpp

#include "server/ServerTownShopsManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"

#include <format>
#include <set>
#include <string>

namespace
{
    SceneTownArticle ToScene(const EngineProtocolArticle& article)
    {
        return {article.prototypeId, article.amount, article.dispersionFactor, article.randomCoefficient,
                article.externalCoefficient};
    }

    // Every town with a shop (only: just the towns of those names), its articles as the host's game has them.
    std::vector<SceneTownArticles> ReadTowns(const std::set<std::string>* only = nullptr)
    {
        std::vector<SceneTownArticles> towns;
        for (const EngineTown* const town : EngineTown::GetAll())
        {
            if (town->GetName().empty() || (only != nullptr && !only->contains(std::string(town->GetName()))))
            {
                continue;
            }
            const std::vector<EngineProtocolArticle> articles = town->GetArticles();
            if (articles.empty())
            {
                continue;
            }
            SceneTownArticles& entry = towns.emplace_back();
            entry.townName = std::string(town->GetName());
            for (const EngineProtocolArticle& article : articles)
            {
                entry.articles.push_back(ToScene(article));
            }
        }
        return towns;
    }
}

void ServerTownShopsManager::ForgetAll()
{
    listener.TakeChangedTowns();  // (object ids start again with a level)
    firstReadMade = false;
    sent.clear();
    resend.clear();
}

void ServerTownShopsManager::UpdateRole([[maybe_unused]] double now)
{
    UpdateServer();
}

std::vector<SceneTownArticles> ServerTownShopsManager::CollectArticles()
{
    return ReadTowns();
}

void ServerTownShopsManager::ResendTown(const std::string& townName)
{
    resend.insert(townName);  // at the next update
}

void ServerTownShopsManager::UpdateServer()
{
    const std::set<int> changedTownIds = listener.TakeChangedTowns();
    if (!session.IsConnected())
    {
        // a client joining later gets every town's at its spawn
        sent.clear();
        firstReadMade = false;
        return;
    }
    // the towns to read: the ones whose shop changed a ware and the ones that go again; every town at the first
    // reading, which is what the clients got at their spawn
    std::set<std::string> townNames = resend;
    for (const int townId : changedTownIds)
    {
        if (const EngineTown* const town = EngineTown::Find(townId))
        {
            townNames.insert(std::string(town->GetName()));
        }
    }
    if (firstReadMade && townNames.empty())
    {
        return;
    }
    std::vector<SceneTownArticles> changes;
    for (const SceneTownArticles& town : ReadTowns(firstReadMade ? &townNames : nullptr))
    {
        if (SceneTownArticles changed = TakeChanges(town); !changed.articles.empty())
        {
            changes.push_back(std::move(changed));
        }
    }
    firstReadMade = true;
    Send(changes);
}

void ServerTownShopsManager::SendChanges(const std::string& townName)
{
    if (!session.IsConnected())
    {
        return;
    }
    const std::set<std::string> only{townName};
    for (const SceneTownArticles& town : ReadTowns(&only))
    {
        if (SceneTownArticles changed = TakeChanges(town); !changed.articles.empty())
        {
            Send({std::move(changed)});
        }
    }
}

SceneTownArticles ServerTownShopsManager::TakeChanges(const SceneTownArticles& town)
{
    std::map<int, SceneTownArticle>& known = sent[town.townName];
    const bool first = !firstReadMade;
    const bool all = resend.erase(town.townName) > 0;  // a client's copy differs (a refused visit)
    SceneTownArticles changed{town.townName, {}};
    for (const SceneTownArticle& article : town.articles)
    {
        const auto entry = known.find(article.prototypeId);
        if (all || entry == known.end() || !(entry->second == article))
        {
            known[article.prototypeId] = article;
            // the first reading is what the clients got at their spawn
            if (!first || all)
            {
                changed.articles.push_back(article);
            }
        }
    }
    if (!changed.articles.empty())
    {
        Log::Write("shops: {} wares of '{}' changed here, sent to the clients", changed.articles.size(), changed.townName);
    }
    return changed;
}

void ServerTownShopsManager::Send(const std::vector<SceneTownArticles>& changes)
{
    for (const SceneEvent& part : NetworkProtocol::SplitTownArticles(changes))
    {
        sentCount += static_cast<unsigned>(std::get<SceneEvents::TownArticles>(part).townArticles.articles.size());
        serverSession.SendSceneEvent(part);
    }
}
