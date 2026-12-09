// GameMode.cpp - the mode's start and end, its level's load and its tick; the rest by topic in
// GameModeConnection, ...ServerFollow, ...Trucks, ...Game and ...Status.cpp.

#include "multiplayer/modes/GameMode.h"

#include "EngineProtocol.h"
#include "configuration/TriggersMap.h"
#include "data/VehiclePrototypes.h"
#include "multiplayer/AdminCommands.h"
#include "multiplayer/SceneObjects.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "listeners/PersonalScriptRuns.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"
#include "objects/EnginePrototype.h"
#include "objects/GameDataOverrideSystem.h"
#include "objects/EngineRadar.h"

#include "debug/MultiplayerExtensionOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <ctime>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

namespace
{
    constexpr double StatusLogIntervalSeconds = 10.0;
    // the ImGui window's status is built anew this often at most (its Lua reads cost every game, the window shown
    // or not)
    constexpr double OverlayStatusSeconds = 0.2;
}


double GameMode::GetSecondsSinceStart() const
{
    return std::chrono::duration<double>(std::chrono::steady_clock::now() - startTime).count();
}

GameMode::GameMode(Session& roleSession, const RoleManagers& managers)
    : session(roleSession),
      navPointsManager(managers.navPoints),
      exploredMapManager(managers.exploredMap),
      townPricesManager(managers.townPrices),
      staticAutoGunsManager(managers.staticAutoGuns),
      bossesManager(managers.bosses),
      cinematicsManager(managers.cinematics),
      votingManager(managers.voting),
      playerControls(managers.playerControls),
      townDealsManager(managers.townDeals),
      inventoryManager(managers.inventory),
      rewardsManager(managers.rewards),
      townJobsManager(managers.townJobs),
      dialogsManager(managers.dialogs),
      shotsManager(managers.shots),
      worldVehiclesManager(managers.worldVehicles),
      vehiclesManager(managers.vehicles),
      sceneManager(managers.scene)
{
}

bool GameMode::Start(const MultiplayerExtensionConfiguration& newConfiguration, const Context& context)
{
    if (!StartModeEvents())
    {
        return false;
    }
    configuration = newConfiguration;
    moduleVersion = context.moduleVersion;
    overlay = context.overlay;
    LoadGameData();
    started = true;
    SetUpSessionHandlers();
    StartMenu();
    // from here on every listener is the co-op's game (sessionListeners), the level's tick first
    sessionListeners.Open();
    if (!RegisterListener<&GameMode::OnLevelTick>())
    {
        Log::Write("co-op module disabled: the level tick is not available");
        return false;  // (the extension drops the mode: what it started goes with it)
    }
    // the co-op's systems, in this order: each registers its listeners as it starts (their events come in it)
    StartSceneSync();
    StartPlayerSystems();
    StartStorySystems(context);
    StartTowns();
    StartRewardsAndJobs();
    RegisterGameListeners();
    StartWorldVehicles();
    StartRole(context);
    sessionListeners.Close();
    session.SetStartedHandler(
        [this](bool sessionStarted)
        {
            sessionListeners.SetEnabled(sessionStarted);
            OnSessionStartedRole(sessionStarted);
            Log::Write("co-op listeners {}", sessionStarted ? "on: a session runs" : "off: the game plays alone");
        });
    sessionListeners.SetEnabled(session.IsStarted());
    // last: a connection at start (auto-connect) resets every manager, so all of them are started
    StartNetwork();
    PublishOverlayStatus(false, VehicleSnapshot{});
    return true;
}

// The level's load and the frame's tasks, which every co-op mode needs: false (logged) without them.
bool GameMode::StartModeEvents()
{
    // (the level's load is followed without a session too: a session started from the main menu knows whether a
    // level plays)
    if (!RegisterListener<&GameMode::OnLevelLoaded>())
    {
        Log::Write("co-op module disabled: the level's load is not available");
        return false;
    }
    if (!scheduler.Start())
    {
        Log::Write("co-op module disabled: the frame event is not available");
        UnregisterListeners();
        return false;
    }
    scheduler.RunEvery(StatusLogIntervalSeconds, [this] { WriteStatus(); });
    scheduler.RunEvery(1.0, [this] { SendServerStats(); });
    return true;
}

