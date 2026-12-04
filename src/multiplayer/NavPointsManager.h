// NavPointsManager.h
//
// The player's own nav point on the level map (the map's nav point button; the game keeps one per
// level, a new one takes the old one's place) made the caravan's when the server's shared-nav-point
// is on: a member that sets, moves or removes it tells the server (NavPoint); the server's game makes
// the same change (so its save keeps it) and tells the walker's other members, whose games make it as
// the map does (EngineGame::SetUserNavPoint). A client that joins gets the server's points of every
// level. With it off the server takes none: each player's point is its own.
//
// The changes come from UserNavPointEvent; the ones this game made for another member (byApi) are
// not sent back. The server's own changes are its game's saved points coming back with a load.
// What each role does with a change is its class's: ServerNavPointsManager, ClientNavPointsManager.

#pragma once

#include "listeners/EngineListener.h"
#include "math/MathTypes.h"
#include "multiplayer/Session.h"

#include <functional>
#include <map>
#include <optional>
#include <string>
#include <string_view>

class StoryManager;

class NavPointsManager : public EngineListener
{
public:
    explicit NavPointsManager(Session& session) : session(session) {}
    virtual ~NavPointsManager() = default;

    // Listens to the nav points; shared: the server's shared-nav-point. False when the event is not
    // available (each player's point stays its own).
    bool Start(StoryManager& storyManager, bool shared);

    // The nav point of that level as this game's map has it (none: it has none).
    std::optional<Vector3> GetPoint(std::string_view levelName) const;

protected:
    // A change this game's player made on its map (not one made here for another member).
    virtual void OnOwnChange(const NetworkProtocol::NavPointPacket& navPoint) = 0;
    // A change that came over the network: another member's from the server (a client), a member's own (the server).
    virtual void Take(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint) = 0;
    // A saved game loads: its points come with it, the ones before are not its.
    virtual void OnGameLoadingRole() {}
    static void Apply(const NetworkProtocol::NavPointPacket& navPoint);

    Session& session;
    StoryManager* storyManager = nullptr;
    bool shared = true;
    // each level's point as this game's map has it, by the level's name in lower case (the event's and
    // the loaded level's names may differ in case?)
    std::map<std::string, Vector3, std::less<>> shownPoints;

private:
    void OnUserNavPoint(const UserNavPointEvent& event);
    void OnGameLoading(const GameLoadingEvent& event);
};
