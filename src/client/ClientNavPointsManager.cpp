// ClientNavPointsManager.cpp

#include "client/ClientNavPointsManager.h"

#include "logging/Log.h"

void ClientNavPointsManager::OnOwnChange(const NetworkProtocol::NavPointPacket& navPoint)
{
    if (clientSession.SendNavPoint(navPoint))
    {
        Log::Write("nav points: this player's nav point of '{}' {}, sent to the host", navPoint.levelName,
                   navPoint.present ? "set" : "removed");
    }
}

void ClientNavPointsManager::Take(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint)
{
    Log::Write("nav points: player {}'s nav point of '{}' {} here", playerId, navPoint.levelName,
               navPoint.present ? "set" : "removed");
    Apply(navPoint);
}
