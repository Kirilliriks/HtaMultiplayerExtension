// ServerQuestsManager.h
//
// The server's quests (QuestsManager): its game's quests are the caravan's (its StoryBook mirrors them). Every quest
// whose state changed in its game goes to the clients as a scene event (SceneManager's stream: in order,
// acknowledged), shown there as the game shows a change (Quests); all of them go when a client's truck spawns
// (Session's scene objects) and when its game read every state at once (a saved game's load), written silently
// (PresentQuests). A player that joined the caravan or loaded a level anew (Caravan::ShareStory: ShareQuests) gets
// all of them as ShareQuests at its truck's spawn (at once when it plays already).

#pragma once

#include "multiplayer/StoryWalker.h"
#include "multiplayer/QuestsManager.h"
#include "server/ServerSession.h"

#include <set>
#include <string>
#include <vector>

class ServerQuestsManager final : public QuestsManager, public StorySharing
{
public:
    explicit ServerQuestsManager(ServerSession& session) : QuestsManager(session), serverSession(session) {}

    // Every quest of its game (its book refreshed).
    std::vector<SceneQuest> CollectQuests();
    // player joined the caravan or loaded a level anew (Caravan::ShareStory): it gets the caravan's quests for its
    // quest log (ShareQuests), at once when it plays already, else with its truck's spawn.
    void ShareQuests(PlayerId playerId) override;
    // Every quest of its game for a client whose truck spawns, in parts: ShareQuests when it is shared with that
    // player (ShareQuests), else PresentQuests.
    std::vector<SceneEvent> CollectQuestParts(PlayerId spawnedPlayerId);
    // A quest change a player's game made and did not do (a talk or a job's arrival that ran only there): done here
    // with the game's own Lua quest function (its scripts and rewards run) when this game's quest is not that way
    // yet; an unknown quest is refused, and so is a change this game has not made when mayChange is false (the
    // player is none whose game runs the story's scripts: every client sends the changes of the host's scripts it
    // replays, which this game made first).
    void ApplyPlayerChange(PlayerId playerId, const std::string& questName, std::uint8_t action, bool mayChange);

private:
    void UpdateRole() override;
    void UpdateServer();
    // every quest as ShareQuests parts: the taken and finished ones last, by take time (the order a saved game's
    // load puts them in the quest log)
    std::vector<SceneEvent> CollectShare();

    ServerSession& serverSession;
    // game thread
    std::vector<PlayerId> newShares;  // ShareQuests since the last tick: sent then if they play
    std::set<PlayerId> sharing;       // shared, waiting for their truck's spawn
};
