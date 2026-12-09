// CoopMode.h
//
// [multiplayer-mode] mode = "coop" on the dedicated server: the story together - the server runs the level's story
// for the caravan of its players.

#pragma once

#include "server/modes/ServerMode.h"
#include "server/AdminTruckChanges.h"
#include "server/Autosaves.h"
#include "server/BanList.h"
#include "server/LocationTravelManager.h"
#include "server/ScriptQuestions.h"
#include "multiplayer/MainPlayerBorrower.h"
#include "server/UserJoinQueue.h"
#include "server/ServerPersonalTriggers.h"
#include "multiplayer/CoopSave.h"

#include <random>
#include <string>
#include <vector>

#ifdef MULTIPLAYER_EXTENSION_DEBUG
#include "server/debug/DebugBotsManager.h"
#include <map>
#include <utility>
#endif

class CoopMode final : public ServerMode
{
private:
    void HideLevelTruck();
    EventResult OnPlayerVehicleDestroyed(const PlayerVehicleDestroyedEvent& event) override;
    void OnVehicleSpawned(const VehicleSpawnedEvent& event) override;
    void SetServerViewShown(bool shown) override;
    bool IsServerViewShown() const override { return serverViewShown; }
    bool MayShowServerView(PlayerId playerId) const override;
    void SendServerStats() override;
    void WriteRoleStatus() override;
    // a chat line that player's game alone shows; that game: shows one (its first name in the caravan's colour)
    void SendPrivateNotice(PlayerId playerId, SceneNotice notice);
    // a player's truck moved there in every game, as an admin's teleport
    void TeleportPlayer(PlayerId playerId, const Vector3& place);
    void RecordPlayers();
    // the story passes to mapName: each player's truck recorded for it (no place)
    void RecordPlayersForMap(const std::string& mapName);
    void RecordPlayer(const std::string& name, const RemotePlayer& player, std::string townName, std::int32_t money,
                      std::string truckSave, SavedPersonalState personal);
    // the player's truck as the game saves it (its puppet's, EngineObject::SaveXml); empty
    // without a puppet
    std::string SavePuppetTruck(PlayerId playerId) const;
    // the personal triggers the clients' games fired, each run for its player (PersonalScriptRuns::RunFor)
    void RunPersonalTriggers();
    void CloseCoopServer(std::string_view why);
    // host, the co-op dedicated server only: an autosave of that kind now (Autosaves)
    void Autosave(Autosaves::Kind kind, const std::string& description);
    // the waiting autosave (a timer's, a leaving player's) done, unless a cutscene plays (closing: now)
    void RunPendingAutosave(bool closing);
    void ReportDestroyedPuppets();
    void MakeLevelTruckTheHosts();
    // why the clients in the level wait for a truck, to them when it changed
    void SendSpawnWaits();
    // a chat line every game shows (it too); every game: shows one in its own language
    void SendNotice(SceneNotice notice);
    void OnRadarChanged(const RadarChangedEvent& event);
    void OnScriptObjectPlaced(const ScriptObjectPlacedEvent& event);
    // A script put the story teller's truck (the game's player truck) somewhere: the caravan's other trucks follow it.
    void BringCaravanToStoryTeller(int placedTruckId);
    void UpdateStoryTeller() override;
    bool StartHosting(std::string& status);
    EventResult OnHelpShow(const HelpShowEvent& event);
    void SetLevelHeld(bool held);
    void FireDeferredScripts();
    // the game's routine on the player's puppet, and where it left it goes to the player's game.
    void GetPlayerUnstuck(PlayerId playerId);
    void HandOverLeadershipFor(const LeaderChangeRequest& request);
    void OnClientJoined(PlayerId playerId);
    void OnPlayerRemoved(const RemovedPlayer& removed);
    void OnPlayerLeft(const LeftPlayer& left);
    void OnVehicleDropChest(const VehicleDropChestEvent& event);
    void OnGameLoading(const GameLoadingEvent& event);
    void OnCollisionDamage(CollisionDamageEvent& event);
    // Of OnCollisionDamage: the client's truck's velocity before its own game's contact stopped it, if its States
    // have one; sets velocity then.
    bool FindImpactVelocity(int puppetObjectId, int otherObjectId, const float* point, float* velocity);
    void StartNewGame();
    void RunHostRoleCommand(const Session::HostRoleCommand& command);
    void StartRole(const Context& context) override;
    // StartRole's parts (CoopMode.cpp says what each wires).
    void SetUpWorldCleanup();
    void SetUpDialogs();
    void SetUpPlayerControls();
    void SetUpTowns();
    void SetUpCinematics();
    void SetUpJoinQueue();
    void SetUpPersonalTriggers();
    void SetUpSession();
    void SetUpSceneSources();
    void SetUpScriptQuestions();
    void RegisterRoleListeners();
    bool IsDamageLogged(int objectId) const override { return vehiclesManager.FindPlayerOfPuppet(objectId).has_value(); }
    void SetGhostImmortal(int truckId, bool ghost) override;
    EventResult FilterDamage(VehicleDamageEvent& event) override;
    void EditPlayerTruck(const NetworkProtocol::AdminCommand& command) override;
    void ShowLives() override;
    void SetServerSoundVolume(float amount) override;
    void DescribeOverlayRole(MultiplayerExtensionOverlay::Status& status) const override;
    bool IsHostRolePlayer(PlayerId playerId) const override { return playerId == serverSession.GetHostRolePlayerId(); }
    std::int32_t GetPlayerMoneyRecord(PlayerId playerId) const override
    {
        return serverSession.GetPlayerMoney(playerId).value_or(-1);
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    void AddOverlayBots(MultiplayerExtensionOverlay::Status& status, const OverlayVehicleReader& readWorldVehicle) const override;
#endif
    // A town drives that client's truck through its gate: its States move nothing meanwhile.
    void OnTownPassage(PlayerId playerId, bool passing);
    void SendCaravan() override;
    void OnScriptMovedTruck(PlayerId playerId, double now, bool personal, const Vector3& from) override;
    void OnOwnCinematicStarted(bool storyCutscene) override;
    void OnOwnCinematicEnded(bool storyCutscene) override;
    // the caravan's other living members to free places next to the story teller's truck (a script or a cutscene
    // took it elsewhere: nobody stays behind)
    void FollowStoryTeller(std::string_view why);
    // where the story teller's truck stood as the story cutscene began (or before the script that began it)
    std::optional<Vector3> cutsceneTellerPlace;
    bool cutsceneJustStarted = false;  // in the frame the story cutscene started (its script may still run)
    // A client's chat line that starts with '/' (/vote ...); what is wrong with it goes back to its player as a
    // private notice. /help is the client's own (its window).
    void RunChatCommand(PlayerId playerId, std::string_view text);
    void StartChatVote(PlayerId playerId, std::string_view kind, std::string_view argument);
    // the player out of the session at the next frame (kicked; ban: also into banned.toml), unless its id is no
    // longer that name's
    void RemovePlayer(PlayerId playerId, std::string name, bool ban, std::string why);
    BanList banList;            // banned.toml
    bool chatVoteOpen = false;  // one vote of the chat commands at a time
    bool IsHiddenLevelTruck(int truckId) const override { return truckId == EngineGame::GetOwnPlayerVehicleId(); }
    void FollowGameTimeChange(std::int64_t after) override;
    void OnWeatherAppliedRole() override;
    void UpdateCaravan() override;
    EventResult OnPassToMap(const PassToMapEvent& event) override;
    void PrepareSave() override;
    void AfterSave(const GameSavedEvent& event) override;
    void StartNetworkRole() override;
    void PlayAlone() override;
    // the server list's status line of its hosting
    std::string DescribeHosting() const;
    void StopRole() override;
    void OnLevelLoadedEarly() override;
    void OnLevelLoadedRole(bool leftLevel) override;
    bool RefreshSession() override;
    void RefreshLevel() override;
    void OnLevelTicking() override;
    void TickAfterSession(bool hasLocalVehicle, double now) override;
    void MarkCellsOnScreen();
    void TickAfterTrucks() override;
    void TickEnd(const VehicleSnapshot* localVehicle, double now) override;
    void OnAfkChanged(PlayerId playerId, bool afk) override;
    void ForgetRemoteGameRole() override;
    bool StartTestVote(VoteThreshold threshold) override;
    bool RunRoleAdminCommand(const NetworkProtocol::AdminCommand& command) override;

    struct PersonalTriggerRequest
    {
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
        std::string triggerName;
        std::vector<std::int8_t> messageBoxAnswers;  // its player's answers to an earlier run's boxes
    };
    std::vector<PersonalTriggerRequest> personalTriggerRequests;  // as they came, not run yet
    // queues the player's personal trigger once (a timer's, a client's report)
    void RequestPersonalTrigger(PlayerId playerId, const std::string& triggerName);
    ServerPersonalTriggers personalTriggers{scheduler};  // each player's own personal triggers
    // the scripts' message boxes its players answer
    ScriptQuestions scriptQuestions{serverSession, serverSceneManager.GetServerTowns(), vehiclesManager, scheduler};
    AdminTruckChanges adminTruckChanges{serverSession, vehiclesManager, serverInventoryManager,
                                        serverSceneManager.GetServerTowns()};
    Autosaves autosaves;
    CoopSave coopSave;              // the players' trucks, places and money, kept next to the game's save
    bool savedGameLoading = false;  // the next level is a saved game's (its co-op save is read)
    std::string passedToMap;        // the map the story passes to, its records made (RecordPlayersForMap)
    std::vector<int> scriptBuildings;  // the buildings the level's scripts placed (no truck goes there)
    bool lobbyEnding = false;       // after the lobby's Start until its trucks are there (then its scripts)
    bool serverViewShown = false;   // its window is shown (SetServerViewShown)
    std::minstd_rand storyTellerRandom{std::random_device{}()};
    UserJoinQueue joinQueue;
    LocationTravelManager locationTravel;  // the players decide a move to another location
    std::optional<MainPlayerBorrower> saveTruck;  // the level's own truck the player's while a save is written
    std::vector<ScenePlayerControl> sentSpawnWaits;  // as sent last
    double lastSaveTime = 0.0;                   // the last save of this level (or its load), for autosave-minutes
    std::map<std::pair<int, int>, double> impacts;  // (puppet, other object; -1: none): when its impact was taken
    EngineProtocolScheduler::Handle autosaveTask = 0;
    // dedicated server: the lobby - its level held from its load until the host-role player starts
    // the caravan adventure (HostRoleCommand StartAdventure): the game's pause, no time passes (its
    // ticks and the session go on), nobody gets a truck
    bool levelHeld = false;
    double statsTime = -1.0;                  // the last SendServerStats (seconds since the start)
    unsigned long long statsTickCount = 0;    // tickCount then
    // the triggers' locations as the join queue's place search read them, and in which tick (it tries many places)
    TriggerZones triggerZones;
    std::optional<unsigned long long> triggerZonesTick;
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    DebugBotsManager botsManager;  // the admins' debug bots
#endif
};
