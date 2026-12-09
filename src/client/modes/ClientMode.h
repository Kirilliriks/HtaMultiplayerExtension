// ClientMode.h
//
// A player's game: it plays alone until its player hosts (Host Cooperative starts a dedicated server and connects to
// it) or connects to a server, and is then that server's client (ClientSession).

#pragma once

#include "multiplayer/modes/GameMode.h"
#include "client/ClientCinematicsManager.h"
#include "client/ClientDialogsManager.h"
#include "client/ClientExploredMapManager.h"
#include "client/ClientGunReloadsManager.h"
#include "client/ClientInventoryManager.h"
#include "client/ClientNavPointsManager.h"
#include "client/ClientPlayerControls.h"
#include "client/ClientRewardsManager.h"
#include "client/ClientSceneManager.h"
#include "client/ClientShotsManager.h"
#include "client/ClientBossesManager.h"
#include "client/ClientStaticAutoGunsManager.h"
#include "client/ClientTownDealsManager.h"
#include "client/ClientTownJobsManager.h"
#include "client/ClientTownPricesManager.h"
#include "client/ClientVehiclesManager.h"
#include "client/ClientVotingManager.h"
#include "client/ClientWorldVehiclesManager.h"
#include "client/CoopServerProcess.h"
#include "client/VoiceChat.h"
#include "client/debug/ClientSyncInspector.h"
#include "ui/GateQueuePopup.h"
#include "ui/LocationExitPopup.h"
#include "ui/NoticePopup.h"
#include "ui/PlayerActions.h"
#include "ui/PlayersInTownWindow.h"
#include "ui/ProfileCharacterView.h"
#include "scripting/ScriptTriggers.h"
#include "ui/SpeakerMarks.h"

#include <deque>

// The client's session, a base of ClientMode before GameMode: made before GameMode, which keeps a reference to it,
// and destroyed after it.
struct ClientSessionHolder
{
    ClientSession clientSession;
};

class ClientMode final : private ClientSessionHolder, public GameMode
{
public:
    ClientMode() : GameMode(clientSession, {clientNavPointsManager, clientExploredMapManager, clientTownPricesManager,
                                    clientStaticAutoGunsManager, clientCinematicsManager,
                                    clientVotingManager, clientPlayerControls,
                                    clientTownDealsManager, clientInventoryManager, clientRewardsManager,
                                    clientTownJobsManager, clientDialogsManager,
                                    clientShotsManager, clientWorldVehiclesManager,
                                    clientVehiclesManager, clientSceneManager, clientBossesManager}) {}

