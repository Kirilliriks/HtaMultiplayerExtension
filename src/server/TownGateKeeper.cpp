// TownGateKeeper.cpp

#include "server/TownGateKeeper.h"

#include <algorithm>

void TownGateKeeper::Enqueue(const std::string& townName, Waiting waiting)
{
    std::deque<Waiting>& queue = queues[townName];
    const auto same = std::ranges::find_if(queue, [&waiting](const Waiting& other)
                                           { return other.playerId == waiting.playerId; });
    if (same != queue.end())
    {
        *same = waiting;  // asked again (a client's resent request, a new one): its place stays
        return;
    }
    queue.push_back(waiting);
}

bool TownGateKeeper::HasWaiting(const std::string& townName, std::optional<bool> leaving) const
{
    const auto queue = queues.find(townName);
    return queue != queues.end() &&
           std::ranges::any_of(queue->second, [leaving](const Waiting& waiting)
                               { return !leaving || waiting.leaving == *leaving; });
}

std::optional<TownGateKeeper::Waiting> TownGateKeeper::TakeNext(const std::string& townName,
                                                                std::optional<bool> leaving)
{
    const auto queue = queues.find(townName);
    if (queue == queues.end())
    {
        return std::nullopt;
    }
    const auto next = std::ranges::find_if(queue->second, [leaving](const Waiting& waiting)
                                           { return !leaving || waiting.leaving == *leaving; });
    if (next == queue->second.end())
    {
        return std::nullopt;
    }
    const Waiting taken = *next;
    queue->second.erase(next);
    if (queue->second.empty())
    {
        queues.erase(queue);
    }
    return taken;
}

std::optional<TownGateKeeper::Waiting> TownGateKeeper::Remove(const std::string& townName, PlayerId playerId)
{
    const auto queue = queues.find(townName);
    if (queue == queues.end())
    {
        return std::nullopt;
    }
    const auto waiting = std::ranges::find_if(queue->second, [playerId](const Waiting& other)
                                              { return other.playerId == playerId; });
    if (waiting == queue->second.end())
    {
        return std::nullopt;
    }
    const Waiting removed = *waiting;
    queue->second.erase(waiting);
    if (queue->second.empty())
    {
        queues.erase(queue);
    }
    return removed;
}

bool TownGateKeeper::IsInside(const std::string& townName, PlayerId playerId) const
{
    const auto players = inside.find(townName);
    return players != inside.end() && std::ranges::find(players->second, playerId) != players->second.end();
}

void TownGateKeeper::SetInside(const std::string& townName, PlayerId playerId, bool isInside)
{
    std::vector<PlayerId>& players = inside[townName];
    std::erase(players, playerId);
    if (isInside)
    {
        players.push_back(playerId);  // the last one that entered: the one shown
    }
    if (players.empty())
    {
        inside.erase(townName);
    }
}

void TownGateKeeper::Forget(PlayerId playerId)
{
    for (auto queue = queues.begin(); queue != queues.end();)
    {
        std::erase_if(queue->second, [playerId](const Waiting& waiting) { return waiting.playerId == playerId; });
        queue = queue->second.empty() ? queues.erase(queue) : std::next(queue);
    }
    for (auto town = inside.begin(); town != inside.end();)
    {
        std::erase(town->second, playerId);
        town = town->second.empty() ? inside.erase(town) : std::next(town);
    }
}

void TownGateKeeper::ForgetAll()
{
    queues.clear();
    inside.clear();
}
