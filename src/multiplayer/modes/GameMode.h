// GameMode.h
//
// The kind of multiplayer game this game plays, in its role: a player's game is a ClientMode (it connects to a
// server), the dedicated server (hta.exe -mode=coop) a ServerMode - CoopMode for [multiplayer-mode] mode = "coop",
// the story together; OpenWorldMode for "server", a free game on a server (not implemented yet). MultiplayerExtension
// starts the mode of its role and settings; a mode registers its own listeners (it is an EngineListener) and runs
// until the extension stops.
//
// GameMode holds the co-op logic: what both roles run, and (until it is moved into the role's mode) what one role
// runs, the other's session never started.
//
// Every level tick (LevelTickEvent: every frame of a level, not the main menu's scene) it reads
// the local truck, exchanges states with the other players (Session over UDP)
// and drives one puppet truck per other player (VehiclesManager). The host's world vehicles
// (WorldVehiclesManager) and scene scripts (SceneManager) go to the clients.
//
// A game plays alone until the player chooses in the main menu's "Multiplayer" button
// (MultiplayerMenu): Host Cooperative (a new game or a saved one) starts a dedicated server on this
// PC (CoopServerProcess: hta.exe -mode=coop, which hosts on the co-op port) and connects to it with
// the server's key: the host role is its player's; Connect makes it a server's client. The main menu's
// own New Game and Load Game play alone again. Only a dedicated server hosts (StartHosting).
// The client loads the host's level fresh and waits there until the host's UserJoinQueue gives
// it a place next to the host; it then gets a truck like the host's at that place. The host's
// saves leave the other players' trucks out; they go to the co-op save next to it (CoopSave).
//
// The host decides when a player's truck is destroyed (its own: PlayerVehicleDestroyedEvent; a
// client's: its puppet, VehiclesManager); the game's own death (the fly-around, the death menu)
// is blocked. A player without a truck watches a living teammate (the driving camera follows
// that truck) and may respawn at the last save ("Your truck got destroyed"); once every truck is
// destroyed, "Your caravan got destroyed": the host starts a new game, loads a save (the
// players join it) or closes the server, the clients wait for that.
//
// The caravan (multiplayer/Caravan: the party) is founded by the host when it starts hosting, with the
// host as its leader; every player of the server is a member. The clients follow the host's.
// The leader may give the leadership to another member (HandOverLeadership; a client's goes
// through the host, which decides); a leader that leaves the server: the host leads again.
// The caravan's story teller is the "real player" of the host's level scripts: the host while its
// truck lives, else a random living member, whose truck (its puppet here) the host's game then
// takes as the player's truck (UpdateStoryTeller). The level's Lua is not changed for it.
// The caravan is the game's one story (StoryManager, multiplayer/StoryWalker, GetCaravan): a co-op
// game has one caravan and no loners. Its members vote on what a system of the mod asks them
// (VotingManager: the host counts, every member's game shows the vote popup). A cutscene of the
// story plays in every game; who may skip it is the host's [coop] cinematic-skip
// (CinematicsManager: only the host, or the members' vote); a member whose truck fires one tells
// it until it ends (its truck is the game's player truck meanwhile, nobody is teleported).
// A client's players talk by voice (VoiceChat: push to talk, the host's voice-chat-mode); a
// speaker icon shows above the truck of each player heard (SpeakerMarks, voice-speaker-icon).

#pragma once

#include "multiplayer/CinematicsManager.h"
#include "multiplayer/TriggerZones.h"
#include "multiplayer/PlayerControls.h"
#include "multiplayer/DialogsManager.h"
#include "multiplayer/ExploredMapManager.h"
#include "multiplayer/NavPointsManager.h"
#include "multiplayer/TownPricesManager.h"
#include "multiplayer/ShotsManager.h"
#include "multiplayer/InventoryManager.h"
#include "multiplayer/RewardsManager.h"
#include "multiplayer/TownDealsManager.h"
#include "multiplayer/TownJobsManager.h"
#include "multiplayer/SceneManager.h"
#include "multiplayer/StoryManager.h"
#include "multiplayer/VehiclesManager.h"
#include "multiplayer/VotingManager.h"
#include "multiplayer/BossesManager.h"
#include "multiplayer/StaticAutoGunsManager.h"
#include "multiplayer/WorldVehiclesManager.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/AppearanceListener.h"
#include "listeners/PuppetListener.h"
#include "configuration/MultiplayerExtensionConfiguration.h"
#include "listeners/EngineListener.h"
#include "tools/EngineProtocolScheduler.h"
#include "network/CameraAngles.h"
#include "multiplayer/Session.h"
#include "debug/SyncInspector.h"
#include "debug/MultiplayerExtensionOverlay.h"
#include "network/GnsTransport.h"
#include "network/SteamPlatform.h"
#include "network/VehicleAppearance.h"
#include "ui/ChatWindow.h"
#include "ui/MultiplayerMenu.h"
#include "ui/SpeedometerLines.h"


