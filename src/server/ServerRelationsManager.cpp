// ServerRelationsManager.cpp

#include "server/ServerRelationsManager.h"

#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

void ServerRelationsManager::UpdateRole()
{
    UpdateServer();
}

std::vector<SceneEvent> ServerRelationsManager::CollectRelations()
{
    int minimum = 0;
    int maximum = 0;
    if (!EngineGame::GetSideRange(minimum, maximum) || maximum < minimum)
    {
        return {};
    }
    std::vector<SceneTolerance> all;
    std::map<float, unsigned> counts;
    for (int belong1 = minimum; belong1 <= maximum; ++belong1)
    {
        for (int belong2 = belong1 + 1; belong2 <= maximum; ++belong2)
        {
            float tolerance = 0.0f;
            if (EngineGame::GetTolerance(belong1, belong2, tolerance))
            {
                all.push_back({static_cast<std::int16_t>(belong1), static_cast<std::int16_t>(belong2), tolerance});
                ++counts[tolerance];
            }
        }
    }
    if (counts.empty())
    {
        return {};
    }
    const float base = std::ranges::max_element(counts, {}, [](const auto& entry) { return entry.second; })->first;
    std::erase_if(all, [&](const SceneTolerance& tolerance) { return tolerance.tolerance == base; });
    return NetworkProtocol::SplitTolerances(all, true, base);
}

void ServerRelationsManager::UpdateServer()
{
    std::vector<SceneEvent> parts;
    std::vector<SceneTolerance> changed = listener.TakeChanged();
    if (listener.TakeLoaded())
    {
        parts = CollectRelations();  // the changes after the load are in them
        Log::Write("relations: all tolerances read again, sent in {} parts", parts.size());
    }
    else if (!changed.empty())
    {
        // a pair's last tolerance of the tick (a script may change thousands of pairs at once: a
        // cutscene's start)
        std::vector<SceneTolerance> latest;
        std::set<std::pair<std::int16_t, std::int16_t>> kept;
        for (auto change = changed.rbegin(); change != changed.rend(); ++change)
        {
            if (kept.emplace(change->belong1, change->belong2).second)
            {
                latest.push_back(*change);  // not logged: every hit of a fight is one
            }
        }
        std::ranges::reverse(latest);
        parts = NetworkProtocol::SplitTolerances(latest);
    }
    if (!session.IsConnected())
    {
        return;
    }
    for (const SceneEvent& part : parts)
    {
        serverSession.SendSceneEvent(part);
    }
}