// What the co-op reads of the game's files: the vehicle part slots, and its own map of the levels' triggers.
void GameMode::LoadGameData()
{
    std::string prototypesError;
    if (!VehiclePrototypes::Load(EngineProtocol::GetGameDirectory(), prototypesError))
    {
        Log::Write("vehicle part slots not read ({}); the trucks' parts are not copied", prototypesError);
    }
    std::string triggersError;
    if (!TriggersMap::Load(EngineProtocol::GetDataDirectory() / GameDataOverrideSystem::FolderName / TriggersMap::FileName,
                           triggersError))
    {
        Log::Write("triggers map not read ({}): every trigger is the session's", triggersError);
    }
}

// What the session tells this game: its changes, the chat, an admin's command, a script's move of a player's
// truck, the players' puppets, the AFK players and the admins' truck states; and this game's prototypes.
void GameMode::SetUpSessionHandlers()
{
    session.SetStateHandler([this] { RequestRefresh(); });
    session.SetChatHandler([this](const ChatLine& line) { ShowChatLine(line); });
    // A script moved a player's truck here (a cutscene's start place): its player's game runs the same script later,
    // so what that game sent before it is older than the move and would put the truck back (into what the script
    // placed there meanwhile, e.g. Lisa's car).
    SceneListener::SetMovedTruckHandler(
        [this](int truckId, bool personal, const Vector3& from)
        {
            if (const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(truckId))
            {
                const double now = GetSecondsSinceStart();
                OnScriptMovedTruck(*playerId, now, personal, from);
                vehiclesManager.HoldUntilNewState(*playerId, now);
                Log::Write("scene: a script moved player {}'s truck: it waits there for a state made after it", *playerId);
            }
        });
    session.SetAdminCommandHandler([this](const NetworkProtocol::AdminCommand& command) { RunAdminCommand(command); });
    vehiclesManager.SetPuppetsChangedHandler(
        [this]
        {
            // the caravans and vagabonds that leave unseen once the player's truck is far wait for every
            // player's truck (the game's player truck here is only one of them)
            std::vector<int> truckIds;
            for (const PlayerId playerId : session.GetPlayerIds())
            {
                if (const int truckId = vehiclesManager.FindPuppetObjectId(playerId); truckId >= 0)
                {
                    truckIds.push_back(truckId);
                }
            }
            EngineGame::SetMoveOutWatchers(truckIds);
            RequestRefresh();
        });
    session.SetAfkHandler([this](PlayerId playerId, bool afk) { OnAfkChanged(playerId, afk); });
    session.SetAdminTruckStatesHandler([this] { ApplyGhosts(); });
    session.SetPrototypeNamesSource([]
    {
        std::vector<std::string> names;
        for (int prototypeId = 0, count = EnginePrototype::GetCount(); prototypeId < count; ++prototypeId)
        {
            names.emplace_back(EnginePrototype::GetName(prototypeId));
        }
        return names;
    });
}

// The main menu's Multiplayer button with its windows (the destroyed and spectating windows' actions too).
void GameMode::StartMenu()
{
    MultiplayerMenu::Actions menuActions;
    menuActions.spectate = [this](int step) { StepSpectated(step); };
    menuActions.switchSpectatorCamera = [this]()
    {
        spectatorFollowsView = !spectatorFollowsView;
        Log::Write("spectating: the camera {}", spectatorFollowsView ? "looks where the watched player looks"
                                                                     : "turns with the mouse (free view)");
        RequestRefresh();
    };
    AddMenuActions(menuActions);
    menuActions.windowsChanged = [this] { RequestRefresh(); };
    if (!menu.Start(EngineProtocol::GetDataDirectory(), configuration.port, std::move(menuActions), scheduler))
    {
        Log::Write("hosting and connecting not available (no menu)");
    }
}

