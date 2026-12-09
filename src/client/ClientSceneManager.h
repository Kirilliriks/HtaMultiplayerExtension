// ClientSceneManager.h
//
// A client's scene (SceneManager): while connected its triggers still fire, but their scripts do not run
// (SceneListener blocks them); only the triggers the server ran run their scripts, in the server's order, from the
// game's own trigger files - cutscenes, music and camera play as in single player. The vehicles the server's script
// created may be created by its script too, so it gets real objects at once; ClientWorldVehiclesManager then takes
// them over by name as the copies of the server's vehicles, instead of creating copies of its own. The server's scene
// events come in their order and each goes to what applies it here (the parts' managers, the handlers below).
// A personal trigger (configuration/TriggersMap) is one player's own: a client's game that fires it asks the server
// (RequestPersonalTrigger, at most every PersonalAskSeconds until the server's run of it comes).

#pragma once

#include "client/ClientChestsManager.h"
#include "client/ClientDebrisManager.h"
#include "client/ClientPartDamageManager.h"
#include "client/ClientQuestsManager.h"
#include "client/ClientRelationsManager.h"
#include "client/ClientSession.h"
#include "client/ClientStoryStateManager.h"
#include "client/ClientTownShopsManager.h"
#include "client/ClientTownStoragesManager.h"
#include "client/ClientTownsManager.h"
#include "client/ClientWorldObjectsManager.h"
#include "multiplayer/SceneManager.h"

#include <deque>
#include <functional>
#include <map>

class ClientSceneManager final : public SceneManager
{
public:
    explicit ClientSceneManager(ClientSession& session)
        : SceneManager(session, {clientQuests, clientStory, clientRelations, clientWorldObjects, clientShops, clientStorages,
                                 clientChests, clientDebris, clientPartDamage, clientTowns}),
          clientSession(session)
    {
    }

    // What takes the server's dialog lines (SceneEvent DialogLine), in their order.
    using DialogLineHandler = std::function<void(const SceneDialogLine& line)>;
    void SetDialogLineHandler(DialogLineHandler handler) { dialogLineHandler = std::move(handler); }
    // What takes the server's town jobs (SceneEvent TownJobs), in their order.
    using TownJobsHandler = std::function<void(const SceneEvents::TownJobs& sceneEvent, double now)>;
    void SetTownJobsHandler(TownJobsHandler handler) { townJobsHandler = std::move(handler); }
    // What skips the shared cutscene when the server did (SceneEvent CinematicSkipped), after the server's scripts
    // before it ran here.
    using CinematicSkipHandler = std::function<void()>;
    void SetCinematicSkipHandler(CinematicSkipHandler handler) { cinematicSkipHandler = std::move(handler); }
    // What hides the players' trucks the server hid in its shared cutscene, shows the rest (SceneEvent
    // CinematicTrucks; none hidden: every truck shown), after the server's scripts before it ran here.
    using CinematicTrucksHandler = std::function<void(const std::vector<std::uint8_t>& hiddenPlayerIds)>;
    void SetCinematicTrucksHandler(CinematicTrucksHandler handler) { cinematicTrucksHandler = std::move(handler); }
    // The players' trucks the server hides inside its towns (SceneEvent TownTrucks).
    using TownTrucksHandler = std::function<void(const std::vector<std::uint8_t>& hiddenPlayerIds)>;
    void SetTownTrucksHandler(TownTrucksHandler handler) { townTrucksHandler = std::move(handler); }
    // Every player whose truck is inside a town, and the town (SceneEvent TownPlayers).
    using TownPlayersHandler = std::function<void(const std::vector<SceneTownWait>& players)>;
    void SetTownPlayersHandler(TownPlayersHandler handler) { townPlayersHandler = std::move(handler); }
    // The server's turrets that changed, or all of them on entering its level (SceneEvent StaticAutoGuns), in the
    // scene events' order (after the scene objects: a barricade's turret is there).
    using StaticAutoGunsHandler = std::function<void(const std::vector<StaticAutoGunState>& turrets)>;
    void SetStaticAutoGunsHandler(StaticAutoGunsHandler handler) { staticAutoGunsHandler = std::move(handler); }
    // The server's boss objects that appeared or went, or all of them on entering its level (SceneEvent BossObjects),
    // after the scripts before them ran here (a boss a script made is here then); the damage they took (BossDamages).
    using BossObjectsHandler = std::function<void(const SceneEvents::BossObjects& sceneEvent)>;
    void SetBossObjectsHandler(BossObjectsHandler handler) { bossObjectsHandler = std::move(handler); }
    using BossDamagesHandler = std::function<void(const SceneEvents::BossDamages& sceneEvent)>;
    void SetBossDamagesHandler(BossDamagesHandler handler) { bossDamagesHandler = std::move(handler); }
    // The actions their parts' models played (BossActions).
    using BossActionsHandler = std::function<void(const SceneEvents::BossActions& sceneEvent)>;
    void SetBossActionsHandler(BossActionsHandler handler) { bossActionsHandler = std::move(handler); }
    // Their progress, what their health bar shows (BossProgress).
    using BossProgressHandler = std::function<void(const SceneEvents::BossProgress& sceneEvent)>;
    void SetBossProgressHandler(BossProgressHandler handler) { bossProgressHandler = std::move(handler); }
    // The load a boss's arm holds (BossArmHold).
    using BossArmHoldHandler = std::function<void(const SceneEvents::BossArmHold& sceneEvent)>;
    void SetBossArmHoldHandler(BossArmHoldHandler handler) { bossArmHoldHandler = std::move(handler); }
    // The players whose trucks are ghosts at the server's towns (SceneEvent TownGhosts).
    using TownGhostsHandler = std::function<void(const std::vector<std::uint8_t>& playerIds)>;
    void SetTownGhostsHandler(TownGhostsHandler handler) { townGhostsHandler = std::move(handler); }
    // The players who do not control their trucks now (SceneEvent PlayerControls), after the server's scripts before
    // it ran here.
    using PlayerControlsHandler = std::function<void(const std::vector<ScenePlayerControl>& withoutControl)>;
    void SetPlayerControlsHandler(PlayerControlsHandler handler) { playerControlsHandler = std::move(handler); }
    // The clients waiting in the level for a truck and why (SceneEvent SpawnWaits).
    void SetSpawnWaitsHandler(PlayerControlsHandler handler) { spawnWaitsHandler = std::move(handler); }
    // A chat line of the server's (SceneEvent ChatNotice).
    void SetChatNoticeHandler(std::function<void(const SceneNotice& notice)> handler) { chatNoticeHandler = std::move(handler); }
    // A chat line the server sent this player alone (SceneEvent PrivateNotice).
    void SetPrivateNoticeHandler(std::function<void(const SceneNotice& notice)> handler)
    {
        privateNoticeHandler = std::move(handler);
    }

