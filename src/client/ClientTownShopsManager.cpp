// ClientTownShopsManager.cpp

#include "client/ClientTownShopsManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"

#include <format>
#include <string>
#include <utility>

void ClientTownShopsManager::Apply(const SceneEvents::TownArticles& sceneEvent)
{
    if (holdForTrades)
    {
        held.push_back(sceneEvent);
        return;
    }
    ApplyNow(sceneEvent);
}

void ClientTownShopsManager::ApplyHeld()
{
    for (const SceneEvents::TownArticles& sceneEvent : std::exchange(held, {}))
    {
        ApplyNow(sceneEvent);
    }
}

void ClientTownShopsManager::ApplyNow(const SceneEvents::TownArticles& sceneEvent)
{
    const SceneTownArticles& town = sceneEvent.townArticles;
    EngineTown* const engineTown = EngineTown::FindByName(town.townName);
    if (engineTown == nullptr)
    {
        Log::Write("shops: the host's town '{}' is not in this game (another level?)", town.townName);
        if (syncInspector)
        {
            syncInspector->ReportDesync(DesyncReport::TownStockNotApplied(town.townName, "its shop's stock came, and it is not in this game"));
        }
        missingCount += static_cast<unsigned>(town.articles.size());
        return;
    }
    unsigned missing = 0;
    std::string missingNames;
    for (const SceneTownArticle& article : town.articles)
    {
        EngineProtocolArticle engineArticle{};
        engineArticle.prototypeId = article.prototypeId;
        engineArticle.amount = article.amount;
        engineArticle.dispersionFactor = article.dispersionFactor;
        engineArticle.randomCoefficient = article.randomCoefficient;
        engineArticle.externalCoefficient = article.externalCoefficient;
        engineArticle.regenerates = 0;  // the host's stock regenerates, and is sent
        if (engineTown->SetArticle(engineArticle))
        {
            ++appliedCount;
        }
        else
        {
            ++missing;
            missingNames += std::format("{}'{}'", missingNames.empty() ? "" : ", ", EnginePrototype::GetName(article.prototypeId));
        }
    }
    if (missing != 0)
    {
        Log::Write("shops: {} of the host's wares of '{}' are not traded here", missing, town.townName);
        if (syncInspector)
        {
            syncInspector->ReportDesync(DesyncReport::TownStockNotApplied(town.townName, "wares not traded here: " + missingNames));
        }
        missingCount += missing;
    }
}