    bool Start(const MultiplayerExtensionConfiguration& configuration, const Context& context) override;

private:
    void ReloadScriptTriggers() override { scriptTriggers.Reload(); }
    std::shared_ptr<SyncInspector> MakeSyncInspector() override { return std::make_shared<ClientSyncInspector>(clientSession); }
    PlayerCard GetPlayerCard(PlayerId playerId) const;  // the player's name and profile character
    // client: the own truck's trigger per weapon, as the player's fire gives its orders
    void OnGunFireOrder(const GunFireOrderEvent& event);
    EventResult OnPlayerVehicleDestroyed(const PlayerVehicleDestroyedEvent& event) override;
    EventResult FilterDamage(VehicleDamageEvent& event) override;
    void OnVehicleSpawned(const VehicleSpawnedEvent& event) override;
    EventResult OnObjectCreating(ObjectCreatingEvent& event);
    EventResult OnBarricadeRoll(BarricadeRollEvent& event);
    // client: the key that gets a truck unstuck does nothing here, the host does it.
    EventResult OnVehicleGetUnstuckAsked(const VehicleGetUnstuckAskedEvent& event);
    void ShowLives() override;
    bool IsCaravanClosedByHost() const;
    // client: the lobby's window while the host holds its level (the host-role player's has Start)
    void ShowLobby() override;
    // the actions with another player run in this player's game (its windows); a money transfer is the server's
    void StartPlayerActions();
    // client: the spawn wait notice and the own truck while it waits for its place
    void ShowSpawnWait() override;
    // Every tick: the own voice to the others, the others' volumes, the speaker icons.
    void UpdateVoice(const Vector3* ownPosition, double now) override;
    // Readies this game's engine for a second game started from its folder (a dedicated server): its
    // single-instance mutex released and, in a community build (its engine data names library.dll's log), the
    // community patch's memory log moved aside (EngineGame::ReleaseCommunityPatchMemoryLog). Problems are logged.
    static void EnginePrepare();
    bool TakePlace(const SpawnOrder& spawn);
    void EnterGameMode();
    void DestroyOwnTruck();
    void ReportLocalVehicleProblems(const std::string& failure);
    void UpdateLocalTruck(double now);
    void FollowOwnAppearance(const WrappedPlayerVehicle& truck);
    void UpdateOwnHealth(const WrappedPlayerVehicle& truck);
    void FollowOwnSupplies(const WrappedPlayerVehicle& truck, double now);
    void RestoreOwnCamera(double now);
    void WriteAimDiagnostic(double now, const VehicleSnapshot& vehicle);
    void WriteFiringDiagnostic(const VehicleSnapshot& vehicle);
    bool FollowServer();
    void FollowServerWeather();
    // The part of the day is picked from this game's clock again (no host).
    void ReleaseServerDayTime();
    // The session ends (the Leave goes to the server) and the transport closes. The server Host Cooperative started
    // ends by itself once its host-role player left (ended here when it does not); one its player never joined is
    // ended here.
    void LeaveServer();
    EventResult OnSaveGameRequest(SaveGameRequestEvent& event);
    EventResult OnLoadGameRequest(LoadGameRequestEvent& event);
    void SendCaravanChoice(NetworkProtocol::HostRoleCommandKind kind);
    bool HostCooperative(int difficulty, const std::string& save, std::string& status);
    void BackToMenu();
    void RepeatMainMenuQuit();
    // hostRoleKey: the key of the server Host Cooperative started (CoopServerProcess), else empty
    std::string ConnectTo(const NetworkAddress& serverAddress, const std::string& serverName,
                          const std::string& hostRoleKey = {});
    void JoinThroughSteam(const std::string& address);
    std::string DescribeConnection() const;
    void ShowConnection() override;
    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    void OnApplicationFocus(const ApplicationFocusEvent& event);
    void UpdateCaravanColors() override;
    void OnTownPlayersChanged() override { playersInTownWindow.Refresh(); }
    // client: the own truck where the host's routine left its puppet.
    void PlaceOwnTruckUnstuck(const NetworkProtocol::GetUnstuckResultPacket& result);
    // client: the host's question, answered by this player in the game's own message box
    void AnswerMessageBox(const ClientSession::MessageBoxQuestion& question);
    void FollowServerGameTime(std::int64_t serverGameTime);
    void FollowServerRadar();
    // Back to the town's window after a cutscene, once nothing holds it.
    void ReturnToTownWhenFree();
    void FollowServerCaravan(const CaravanState& serverCaravan);
    // client: the own truck put where the host's State of it says, while the host drives it
    void FollowServerDrivenTruck(const VehicleSnapshot& vehicle) const;
    void StartRole(const Context& context) override;
    void ForgetRemoteGameRole() override;
    bool IsOwnTruck(int objectId) const override;
    bool IsDamageLogged(int objectId) const override { return IsOwnTruck(objectId); }
    void OnPlayerActivity() override;
    void DescribeOverlayRole(MultiplayerExtensionOverlay::Status& status) const override;
    bool IsHostRolePlayer(PlayerId playerId) const override;
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    void AddOverlayBots(MultiplayerExtensionOverlay::Status& status, const OverlayVehicleReader& readWorldVehicle) const override;
#endif
    void OnOwnRepairUndone(float health) override;
    int FindPlayerTruckId(PlayerId playerId) const override;
    void OnSessionStartedRole(bool sessionStarted) override;
    void FollowGameTimeChange(std::int64_t after) override;
    void OnWeatherAppliedRole() override;
    void UpdateCaravan() override;
    void UpdateStoryTeller() override;
    EventResult OnPassToMap(const PassToMapEvent& event) override;
    void OnOwnCinematicStarted(bool storyCutscene) override;
    void OnOwnCinematicEnded(bool storyCutscene) override;
    bool IsWaitingForPlace() const override { return ownTruckWaiting; }
    void OnSyncInspectorSet() override;
    void ShowCriticalDesync();
    void StartNetworkRole() override;
    void AddMenuActions(MultiplayerMenu::Actions& actions) override;
    void PlayAlone() override;
    void StopRole() override;
    void OnLevelLoadedEarly() override;
    void OnLevelLoadedRole(bool leftLevel) override;
    bool RefreshSession() override;
    void RefreshLevel() override;
    bool ReadOwnTruck(VehicleSnapshot& vehicle, double now) override;
    void TickAfterSession(bool hasLocalVehicle, double now) override;
    void TickEnd(const VehicleSnapshot* localVehicle, double now) override;

