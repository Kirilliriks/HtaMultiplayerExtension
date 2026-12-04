// ServerNavPointsManager.h
//
// The server's nav points (NavPointsManager): with shared-nav-point on, a member's change is made in its game too
// (its save keeps it) and goes to the walker's other members; a joining client gets every level's point.

#pragma once

#include "multiplayer/NavPointsManager.h"
#include "server/ServerSession.h"

class ServerNavPointsManager final : public NavPointsManager
{
public:
    explicit ServerNavPointsManager(ServerSession& session) : NavPointsManager(session), serverSession(session) {}

    // A client joined: the caravan's points of every level go to it.
    void SendAll(PlayerId playerId);
    // A new game: no level has a point.
    void Forget()
    {
        points.clear();
        shownPoints.clear();
    }

private:
    // its game's own change: a saved game's points
    void OnOwnChange(const NetworkProtocol::NavPointPacket& navPoint) override;
    void Take(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint) override;
    void OnGameLoadingRole() override { points.clear(); }

    ServerSession& serverSession;
    // each level's point (none: removed), as its game has it
    std::map<std::string, std::optional<Vector3>, std::less<>> points;
};
