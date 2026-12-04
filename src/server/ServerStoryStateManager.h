// ServerStoryStateManager.h
//
// The server's story state (StoryStateManager): its game's are the caravan's (its StoryBook mirrors them). Each change
// goes to the clients as a scene event (SceneManager's stream, after the scene scripts of the same tick): the whole
// quest item list when it changed, the spoken counts and variables that changed, the new records; all of it when a
// client's truck spawns (CollectStory, after the quests): the journal whole, its histories and books as the game's save
// writes them (a loaded save's entries too), and the map's records its book kept since it started (what a loaded save
// or the game before the extension opened on the map is not among them: the game keeps no list of it that could be
// read back).

#pragma once

#include "multiplayer/StoryStateManager.h"
#include "server/ServerSession.h"

#include <vector>

class ServerStoryStateManager final : public StoryStateManager
{
public:
    explicit ServerStoryStateManager(ServerSession& session) : StoryStateManager(session), serverSession(session) {}

    // All of its game's story (its book refreshed) as scene event parts, for a client's spawn.
    std::vector<SceneEvent> CollectStory();

private:
    void UpdateRole() override;
    void UpdateServer();
    std::vector<std::string> CollectQuestItems();

    ServerSession& serverSession;
};