#include <memory>
#include <chrono>
#include <cstdint>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <tuple>

class MultiplayerToolsTab;

class GameMode : public EngineListener
{
public:
    // What the extension gives a mode when it starts.
    struct Context
    {
        std::string_view moduleVersion;
        MultiplayerToolsTab* toolsTab = nullptr;  // the keys and voice settings in the game's Options (null: the defaults)
        MultiplayerExtensionOverlay* overlay = nullptr;  // the ImGui window (null: not running)
    };

    // False: the mode does not run (multiplayer off).
    virtual bool Start(const MultiplayerExtensionConfiguration& configuration, const Context& context);
    virtual void Stop();

protected:
    // The managers each role has its own kind of: the role's mode owns them (ServerMode, ClientMode) and hands them
    // over as their shared base. They are built after GameMode, whose constructor only keeps the references.
    struct RoleManagers
    {
        NavPointsManager& navPoints;
        ExploredMapManager& exploredMap;
        TownPricesManager& townPrices;
        StaticAutoGunsManager& staticAutoGuns;
        CinematicsManager& cinematics;
        VotingManager& voting;
        PlayerControls& playerControls;
        TownDealsManager& townDeals;
        InventoryManager& inventory;
        RewardsManager& rewards;
        TownJobsManager& townJobs;
        DialogsManager& dialogs;
        ShotsManager& shots;
        WorldVehiclesManager& worldVehicles;
        VehiclesManager& vehicles;
        SceneManager& scene;
        BossesManager& bosses;
    };
    // roleSession: the role's session (ServerSession, ClientSession), a member of the role's mode as its managers are
    GameMode(Session& roleSession, const RoleManagers& managers);