// The puppets kept the other games' (their looks, the AI kept off them) and the host's scene: its scripts, its
// world, its debris and part damage (a client: copies of them).
void GameMode::StartSceneSync()
{
    if (!appearanceListener.Start())
    {
        Log::Write("truck appearances NOT sent (no VehicleAppearanceEvent)");
    }
    if (!puppetListener.Start())
    {
        Log::Write("puppets NOT fully protected from the AI (driving orders, team decisions)");
    }
    if (!sceneManager.Start())
    {
        Log::Write("scene scripts NOT run by the host only (every game runs its own)");
    }
    else
    {
        sceneStarted = true;
        // the players' puppets are on their story's side (the caravan's)
        vehiclesManager.SetStorySideFunction(
            [this](PlayerId playerId)
            {
                const StoryWalker* const story = storyManager.FindStory(playerId);
                return story != nullptr ? story->GetSide() : GetCaravan().GetSide();
            });
        GetCaravan();  // a co-op game's story is the caravan's (its book)
        const auto shareVehicle = [this](int objectId)
        { return worldVehiclesManager.ShareVehicle(objectId, vehiclesManager); };
        const auto findVehicle = [this](const SharedVehicleReference& reference)
        { return worldVehiclesManager.FindSharedVehicle(reference, session.GetLocalPlayerId(), vehiclesManager); };
        sceneManager.GetDebris().SetVehicles(shareVehicle, findVehicle);
        sceneManager.GetPartDamage().SetVehicles(shareVehicle, findVehicle);
        worldVehiclesManager.SetDetailedLogs(configuration.detailedLogs);
        // wrecks and debris stay while a player's truck is near ([server] debris-removal)
        keepNearPlayers = {};
        if (configuration.debrisRemoval == MultiplayerExtensionConfiguration::DebrisRemoval::WhenNotVisible)
        {
            keepNearPlayers = [this, distance = static_cast<float>(configuration.debrisKeepDistance)](const Vector3& place)
            {
                for (const PlayerId playerId : session.GetPlayerIds())
                {
                    const WrappedPlayerVehicle* const truck = vehiclesManager.FindPuppet(playerId);
                    Vector3 position;
                    if (truck != nullptr && truck->GetEngineVehicle() != nullptr && truck->GetPosition(position) &&
                        (position - place).Length() <= distance)
                    {
                        return true;
                    }
                }
                return false;
            };
        }
    }
}

// What a player's game does through the host: the inventory, the town deals, the nav point, the shots, the
// explored map and the towns' prices.
void GameMode::StartPlayerSystems()
{
    if (!inventoryManager.Start())
    {
        Log::Write("loot chests: a client takes them in its own game (not through the host)");
    }
    if (!townDealsManager.Start(vehiclesManager))
    {
        Log::Write("towns: a client's deals in a town (its workshop, its shop) are not checked by the host");
    }
    // every member sees a shared talk in its own talk window, which pauses its game as the
    // speaker's: nobody drives or fights while the story is told
    if (!navPointsManager.Start(storyManager, configuration.sharedNavPoint))
    {
        Log::Write("nav points: each player's nav point is its own (the nav point event is not available)");
    }
    shotsManager.SetDetailedLogs(configuration.detailedLogs);
    sceneManager.GetTowns().SetDetailedLogs(configuration.detailedLogs);
    shotsStarted = shotsManager.Start(worldVehiclesManager, vehiclesManager);
    if (!shotsStarted)
    {
        Log::Write("shots: every game fires its own guns' shots (no GunShotEvent)");
    }
    if (!exploredMapManager.Start())
    {
        Log::Write("explored map: each game keeps its own (the map's squares are not available)");
    }
    if (!townPricesManager.Start())
    {
        Log::Write("town prices: each game keeps its own towns' prices for the map (the event is not available)");
    }
}

// The story told together: the talks with npcs, the votes, the cutscenes and who controls each truck.
void GameMode::StartStorySystems(const Context& context)
{
    dialogsStarted = dialogsManager.Start(storyManager, scheduler);
    if (!dialogsStarted)
    {
        Log::Write("dialogs: every game talks with npcs on its own (no story teller lock)");
    }
    if (!votingManager.Start(storyManager, scheduler, EngineProtocol::GetDataDirectory(), context.toolsTab))
    {
        Log::Write("votes: the vote popup has no keys (its buttons only)");
    }
    cinematicsStarted = cinematicsManager.Start(storyManager, votingManager, scheduler);
    cinematicsManager.SetTrucks([this](PlayerId playerId) { return FindPlayerTruckId(playerId); });
    playerControls.Start(storyManager, scheduler);
}

