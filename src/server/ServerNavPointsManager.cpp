// ServerNavPointsManager.cpp

#include "server/ServerNavPointsManager.h"

#include "multiplayer/StoryManager.h"
#include "logging/Log.h"

void ServerNavPointsManager::OnOwnChange(const NetworkProtocol::NavPointPacket& navPoint)
{
    points[navPoint.levelName] = navPoint.present ? std::optional<Vector3>(navPoint.position) : std::nullopt;
}

void ServerNavPointsManager::Take(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint)
{
    if (!shared)
    {
        return;  // each player's own
    }
    Apply(navPoint);  // the server's save keeps it
    points[navPoint.levelName] = navPoint.present ? std::optional<Vector3>(navPoint.position) : std::nullopt;
    const StoryWalker* const story = storyManager->FindStory(playerId);
    NetworkProtocol::NavPointPacket relayed = navPoint;
    relayed.playerId = playerId;
    int told = 0;
    if (story != nullptr)
    {
        for (const PlayerId memberId : story->GetMembers())
        {
            if (memberId != playerId)
            {
                serverSession.SendNavPointTo(memberId, relayed);
                ++told;
            }
        }
    }
    Log::Write("nav points: player {}'s nav point of '{}' {}: the caravan's, {} member(s) told", playerId,
               navPoint.levelName, navPoint.present ? "set" : "removed", told);
}

void ServerNavPointsManager::SendAll(PlayerId playerId)
{
    if (!shared)
    {
        return;
    }
    for (const auto& [levelName, position] : points)
    {
        if (position)
        {
            NetworkProtocol::NavPointPacket navPoint;
            navPoint.levelName = levelName;
            navPoint.present = true;
            navPoint.position = *position;
            serverSession.SendNavPointTo(playerId, navPoint);
        }
    }
}