    CoopServerProcess serverProcess;  // the server Host Cooperative started (this player's)
    // game_files\server\scripts\server_global.xml: the mod's triggers (before playerActions, which runs them)
    ScriptTriggers scriptTriggers;
    ProfileCharacterView profileCharacterView;  // each profile's character, in the Change Profile window
    PlayerActions playerActions;                // the actions with a player: the windows and Lua functions they use
    ChatWindow chatWindow;  // T: a line to every player, shown as the game's fading messages
    VoiceChat voiceChat;    // push to talk: Caps Lock to the players nearby, X to the caravan
    SpeedometerLines speedometerLines;  // client: the lines left of the speedometer, the first the ping
    bool adventureStartSent = false;   // client: the host-role player's Start went (until the lobby ends)
    MultiplayerMenu::LobbyWindow lobbyWindowShown = MultiplayerMenu::LobbyWindow::None;  // as last logged
    bool levelLoadFailed = false;  // client: the host's level could not be loaded
    unsigned appliedOwnAppearance = 0;  // client: the host's appearance of the own truck applied (version)
    double ownGunsDifferSince = -1.0;   // client: its guns are not the host's puppet's since then (-1: they are)
    unsigned appliedOwnSupplies = 0;    // client: the host's fuel and shells of the own truck applied (version)
    // client: each gun's shells as the own truck's shots up to lastShot left them, read once a tick after the game's
    // update, oldest first: the host's count after its lastShot is compared with this game's then
    struct OwnShellsRecord
    {
        struct Gun
        {
            int total = 0;           // charge + pool
            int charge = 0;
            bool recharged = false;  // it recharged at a tick of this record
        };
        std::uint32_t lastShot = 0;
        std::vector<Gun> guns;  // WrappedVehicle::GetWeapons order
    };
    std::deque<OwnShellsRecord> ownShellsRecords;
    // client: the own truck's health follows the host's (UpdateLocalTruck)
    float ownHealing = 0.0f;           // all it gained in this game (repairs), never reset
    float ownLastHealth = -1.0f;       // after the last tick (-1: not read since spawned)
    std::optional<RadarSettings> pendingServerRadar;  // client: the host's, until its radar took it
    EngineProtocolScheduler::Handle radarRetry = 0;  // ... tried again then
    // client: the host's spawn the own truck could not be made of is tried again once this is due (no TakePlace before)
    EngineProtocolScheduler::Handle spawnRetry = 0;
    // client: the own truck's serialized guns and gadgets built (by slot), and the truck they are on
    std::map<std::string, std::vector<std::uint8_t>> ownSerializedParts;
    int ownSerializedPartsTruckId = -1;
    // client: the camera the player had at the place the host gave (TakePlace)
    CameraAngles ownCameraToRestore;
    double ownCameraRestoreUntil = -1.0;
    int mainMenuQuitAttempts = 0;
    bool townReturnPending = false;  // a cutscene ended: back to the town's window once nothing holds it
    PlayersInTownWindow playersInTownWindow;  // the players in the town: the in-game panel's van tab
    SpeakerMarks speakerMarks;  // a speaker above the truck of each player heard
    GateQueuePopup gateQueuePopup;  // the player's truck waits in line at a town's gate (Cancel)
    LocationExitPopup locationExitPopup;  // the player's truck waits at a level's exit for the others
    NoticePopup ghostPopup;         // the player's truck is still a ghost after a gate's passage
    NoticePopup spawnWaitPopup;     // in the host's level, no truck yet (watching the story teller)
    NoticePopup talkingIcon;        // this player talks (the voice chat), left of the HUD's icons
    // a critical desync caught (DesyncReport::IsCritical), shown until CriticalDesyncSeconds after the last one
    NoticePopup criticalDesyncPopup;
    EngineProtocolScheduler::Handle criticalDesyncHideTask = 0;
    bool ownTruckWaiting = false;   // in the host's level, no truck yet, as applied (the own level truck hidden, no control)
    SpawnWait ownSpawnWait = SpawnWait::Queue;  // ... why, as the host says
    std::vector<PlayerId> lobbyPlayers;  // the players waiting in the host's lobby (its SpawnWaits)
    std::string connectedServerName;  // the server list's name of the host
    // the own truck's weapons (WrappedVehicle::GetWeapons order) whose trigger is held now, and those pressed since
    // the last state was made (a tap of one frame), of that truck
    std::uint16_t heldWeapons = 0;
    std::uint16_t pressedWeapons = 0;
    int heldWeaponsVehicleId = -1;
    std::set<int> caravanColoredTruckIds;  // the trucks in caravan-color (UpdateCaravanColors)
    bool caravanDestroyedSeen = false;  // in this level (then the host closing it shows so)
    bool gameModeEntered = false;       // in this level (EnterGameMode)
    bool weatherApplied = false;        // this game applied its weather since FollowServerWeather
    int followedServerWeather = -1;     // the host's weather and part of the day it followed last
    int followedServerDayTime = -1;
    int keptDayTime = -1;               // the host's part of the day, kept here (EngineGame::SetDayTime)
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    double nextAimDiagnosticTime = 0.0;
    bool lastOwnFiring = false;
#endif
    ClientNavPointsManager clientNavPointsManager{clientSession};
    ClientExploredMapManager clientExploredMapManager{clientSession};
    ClientTownPricesManager clientTownPricesManager{clientSession};
    ClientStaticAutoGunsManager clientStaticAutoGunsManager{clientSession};
    ClientBossesManager clientBossesManager{clientSession};
    ClientGunReloadsManager clientGunReloadsManager{clientSession};  // its reloads, made by the server with its puppet
    ClientCinematicsManager clientCinematicsManager{clientSession};
    ClientVotingManager clientVotingManager{clientSession};
    ClientPlayerControls clientPlayerControls{clientSession};
    ClientSceneManager clientSceneManager{clientSession};
    ClientInventoryManager clientInventoryManager{clientSession, clientSceneManager.GetClientChests()};
    ClientTownDealsManager clientTownDealsManager{clientSession, clientInventoryManager, clientSceneManager.GetClientStorages(),
                                                  clientSceneManager.GetClientTowns(), clientSceneManager.GetClientShops()};
    ClientRewardsManager clientRewardsManager{clientSession};
    ClientTownJobsManager clientTownJobsManager{clientSession};
    ClientDialogsManager clientDialogsManager{clientSession};
    ClientShotsManager clientShotsManager{clientSession};
    ClientWorldVehiclesManager clientWorldVehiclesManager{clientSession};
    ClientVehiclesManager clientVehiclesManager{clientSession};
};