// The towns' hidden trucks, ghosts and players.
void GameMode::StartTowns()
{
    sceneManager.GetTowns().SetHiddenTrucksHandler([this](const std::vector<PlayerId>& hiddenPlayerIds)
                                                   { HideTownTrucks(hiddenPlayerIds); });
    // (the destroyed window's Respawn names the story teller's town)
    sceneManager.GetTowns().SetTownPlayersHandler([this]
    {
        OnTownPlayersChanged();
        RequestRefresh();
        PuppetListener::SetRadioSilent(!sceneManager.GetTowns().GetPlayerTown(session.GetLocalPlayerId()).empty());
    });
    sceneManager.GetTowns().SetGhostsHandler([this](const std::vector<PlayerId>& ghostPlayerIds)
                                             { SetTownGhosts(ghostPlayerIds); });
    cinematicsManager.SetKeepHidden(
        [this](int truckId)
        {
            return townHiddenTruckIds.contains(truckId) || IsHiddenLevelTruck(truckId);
        });
    cinematicsManager.SetKeepGhost([this](int truckId) { return townGhostTruckIds.contains(truckId); });
    // a hidden player's puppet made anew (a new truck, a respawn) is hidden too
    vehiclesManager.SetPuppetCreatedHandler([this](PlayerId playerId)
    {
        cinematicsManager.OnTruckAdded();
        if (std::ranges::find(townHiddenPlayerIds, playerId) != townHiddenPlayerIds.end())
        {
            HideTownTrucks(townHiddenPlayerIds);
        }
        if (std::ranges::find(townGhostPlayerIds, playerId) != townGhostPlayerIds.end() || session.IsPlayerAfk(playerId) ||
            session.IsPlayerInvincible(playerId) || session.HasPlayerNoCollision(playerId))
        {
            ApplyGhosts();
        }
    });
}

// What the story's talks and the towns' jobs give: every member of the story walker gets its own.
void GameMode::StartRewardsAndJobs()
{
    if (rewardsManager.Start(storyManager, vehiclesManager, scheduler))
    {
        dialogsManager.SetStoryScriptObserver(
            [this](PlayerId speakerId, bool before)
            { before ? rewardsManager.BeginStory(speakerId) : rewardsManager.EndStory(); });
    }
    if (townJobsManager.Start(storyManager, rewardsManager, scheduler))
    {
        townJobsStarted = true;
        townJobsManager.SetVehicles(
            [this](int objectId) { return worldVehiclesManager.ShareVehicle(objectId, vehiclesManager); },
            [this](const SharedVehicleReference& reference)
            { return worldVehiclesManager.FindSharedVehicle(reference, session.GetLocalPlayerId(), vehiclesManager); },
            // host: the clients' puppets
            [this](const StoryWalker& walker)
            {
                std::vector<std::int32_t> trucks;
                for (const PlayerId memberId : walker.GetMembers())
                {
                    const int truckId = vehiclesManager.FindPuppetObjectId(memberId);
                    if (truckId >= 0)
                    {
                        trucks.push_back(truckId);
                    }
                }
                return trucks;
            });
    }
}