    // The level just loaded (after ForgetAll) is the server's: none of its own scripts runs, from its first trigger
    // update on - not even the intro a fresh level starts with (the server may play a save that is past it).
    void StartServerLevel();
    // The vehicles a server's script created that this game's run of the same script is about to create (not run
    // yet).
    std::set<std::string> GetAwaitedVehicleNames() const;

    ClientTownStoragesManager& GetClientStorages() { return clientStorages; }
    ClientTownShopsManager& GetClientShops() { return clientShops; }
    ClientChestsManager& GetClientChests() { return clientChests; }
    ClientDebrisManager& GetClientDebris() { return clientDebris; }
    ClientTownsManager& GetClientTowns() { return clientTowns; }

    void ForgetAll() override;

private:
    // A server's script this game was asked to run (SceneListener::Run) and has not run yet.
    struct AwaitedRun
    {
        std::vector<std::string> vehicleNames;
        double requestTime = 0.0;
    };

    void StartRole() override;
    void UpdateRole(double now) override;
    void UpdateClient(double now);
    void RunServerEvents(double now);
    void RunServerScript(const SceneEvents::Script& sceneEvent, double now);

    ClientSession& clientSession;
    ClientQuestsManager clientQuests{clientSession};
    ClientStoryStateManager clientStory{clientSession};
    ClientRelationsManager clientRelations{clientSession};
    ClientWorldObjectsManager clientWorldObjects{clientSession};
    ClientTownShopsManager clientShops{clientSession};
    ClientTownStoragesManager clientStorages{clientSession};
    ClientChestsManager clientChests{clientSession};
    ClientDebrisManager clientDebris{clientSession};
    ClientPartDamageManager clientPartDamage{clientSession};
    ClientTownsManager clientTowns{clientSession};
    DialogLineHandler dialogLineHandler;
    TownJobsHandler townJobsHandler;
    CinematicSkipHandler cinematicSkipHandler;
    CinematicTrucksHandler cinematicTrucksHandler;
    PlayerControlsHandler playerControlsHandler;
    PlayerControlsHandler spawnWaitsHandler;
    std::function<void(const SceneNotice&)> chatNoticeHandler;
    std::function<void(const SceneNotice&)> privateNoticeHandler;
    TownTrucksHandler townTrucksHandler;
    TownPlayersHandler townPlayersHandler;
    StaticAutoGunsHandler staticAutoGunsHandler;
    BossObjectsHandler bossObjectsHandler;
    BossDamagesHandler bossDamagesHandler;
    BossActionsHandler bossActionsHandler;
    BossProgressHandler bossProgressHandler;
    BossArmHoldHandler bossArmHoldHandler;
    TownGhostsHandler townGhostsHandler;
    std::deque<SceneEvent> serverEvents;           // received, not handed to their triggers yet
    std::vector<SceneObject> serverObjects;        // the parts of the server's scene objects so far
    std::map<std::string, AwaitedRun> awaitedRuns;  // by trigger name
    std::map<std::string, double> askedPersonalRuns;  // the own personal triggers asked of the server: when
};