    // The role's part of Start: its session's settings and handlers (the managers are started, the flags below
    // set).
    virtual void StartRole(const Context& context) = 0;
    // The roles' parts of the shared steps, each where the step needs it.
    // Stop, while started: the session's end (and what the role keeps for it: a client's server process).
    virtual void StopRole() = 0;
    // OnLevelLoaded: right after the level's state is reset, and at its end (leftLevel: a played level was left).
    virtual void OnLevelLoadedEarly() {}
    virtual void OnLevelLoadedRole(bool leftLevel) = 0;
    // Refresh: the session's part (false: the refresh ends here - a level loads, the server closes), and the level's.
    virtual bool RefreshSession() = 0;
    virtual void RefreshLevel() {}
    // OnLevelTick: the level's first tick; this game's own truck (false: none - the server has none); after the
    // session's update; after the trucks' (puppets, inventories); at its end (localVehicle: the own truck's state).
    virtual void OnLevelTicking() {}
    virtual bool ReadOwnTruck([[maybe_unused]] VehicleSnapshot& vehicle, [[maybe_unused]] double now) { return false; }
    virtual void TickAfterSession(bool hasLocalVehicle, double now) = 0;
    virtual void TickAfterTrucks() {}
    virtual void TickEnd([[maybe_unused]] const VehicleSnapshot* localVehicle, [[maybe_unused]] double now) {}
    // StartNetwork, after the shared part: a client's joins (Steam, auto-connect), the server's hosting.
    virtual void StartNetworkRole() = 0;
    // Start: the menu's actions only a role has (a player's: connecting, hosting, the caravan's choices).
    virtual void AddMenuActions([[maybe_unused]] MultiplayerMenu::Actions& actions) {}
    // The server list's status line and the menu's connection windows (a client's: joining, the server lost).
    virtual void ShowConnection() {}
    // OnGameSaving, before the game's save (the server: the co-op save's records, the level's truck shown), and
    // OnGameSaved, after it (the server: the co-op save written, the level's truck hidden again).
    virtual void PrepareSave() {}
    virtual void AfterSave([[maybe_unused]] const GameSavedEvent& event) {}
    // OnCinematic: this game's cutscene started, ended or was skipped (storyCutscene: not a town's drive).
    virtual void OnOwnCinematicStarted([[maybe_unused]] bool storyCutscene) {}
    virtual void OnOwnCinematicEnded([[maybe_unused]] bool storyCutscene) {}
    // OnGameTimeChanged: the game's clock jumped to after (the server: its clients get it; a client: asks the
    // server for its time).
    virtual void FollowGameTimeChange([[maybe_unused]] std::int64_t after) {}
    // OnWeatherApplied, after this game's weather and part of the day were read (the server: to the clients; a
    // client: back to the server's).
    virtual void OnWeatherAppliedRole() {}
    // A script of the scenes moved that player's truck here (the server: its States wait for the scene events; a
    // non-personal script's move of the story teller's is the caravan's). personal: a personal trigger's run; from:
    // where the truck stood before.
    virtual void OnScriptMovedTruck([[maybe_unused]] PlayerId playerId, [[maybe_unused]] double now,
                                    [[maybe_unused]] bool personal, [[maybe_unused]] const Vector3& from)
    {
    }
    // That player's truck in this game: a puppet (a client: its own truck for its own player); -1: none.
    virtual int FindPlayerTruckId(PlayerId playerId) const { return vehiclesManager.FindPuppetObjectId(playerId); }
    // The level's own player truck, which the server keeps hidden (it has no player).
    virtual bool IsHiddenLevelTruck([[maybe_unused]] int truckId) const { return false; }
    // The session started or stopped (after the session's listeners were switched).
    virtual void OnSessionStartedRole([[maybe_unused]] bool sessionStarted) {}
    // The caravan as the role keeps it (the server: its members, founded by the host-role player; a client: the
    // server's, gone with it).
    virtual void UpdateCaravan() {}
    // Who tells the story here: the truck the game takes as the player's (the server: the story teller's puppet;
    // a client: the scenes run on its copy of the story teller's truck).
    virtual void UpdateStoryTeller() {}
    // A map exit's script passes the story to another map (the server: the players' trucks recorded for it; a
    // client: blocked, the server's level change brings it there).
    virtual EventResult OnPassToMap([[maybe_unused]] const PassToMapEvent& event) { return EventResult::Continue; }
    // The session ends and the game plays alone (the others are told): the main menu's own New Game / Load Game,
    // a played level left for the main menu.
    virtual void PlayAlone() = 0;
    void ForgetSession();
    // client: the trucks of the other members of this player's caravan in caravan-color on the HUD
    virtual void UpdateCaravanColors() {}
    // The players in the towns changed (a client: its town's players column).
    virtual void OnTownPlayersChanged() {}
    // The caravan changed here (the server: to the clients).
    virtual void SendCaravan() {}
    // A town deal of this game's own truck was undone: the repair's health taken back (a client's).
    virtual void OnOwnRepairUndone([[maybe_unused]] float health) {}
    // Every tick: the own voice to the others, the others' volumes, the speaker icons (a client's).
    virtual void UpdateVoice([[maybe_unused]] const Vector3* ownPosition, [[maybe_unused]] double now) {}
    // The menu's windows of the session: "Your truck got destroyed" / the server view, "Your caravan got
    // destroyed", the lobby's, the spawn wait notice.
    virtual void ShowLives() {}
    virtual void ShowLobby() {}
    virtual void ShowSpawnWait() {}
    // A dedicated server's window: who may show it (ServerView), shown or hidden; its sound's volume (the ImGui
    // window's Info).
    virtual bool MayShowServerView([[maybe_unused]] PlayerId playerId) const { return false; }
    virtual void SetServerViewShown([[maybe_unused]] bool shown) {}
    virtual void SetServerSoundVolume([[maybe_unused]] float amount) {}
    // Once a second: the server's level ticks per second, to its admins.
    virtual void SendServerStats() {}
    // The status line's role part (the server: its players' trucks).
    virtual void WriteRoleStatus() {}
    // The player did something (a key, the mouse): not AFK (a client's).
    virtual void OnPlayerActivity() {}
    // The ImGui window's Reload Scripts: the mod's triggers read again (a client's: only a player's game runs them).
    virtual void ReloadScriptTriggers() {}
    // The ImGui window's test vote of the caravan (the server's: it counts the votes); false: none started.
    virtual bool StartTestVote([[maybe_unused]] VoteThreshold threshold) { return false; }
    // ForgetRemoteGame: the role's own share of the session before (the server: its location travel).
    virtual void ForgetRemoteGameRole() {}
    // RunAdminCommand: a command only this role runs (the server: its debug bots'); true: done.
    virtual bool RunRoleAdminCommand([[maybe_unused]] const NetworkProtocol::AdminCommand& command) { return false; }
    // OnVehicleDamage, after its log: whether this game takes the hit (a client: only its own truck's on world
    // vehicles; the server: every one but those on a player's truck in a town).
    virtual EventResult FilterDamage([[maybe_unused]] VehicleDamageEvent& event) { return EventResult::Continue; }
    // This game's own player truck (a client's; the server's level truck is no player's), and the trucks whose
    // damage the detailed logs tell (a client: its own; the server: its players' puppets).
    virtual bool IsOwnTruck([[maybe_unused]] int objectId) const { return false; }
    virtual bool IsDamageLogged([[maybe_unused]] int objectId) const { return false; }
    // A ghost truck is immortal too (the server's: it decides every truck's health).
    virtual void SetGhostImmortal([[maybe_unused]] int truckId, [[maybe_unused]] bool ghost) {}
    // An admin's change of a player's truck (ChangeTruck, SetPart, AddItems, RemoveItems): the server's, with the
    // player's puppet.
    virtual void EditPlayerTruck([[maybe_unused]] const NetworkProtocol::AdminCommand& command) {}
    // The ImGui window's status: the role's part (hosting or the server connected to), each player's host role and
    // money as this game knows them, the debug bots.
    virtual void DescribeOverlayRole([[maybe_unused]] MultiplayerExtensionOverlay::Status& status) const {}
    virtual bool IsHostRolePlayer([[maybe_unused]] PlayerId playerId) const { return false; }
    virtual std::int32_t GetPlayerMoneyRecord([[maybe_unused]] PlayerId playerId) const { return -1; }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    using OverlayVehicleReader = std::function<MultiplayerExtensionOverlay::Status::Vehicle(int objectId)>;
    virtual void AddOverlayBots([[maybe_unused]] MultiplayerExtensionOverlay::Status& status,
                                [[maybe_unused]] const OverlayVehicleReader& readWorldVehicle) const
    {
    }
#endif
    bool dialogsStarted = false;      // DialogsManager started
    bool shotsStarted = false;        // ShotsManager started
    // whether a wreck or debris at a place stays past the game's lifetime ([server] debris-removal: a player's truck
    // near it); none: the game's lifetime alone
    std::function<bool(const Vector3&)> keepNearPlayers;
    bool sceneStarted = false;        // SceneManager started: the scene's parts a joining client gets
    bool townJobsStarted = false;     // TownJobsManager started
    bool gameTimeEventKnown = false;  // GameTimeChangedEvent tells of the game time's jumps

