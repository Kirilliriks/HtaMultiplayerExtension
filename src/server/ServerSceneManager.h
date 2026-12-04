// ServerSceneManager.h
//
// The server's scene (SceneManager): every trigger script its game runs is sent to the clients as a scene event (with
// the vehicles the script created), then the story's changes it made (quests, the rest of the story, the sides'
// relationships). A personal trigger (configuration/TriggersMap) is one player's own: it runs it for that player and
// sends the run to it alone, with the player's money as the script left it in its record.

#pragma once

#include "multiplayer/SceneManager.h"
#include "listeners/SceneListener.h"
#include "server/ServerChestsManager.h"
#include "server/ServerDebrisManager.h"
#include "server/ServerPartDamageManager.h"
#include "server/ServerQuestsManager.h"
#include "server/ServerRelationsManager.h"
#include "server/ServerSession.h"
#include "server/ServerStoryStateManager.h"
#include "server/ServerTownShopsManager.h"
#include "server/ServerTownStoragesManager.h"
#include "server/ServerTownsManager.h"
#include "server/ServerWorldObjectsManager.h"

class ServerSceneManager final : public SceneManager
{
public:
    explicit ServerSceneManager(ServerSession& session)
        : SceneManager(session, {serverQuests, serverStory, serverRelations, serverWorldObjects, serverShops, serverStorages,
                                 serverChests, serverDebris, serverPartDamage, serverTowns}),
          serverSession(session)
    {
    }

    ServerQuestsManager& GetServerQuests() { return serverQuests; }
    ServerStoryStateManager& GetServerStory() { return serverStory; }
    ServerWorldObjectsManager& GetServerWorldObjects() { return serverWorldObjects; }
    ServerTownShopsManager& GetServerShops() { return serverShops; }
    ServerTownStoragesManager& GetServerStorages() { return serverStorages; }
    ServerChestsManager& GetServerChests() { return serverChests; }
    ServerDebrisManager& GetServerDebris() { return serverDebris; }
    ServerPartDamageManager& GetServerPartDamage() { return serverPartDamage; }
    ServerTownsManager& GetServerTowns() { return serverTowns; }
    // handler gets each personal run as it ends (ScriptRun personalPlayer)
    void SetPersonalRunHandler(std::function<void(const ScriptRun& run)> handler)
    {
        personalRunHandler = std::move(handler);
    }
    // handler gets a personal trigger this game fired by an object's event (SceneListener::Events personalObserved)
    void SetPersonalObservedHandler(std::function<void(const SceneListener::Events::ObservedFire& fire)> handler)
    {
        personalObservedHandler = std::move(handler);
    }
    // handler gets a personal trigger a script that was no personal run activated or deactivated
    void SetLevelActivationHandler(std::function<void(const std::string& triggerName)> handler)
    {
        levelActivationHandler = std::move(handler);
    }

    // The scripts' runs and the story changes made since the last call (quests, the rest of the story, the sides'
    // relationships) to every client now; Update does it once a tick, a dialog's line before it goes (DialogsManager:
    // a line goes after what its reply changed).
    void SendStoryChanges();

private:
    void StartRole() override;
    void UpdateRole([[maybe_unused]] double now) override { SendStoryChanges(); }
    void UpdateServer();

    ServerSession& serverSession;
    ServerQuestsManager serverQuests{serverSession};
    ServerStoryStateManager serverStory{serverSession};
    ServerRelationsManager serverRelations{serverSession};
    ServerWorldObjectsManager serverWorldObjects{serverSession};
    ServerTownShopsManager serverShops{serverSession};
    ServerTownStoragesManager serverStorages{serverSession};
    ServerChestsManager serverChests{serverSession};
    ServerDebrisManager serverDebris{serverSession};
    ServerPartDamageManager serverPartDamage{serverSession};
    ServerTownsManager serverTowns{serverSession};
    std::function<void(const ScriptRun&)> personalRunHandler;
    std::function<void(const std::string&)> levelActivationHandler;
    std::function<void(const SceneListener::Events::ObservedFire&)> personalObservedHandler;
};