// The game's events the co-op follows apart from its systems: saves, aims, deaths, damage, weather, game time,
// input, pauses, cutscenes and map exits.
void GameMode::RegisterGameListeners()
{
    if (!RegisterListener<&GameMode::OnGameSaving>() || !RegisterListener<&GameMode::OnGameSaved>())
    {
        Log::Write("co-op save NOT available: the other players' trucks may be saved with the game");
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (!RegisterListener<&GameMode::OnGunFiringStarted>())
    {
        Log::Write("diagnostic: who starts the trucks' guns firing is not known (the event is not available)");
    }
#endif
    if (!RegisterListener<&GameMode::OnVehicleAimStarted>() ||
        !RegisterListener<&GameMode::OnVehicleAimStopped>())
    {
        Log::Write("aim target NOT known: the health of what the player aims at follows the host's at once");
    }
    if (!RegisterListener<&GameMode::OnPlayerVehicleDestroyed>())
    {
        Log::Write("the game's own death screen shows when the player's truck is destroyed (no spectating)");
    }
    if (!RegisterListener<&GameMode::OnVehicleDamage>())
    {
        Log::Write("hits on a client NOT blocked: health there jumps until the host's arrives");
    }
    if (!RegisterListener<&GameMode::OnVehicleModifierDropped>())
    {
        Log::Write("a vehicle without its CHASSIS part is NOT reported (no VehicleModifierDroppedEvent)");
    }
    weatherEventKnown = RegisterListener<&GameMode::OnWeatherApplied>();
    if (!weatherEventKnown)
    {
        Log::Write("weather and part of the day read every tick (no WeatherAppliedEvent)");
    }
    gameTimeEventKnown = RegisterListener<&GameMode::OnGameTimeChanged>();
    if (!gameTimeEventKnown)
    {
        Log::Write("game time jumps seen by the host every tick; a client's own (its cinematics) NOT corrected "
                   "(no GameTimeChangedEvent)");
    }
    if (!RegisterListener<&GameMode::OnMouseInput>())
    {
        Log::Write("a spectator's camera does NOT turn with the left mouse button");
    }
    if (!RegisterListener<&GameMode::OnGamePause>())
    {
        Log::Write("the own truck does NOT brake behind the game's menus and panels");
    }
    if (!RegisterListener<&GameMode::OnCinematic>() || !RegisterListener<&GameMode::OnVehicleSpawned>())
    {
        Log::Write("a client's place may wait for another change after a cutscene (no CinematicEvent or VehicleSpawnedEvent)");
    }
    if (!RegisterListener<&GameMode::OnPassToMap>())
    {
        Log::Write("a client's own map exits load their level (no PassToMapEvent): the host's comes again after it");
    }
}

// The level's world vehicles ([test] world-vehicles) and turrets: the host's in every game.
void GameMode::StartWorldVehicles()
{
    if (configuration.worldVehiclesEnabled)
    {
        worldVehiclesRunning = worldVehiclesManager.Start();
        if (!worldVehiclesRunning)
        {
            Log::Write("world vehicles NOT synchronized");
        }
    }
    staticAutoGunsRunning = staticAutoGunsManager.Start();
    bossesRunning = bossesManager.Start();
}

void GameMode::Stop()
{
    SetSyncInspector(false);
    EngineGame::SetPlayerFuelBurn(true);
    EngineGame::SetCinematicLineSkip(true);
    EngineGame::SetCinematicEndHeld(false);
    if (started)
    {
        StopRole();
        started = false;
    }
    SceneListener::SetMessageBoxAsker({});
    PersonalScriptRuns::SetPlayerMainReader({});
    PersonalScriptRuns::SetMoneyWriter({});
    SceneListener::SetMovedTruckHandler({});
    UpdateGamePause();
    WorldVehiclesListener::BlockVehicleCreation(false, 0);
    EngineGame::SetTownStoragesFilledByGame(true);
    SetStoryVehicle(-1);
    Log::Write("co-op stopped after {} ticks", tickCount);
}

void GameMode::OnLevelLoaded(const LevelLoadedEvent& event)
{
    // (co-op: a game played alone keeps the game's own camera across a load)
    if (session.IsStarted() && EngineGame::ResetTownCameraMode())
    {
        Log::Write("camera: the town's mode was left from before this level: back to driving");
    }
    playerControls.SetOwnCutscene(false);  // a cutscene the level's unload cut off ends without its event
    const bool leftLevel = levelPlayed;
    levelPlayed = !EngineGame::IsMainMenuLevel(event.levelName);
    levelTicking = false;
    OnLevelLoadedEarly();
    RequestRefresh();
    levelName = event.levelName;
    TriggersMap::SetLevel(levelName);
    Log::Write("level '{}' loaded{}", event.levelName, levelPlayed ? "" : " (main menu: co-op paused)");
    ForgetRemoteGame();
    votingManager.SetLevelShown(levelPlayed);
    // what the new level's world shows when its set-up applied the weather before this event
    appliedWeather = EngineGame::GetWeather();
    appliedDayTime = EngineGame::GetDayTime();
    aimedObjectId = -1;  // the trucks of the level before are gone
    // (object ids start again with every level)
    EngineGame::SetCameraVehicle(-1);
    EngineGame::ClearTargetInfoObject();
    SetStoryVehicle(-1);  // the new level's player has its own truck
    spectatedPlayerId = -1;
    spectatedObjectId = -1;
    caravanChoiceMade = false;
    scheduler.Cancel(mainMenuQuit);  // whichever level came, the game acted on the quit
    OnLevelLoadedRole(leftLevel);
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    ownGunsLogged = false;
#endif
}

// With another player in the session the world goes on behind every window that would stop it
// (Esc menu, inventory, town, talks, message boxes) and F8: the others play in it. Alone, the
// game pauses as it always did.
void GameMode::UpdateGamePause()
{
    const bool allowed = !(started && session.IsConnected());
    if (allowed != gamePauseAllowed)
    {
        gamePauseAllowed = allowed;  // once per change, also when it failed (logged)
        EngineGame::SetPauseAllowed(allowed);
    }
}

void GameMode::RequestRefresh()
{
    if (!scheduler.IsScheduled(refreshTask))
    {
        refreshTask = scheduler.RunNextFrame([this] { Refresh(); });
    }
}

void GameMode::Refresh()
{
    UpdateGamePause();
    if (!started)
    {
        return;
    }
    if (const bool enabled = session.IsSyncInspectorEnabled(); enabled != static_cast<bool>(syncInspector))
    {
        SetSyncInspector(enabled);
    }
    // a shared cutscene's pace is the host's; a game played alone keeps the key
    EngineGame::SetCinematicLineSkip(!session.IsStarted());
    if (!session.IsConnected())
    {
        cinematicsManager.ReleaseEnd();
    }
    if (!RefreshSession())
    {
        return;
    }
    UpdateCaravan();
    if (levelTicking)
    {
        RefreshLevel();
        vehiclesManager.SetDestroyedPlayers(FindDestroyedPlayerTrucks());
        ShowSpawnWait();
        UpdateSpectating();
        UpdateStoryTeller();
        UpdateCaravanColors();
    }
    ShowConnection();  // (the menu's dialogs last: one may run the game's loop until it is closed)
    ShowLives();
    ShowLobby();
}

void GameMode::OnLevelTick(const LevelTickEvent& event)
{
    if (!started)
    {
        return;
    }
    const double now = GetSecondsSinceStart();
    const std::set<int> changedAppearances = appearanceListener.TakeChanged();
    if (!levelPlayed || !LuaScript::IsAvailable())
    {
        // the main menu's scene: connecting from the server list goes on, without a truck
        session.Update(now, nullptr);
        return;
    }
    if (syncInspector)
    {
        syncInspector->Update(now);
    }
    if (!levelTicking)
    {
        levelTicking = true;  // the level's Lua runs: what the refresh shows in a level
        OnLevelTicking();
        RequestRefresh();
    }
    ++tickCount;
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    // a long gap between ticks means the game hitched (long frame)
    if (lastTickTime > 0.0 && now - lastTickTime > 0.12)
    {
        Log::Write("diagnostic: {:.0f} ms since the last tick", (now - lastTickTime) * 1000.0);
    }
    lastTickTime = now;
#endif

    VehicleSnapshot localVehicle;
    const bool hasLocalVehicle = ReadOwnTruck(localVehicle, now);
    FollowSpectatedView();
    session.Update(now, hasLocalVehicle ? &localVehicle : nullptr);
    TickAfterSession(hasLocalVehicle, now);
    shotsManager.Update(now);
    vehiclesManager.Synchronize(now);
    UpdateVoice(hasLocalVehicle ? &localVehicle.position : nullptr, now);
    inventoryManager.Update(vehiclesManager, changedAppearances, now);
    TickAfterTrucks();
    UpdateSpectatorTargetInfo();  // the cursor moves every frame
    RunOverlayRequests(hasLocalVehicle ? &localVehicle : nullptr);
    sceneManager.Update(now);
    townDealsManager.Update([this](float health) { OnOwnRepairUndone(health); });
    if (worldVehiclesRunning)
    {
        worldVehiclesManager.Update(WorldVehiclesListener::TakeEvents(), changedAppearances, vehiclesManager, now);
    }
    if (staticAutoGunsRunning)
    {
        staticAutoGunsManager.Update(worldVehiclesManager, vehiclesManager, event.deltaTime, now);
    }
    if (bossesRunning)
    {
        bossesManager.Update(now);
    }

    TickEnd(hasLocalVehicle ? &localVehicle : nullptr, now);
    if (now >= nextOverlayStatusTime)
    {
        nextOverlayStatusTime = now + OverlayStatusSeconds;
        PublishOverlayStatus(hasLocalVehicle, localVehicle);
    }
}

// The game's pausing windows (the Esc menu, the inventory, journal, map and town panel, talks,
// message boxes) stop the world only alone (UpdateGamePause): in co-op the own truck stops behind
// them (PlayerControls), but not behind the Esc menu: it drives on as its player left it. The game pauses as a
// window's show begins, before the window is put on the screen (the UI manager's Show calls on-window-shown before
// it adds the window to the root window), so which window paused is read at the next frame's start; the frames go
// on inside a modal window. The menu is modal: a pausing window opened before it keeps its pause (no event).
void GameMode::OnGamePause(const GamePauseEvent& event)
{
    ownPauseRequested = event.paused != 0;
    if (!ownPauseRequested)
    {
        playerControls.SetOwnWindowOpen(false);
        return;
    }
    if (!scheduler.IsScheduled(ownPauseTask))
    {
        ownPauseTask = scheduler.RunNextFrame(
            [this] { playerControls.SetOwnWindowOpen(ownPauseRequested && !EngineUserInterface::IsGameMenuShown()); });
    }
}

void GameMode::OnAfkChanged([[maybe_unused]] PlayerId playerId, [[maybe_unused]] bool afk)
{
    ApplyGhosts();
}