    void OnLevelLoaded(const LevelLoadedEvent& event);
    void OnLevelTick(const LevelTickEvent& event);
    void OnGameSaving(const GameSavingEvent& event);
    void OnGameSaved(const GameSavedEvent& event);
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    void OnGunFiringStarted(const GunFiringStartedEvent& event);
#endif
    void OnVehicleAimStarted(const VehicleAimStartedEvent& event);
    void OnVehicleAimStopped(const VehicleAimStoppedEvent& event);
    // The game's own death of its player's truck (the server: the level's own; a client: its truck, whose death
    // the server decides): its fly-around and death menu are not shown.
    virtual EventResult OnPlayerVehicleDestroyed([[maybe_unused]] const PlayerVehicleDestroyedEvent& event)
    {
        return EventResult::Continue;
    }
    EventResult OnVehicleDamage(VehicleDamageEvent& event);
    // EngineProtocol dropped a health or fuel change of a vehicle without its CHASSIS part (the game would crash):
    // an invalid action for the SyncInspector, else a log line (once for a burst on one vehicle).
    void OnVehicleModifierDropped(const VehicleModifierDroppedEvent& event);
    int lastModifierDropLogged = -1;  // the vehicle of the last such log line
    // detailed-logs: the damage a player's truck takes or does (a client's own, the host's puppets)
    void LogPlayerTruckDamage(const VehicleDamageEvent& event);
    struct DamageLine
    {
        double written = -1.0;  // when its last line was written
        float amount = 0.0f;    // the hits since
        int steps = 0;
    };
    std::map<std::tuple<int, int, int>, DamageLine> damageLines;  // (damaged, source, damage type) -> its hits
    void OnWeatherApplied(const WeatherAppliedEvent& event);
    void OnGameTimeChanged(const GameTimeChangedEvent& event);
    EventResult OnMouseInput(const MouseInputEvent& event);
    void OnGamePause(const GamePauseEvent& event);
    // The players AFK or back: their trucks' protection (the server: its notice, the story teller too).
    virtual void OnAfkChanged(PlayerId playerId, bool afk);
    // The trucks that pass through the others: the towns' ghosts and the protected AFK players'.
    void ApplyGhosts();
    void OnCinematic(const CinematicEvent& event);
    virtual void OnVehicleSpawned([[maybe_unused]] const VehicleSpawnedEvent& event) {}

    void StartNetwork();
    void UseProfileName();
    void ForgetRemoteGame();
    std::map<PlayerId, VehiclesManager::DestroyedTruck> FindDestroyedPlayerTrucks() const;
    // The game's caravan (made in storyManager when it has none), and its end (a new empty one).
    Caravan& GetCaravan();
    void DisbandCaravan();
    void UpdateSpectating();
    void UpdateSpectatorTargetInfo();
    void SetStoryVehicle(int objectId);
    void RunAdminCommand(const NetworkProtocol::AdminCommand& command);
    // the ImGui window's Truck Change: what it offers for its player's truck here
    void UpdateTruckOptions();
    // A dedicated server's window is shown (the server's own to know).
    virtual bool IsServerViewShown() const { return false; }
    // client: in the host's level with no truck yet, waiting for its place (it watches the story teller)
    virtual bool IsWaitingForPlace() const { return false; }
    void StepSpectated(int step);
    void ShowChatLine(const ChatLine& line);
    void UpdateGamePause();
    // What the players see of the session (the menu's dialogs, the spectator camera, the story
    // teller's truck, the spawn wait, the pause, the chat), worked out again where something it
    // shows changed: the session's state, the puppets, the join queue, the menu's windows, this
    // mode's own steps. At the start of the next frame, once however many changes came: a dialog
    // of the menu is a modal window, which must not open inside the change.
    void RequestRefresh();
    void Refresh();
    void WriteStatus();
    void PublishOverlayStatus(bool hasLocalVehicle, const VehicleSnapshot& localVehicle);
    void RunOverlayRequests(const VehicleSnapshot* localVehicle);
    // Makes or ends the SyncInspector, and tells the systems that report to it.
    void SetSyncInspector(bool enabled);
    virtual std::shared_ptr<SyncInspector> MakeSyncInspector() = 0;
    // After SetSyncInspector made or ended it (a client: its critical desync popup).
    virtual void OnSyncInspectorSet() {}
    double GetSecondsSinceStart() const;

    const std::chrono::steady_clock::time_point startTime = std::chrono::steady_clock::now();
    bool started = false;
    bool gamePauseAllowed = true;  // what EngineGame::SetPauseAllowed was last asked
    // what waits for a frame or for time (the managers keep a pointer: it is made before them)
    EngineProtocolScheduler scheduler;
    bool ownPauseRequested = false;  // a window paused the game (GamePauseEvent): the own truck brakes unless the Esc menu
    EngineProtocolScheduler::Handle ownPauseTask = 0;
    // the co-op's game listeners (the level's tick, the managers', the in-game windows'): on only while a session
    // runs, so a game played alone gets no co-op work (the menu, the profile view and the level's load stay on)
    EngineListenerGroup sessionListeners;
    MultiplayerExtensionConfiguration configuration;
    SteamPlatform steam;  // started when the game runs under Steam
    GnsTransport transport;
    Session& session;  // the role mode's: the server hosts on it (ServerSession), a player's game connects (ClientSession)
    PuppetListener puppetListener;
    AppearanceListener appearanceListener;  // the vehicles whose parts or skin changed
    VehiclesManager& vehiclesManager;
    WorldVehiclesManager& worldVehiclesManager;
    bool worldVehiclesRunning = false;
    StaticAutoGunsManager& staticAutoGunsManager;  // the level's turrets: the server's
    bool staticAutoGunsRunning = false;
    BossesManager& bossesManager;  // the level's bosses: the server's
    bool bossesRunning = false;
    SceneManager& sceneManager;
    InventoryManager& inventoryManager;
    TownDealsManager& townDealsManager;  // a client's every deal in a town (workshop, shop), checked by the server
    StoryManager storyManager;  // the caravan only (no loners in a co-op game)
    Caravan* caravan = nullptr;  // in storyManager (GetCaravan); host: its own, client: the host's
    DialogsManager& dialogsManager;  // one talk with an npc at a time per story walker (the host decides)
    NavPointsManager& navPointsManager;  // the caravan's own nav point on the level map
    ShotsManager& shotsManager;  // the guns' shots: fired by the host as the client fired them
    ExploredMapManager& exploredMapManager;  // the level map's explored squares (the caravan's or each player's)
    TownPricesManager& townPricesManager;    // the towns' prices the level map shows (the caravan's)
    RewardsManager& rewardsManager;  // a copy of the story's rewards for every member (the host gives them)
    TownJobsManager& townJobsManager;  // the towns' jobs are the host's; the walker that took one does it
    VotingManager& votingManager;  // each story walker's votes (the server counts), the vote popup
    CinematicsManager& cinematicsManager;  // the shared cutscenes' skip ([coop] cinematic-skip)
    bool cinematicsStarted = false;  // CinematicsManager started
    PlayerControls& playerControls;  // who controls each player's truck (the host decides: cutscenes, talks, towns)
    std::set<int> townHiddenTruckIds;  // the players' trucks hidden inside the towns (TownGateKeeper)
    std::vector<PlayerId> townHiddenPlayerIds;  // ... whose trucks they are (a puppet made anew is hidden again)
    void HideTownTrucks(const std::vector<PlayerId>& hiddenPlayerIds);
    std::set<int> townGhostTruckIds;  // the players' trucks that are ghosts (ApplyGhosts: the towns', AFK, an admin's)
    std::vector<PlayerId> townGhostPlayerIds;  // the towns' ghosts' players (a puppet made anew is one too)
    std::set<int> immortalGhostTruckIds;  // ApplyGhosts: the ghosts the host's game makes immortal
    std::set<int> aiIgnoredTruckIds;      // ApplyGhosts: the trucks the AI ignores (immortal ghosts, invincible)
    void SetTownGhosts(const std::vector<PlayerId>& ghostPlayerIds);
    void PlaceStuckGhost(PlayerId playerId);
    int aimedObjectId = -1;  // the vehicle the player's truck aims at (VehicleAimStarted/Stopped)
    MultiplayerMenu menu;
    // Start's parts, in its order (GameMode.cpp says what each starts).
    bool StartModeEvents();
    void LoadGameData();
    void SetUpSessionHandlers();
    void StartMenu();
    void StartSceneSync();
    void StartPlayerSystems();
    void StartStorySystems(const Context& context);
    void StartTowns();
    void StartRewardsAndJobs();
    void RegisterGameListeners();
    void StartWorldVehicles();
    void ShowNotice(const SceneNotice& notice);
    void ShowPrivateNotice(const SceneNotice& notice);
    std::string levelName;  // the level loaded now
    // the teammate whose truck the camera follows while the own is destroyed (-1: none)
    int spectatedPlayerId = -1;
    int spectatedObjectId = -1;
    // the spectating camera looks where the watched player's camera looks (else the mouse turns it)
    bool spectatorFollowsView = false;
    void FollowSpectatedView();
    bool targetInfoShown = false;  // the target info shows what the cursor is on (spectating)
    // host: the truck the game takes as the player's while a teammate tells the story (-1: the own)
    int storyVehicleId = -1;
    bool caravanChoiceMade = false;     // a choice of "Your caravan got destroyed" was made (host role) or done (host)
    // the weather and the part of the day this game's world shows, as the last WeatherAppliedEvent
    // had them (host: what it sends); read every tick only without the event
    bool weatherEventKnown = false;
    int appliedWeather = -1;
    int appliedDayTime = -1;
    std::string_view moduleVersion;
    MultiplayerExtensionOverlay* overlay = nullptr;  // registered tool (null: not running)
    // the ImGui window's Truck Change: the player it shows (-1: closed), what it offers for that truck,
    // and the truck as it was read for that (read again when it changes)
    int truckOptionsPlayerId = -1;
    std::shared_ptr<const MultiplayerExtensionOverlay::Status::TruckOptions> truckOptions;
    std::string truckOptionsKey;
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    double lastTickTime = 0.0;
    bool ownGunsLogged = false;
#endif
    std::shared_ptr<SyncInspector> syncInspector;  // null unless the server's sync-inspector is Enabled
    bool levelPlayed = false;  // a level other than the main menu's scene is loaded
    bool levelTicking = false;  // ... and its Lua runs (its first level tick came)
    EngineProtocolScheduler::Handle refreshTask = 0;  // RequestRefresh's
    // a Back to menu the game has not acted on yet (RepeatMainMenuQuit)
    EngineProtocolScheduler::Handle mainMenuQuit = 0;
    unsigned long long tickCount = 0;
    double nextOverlayStatusTime = 0.0;  // the level tick's next PublishOverlayStatus
    std::string lastLocalVehicleFailure;
};
