// ClientMode.cpp

#include "client/modes/ClientMode.h"

#include "EngineProtocol.h"
#include "client/ClientSession.h"
#include "debug/MultiplayerExtensionOverlay.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "multiplayer/SceneObjects.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineWindow.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <utility>
#include <vector>

namespace
{
    constexpr float SpeakerIconHeight = 4.0f;  // m above a talking player's truck
}

bool ClientMode::Start(const MultiplayerExtensionConfiguration& newConfiguration, const Context& context)
{
    if (!GameMode::Start(newConfiguration, context))
    {
        return false;
    }
    // outside the session's listeners, as the menu's: a game played alone has the Change Profile window too
    profileCharacterView.Start(EngineProtocol::GetDataDirectory(), scheduler);
    return true;
}

void ClientMode::StartRole(const Context& context)
{
    scriptTriggers.Load(EngineProtocol::GetDataDirectory() / "server" / "scripts" / "server_global.xml");
    spawnWaitPopup.Start(EngineProtocol::GetDataDirectory(), "spawnwaitwnd.xml", scheduler);
    talkingIcon.Start(EngineProtocol::GetDataDirectory(), "voicetalkwnd.xml", scheduler);
    criticalDesyncPopup.Start(EngineProtocol::GetDataDirectory(), "criticaldesyncwnd.xml", scheduler);
    ghostPopup.Start(EngineProtocol::GetDataDirectory(), "ghostwnd.xml", scheduler);
    locationExitPopup.Start(EngineProtocol::GetDataDirectory());
    if (!gateQueuePopup.Start(EngineProtocol::GetDataDirectory(), context.toolsTab,
                              [this] { clientSceneManager.GetClientTowns().CancelOwnWait(); }))
    {
        Log::Write("towns: the gate queue popup has no key (its Cancel button only)");
    }
    clientSceneManager.GetClientTowns().SetOwnWaitHandler(
        [this](const std::optional<TownsManager::OwnWait>& wait)
        { gateQueuePopup.SetWait(wait ? std::optional<bool>(wait->leaving) : std::nullopt); });
    clientSceneManager.SetTownTrucksHandler([this](const std::vector<std::uint8_t>& hiddenPlayerIds)
                                      { clientSceneManager.GetClientTowns().ApplyHiddenTrucks(hiddenPlayerIds); });
    clientSceneManager.SetTownPlayersHandler([this](const std::vector<SceneTownWait>& players)
                                       { clientSceneManager.GetClientTowns().ApplyTownPlayers(players); });
    clientSceneManager.SetTownGhostsHandler([this](const std::vector<std::uint8_t>& ghostPlayerIds)
                                      { clientSceneManager.GetClientTowns().ApplyGhosts(ghostPlayerIds); });
    clientSceneManager.SetChatNoticeHandler([this](const SceneNotice& notice) { ShowNotice(notice); });
    clientSceneManager.SetPrivateNoticeHandler([this](const SceneNotice& notice) { ShowPrivateNotice(notice); });
    clientSceneManager.SetSpawnWaitsHandler([this](const std::vector<ScenePlayerControl>& waits)
    {
        ownSpawnWait = SpawnWait::Queue;
        lobbyPlayers.clear();
        for (const ScenePlayerControl& wait : waits)
        {
            if (wait.playerId == session.GetLocalPlayerId())
            {
                ownSpawnWait = static_cast<SpawnWait>(wait.reasons);
            }
            if (static_cast<SpawnWait>(wait.reasons) == SpawnWait::Lobby)
            {
                lobbyPlayers.push_back(wait.playerId);
            }
        }
        Log::Write("spawn waits from the host: {} player(s), {} in the lobby, this player's {}", waits.size(),
                   lobbyPlayers.size(), static_cast<int>(ownSpawnWait));
        RequestRefresh();
    });
    StartPlayerActions();
    playersInTownWindow.Start(
        EngineProtocol::GetDataDirectory(), [this] { return session.IsStarted(); },
        [this] { return !clientSceneManager.GetClientTowns().GetCurrentTown().empty(); },
        [this] { return dialogsManager.IsTalkOpenHere(); },
        [this]
        {
            std::vector<PlayersInTownWindow::Player> players;
            ClientTownsManager& towns = clientSceneManager.GetClientTowns();
            for (const PlayerId playerId : towns.GetPlayersInTown(towns.GetCurrentTown()))
            {
                players.push_back(GetPlayerCard(playerId));
            }
            return players;
        },
        [this] { return session.GetLocalPlayerId(); },
        [this](PlayerId playerId) { scriptTriggers.Raise("EP_ME_CLICK_ON_PLAYER_BUTTON", {playerId, std::nullopt}); });
    // the triggers' scripts work with this game's windows (PlayerActions' functions): the server, which has none,
    // raises none of their events
    clientSceneManager.GetClientTowns().SetTownLeftHandler(
        [this](PlayerId playerId, const std::string&)
        { scriptTriggers.Raise("EP_ME_PLAYER_QUIT_THE_TOWN", {playerId, std::nullopt}); });
    if (!chatWindow.Start(EngineProtocol::GetDataDirectory(), context.toolsTab,
                          [this](const std::string& text)
                          {
                              // /help is this game's own; every other line that starts with '/' is a command the
                              // server runs (its answers come as private notices)
                              const std::string line = Session::SanitizeChatText(text);
                              if (line == "/help" || line.starts_with("/help "))
                              {
                                  playerActions.OpenChatHelp();
                                  return;
                              }
                              clientSession.SendChat(text);
                          }))
    {
        Log::Write("chat: lines from the others are shown, this player cannot write");
    }
    voiceChat.Start(context.toolsTab, chatWindow, configuration.detailedLogs);
    speedometerLines.Start(EngineProtocol::GetDataDirectory(), context.toolsTab, [this] { return session.IsStarted(); });
    if (configuration.voiceSpeakerIcon)
    {
        speakerMarks.Start();
    }
    clientPlayerControls.SetOwnGhostHandler([this](bool ghost) { ghostPopup.SetShown(ghost); });
    clientSceneManager.SetPlayerControlsHandler([this](const std::vector<ScenePlayerControl>& withoutControl)
                                          { clientPlayerControls.Apply(withoutControl); });
    if (dialogsStarted)
    {
        // a job is the server's to take (its talk's "yes" runs there): this game knows its copy of it
        clientDialogsManager.SetLocalJobFunction([this](std::int32_t serverQuestId)
                                                 { return clientTownJobsManager.FindLocalJob(serverQuestId); });
        // the talks' content, from the server's scene events
        clientSceneManager.SetDialogLineHandler([this](const SceneDialogLine& line) { clientDialogsManager.ShowLine(line); });
    }
    clientDialogsManager.SetTalkEndedHandler(
        [this]
        {
            scheduler.RunNextFrame(
                [this]
                {
                    ReturnToTownWhenFree();
                    playersInTownWindow.Refresh();
                });
        });
    clientDialogsManager.SetInTownFunction([this] { return !clientSceneManager.GetClientTowns().GetCurrentTown().empty(); });
    // a player's puppet destroyed here: the server's losses that waited for its death are made
    vehiclesManager.SetPuppetDestroyedHandler([this](int objectId) { clientSceneManager.GetClientDebris().VehicleDestroyed(objectId); });
    // its own shots' bookkeeping of a server vehicle whose copy dies here goes with it
    clientWorldVehiclesManager.SetCopyDyingFunction([this](int serverObjectId) { clientShotsManager.ForgetVehicle(serverObjectId); });
    if (sceneStarted)
    {
        clientWorldVehiclesManager.SetCopyFunctions([this](int objectId) { clientSceneManager.GetClientDebris().VehicleDestroyed(objectId); },
                                              [this](int objectId) { clientSceneManager.GetClientDebris().VehicleGone(objectId); });
        clientWorldVehiclesManager.SetLossesWaitFunction([this](int objectId) { return clientSceneManager.GetClientDebris().HoldsLosses(objectId); });
        // the vehicles this game's run of a server's scene script is about to create are the script's
        clientWorldVehiclesManager.SetAwaitedScriptVehiclesFunction([this] { return clientSceneManager.GetAwaitedVehicleNames(); });
    }
    if (shotsStarted)
    {
        clientWorldVehiclesManager.SetHealthAdjustment([this](int serverObjectId, float health, std::uint32_t serverStateTime)
                                                 { return clientShotsManager.AdjustWorldHealth(serverObjectId, health, serverStateTime); });
    }
    if (townJobsStarted)
    {
        clientSceneManager.SetTownJobsHandler([this](const SceneEvents::TownJobs& sceneEvent, [[maybe_unused]] double now)
                                        { clientTownJobsManager.Apply(sceneEvent); });
    }
    if (cinematicsStarted)
    {
        clientSceneManager.SetCinematicSkipHandler([this] { clientCinematicsManager.SkipAsServer(); });
        clientSceneManager.SetCinematicTrucksHandler([this](const std::vector<std::uint8_t>& hiddenPlayerIds)
                                               { clientCinematicsManager.HideAsServer(hiddenPlayerIds); });
    }
    // its turrets are the server's from their creation (the server's level loads after connecting)
    clientSceneManager.SetStaticAutoGunsHandler([this](const std::vector<StaticAutoGunState>& turrets)
                                          { clientStaticAutoGunsManager.ApplyServer(turrets); });
    clientSceneManager.SetBossObjectsHandler([this](const SceneEvents::BossObjects& sceneEvent) { clientBossesManager.Apply(sceneEvent); });
    clientSceneManager.SetBossDamagesHandler([this](const SceneEvents::BossDamages& sceneEvent) { clientBossesManager.Apply(sceneEvent); });
    clientSceneManager.SetBossActionsHandler([this](const SceneEvents::BossActions& sceneEvent) { clientBossesManager.Apply(sceneEvent); });
    clientSceneManager.SetBossProgressHandler([this](const SceneEvents::BossProgress& sceneEvent) { clientBossesManager.Apply(sceneEvent); });
    clientSceneManager.SetBossArmHoldHandler([this](const SceneEvents::BossArmHold& sceneEvent) { clientBossesManager.Apply(sceneEvent); });
    if (!clientGunReloadsManager.Start(scheduler))
    {
        Log::Write("guns: a client's reloads stay in its own game (the host does not make them)");
    }
    clientSession.SetPersonalCutsceneEndHandler([this](std::uint32_t number)
                                                { clientCinematicsManager.EndPersonalAsServer(number); });
    clientSession.SetMessageBoxQuestionHandler([this](const ClientSession::MessageBoxQuestion& question)
                                         { AnswerMessageBox(question); });
    clientSession.SetVoiceFrameHandler([this](const VoiceFrame& frame) { voiceChat.Receive(frame, GetSecondsSinceStart()); });
    clientSession.SetGetUnstuckResultHandler([this](const NetworkProtocol::GetUnstuckResultPacket& result) { PlaceOwnTruckUnstuck(result); });
    clientSession.SetServerCaravanHandler([this](const CaravanState& serverCaravan) { FollowServerCaravan(serverCaravan); });
    clientSession.SetServerGameTimeHandler([this](std::int64_t serverGameTime) { FollowServerGameTime(serverGameTime); });
    clientSession.SetServerWeatherHandler([this] { FollowServerWeather(); });
    clientSession.SetServerRadarHandler([this](const RadarSettings& radar) {
        pendingServerRadar = radar;
        FollowServerRadar();
    });
    clientSession.SetPrototypeRedirection(configuration.prototypeRedirection);
    clientSession.SetStaticAutoGunAimsHandler([this](const NetworkProtocol::StaticAutoGunAimsPacket& aims)
                                        { clientStaticAutoGunsManager.ApplyServerAims(aims, GetSecondsSinceStart()); });
    clientSession.SetLocationExitWaitHandler([this](std::uint8_t present, std::uint8_t total)
                                       { locationExitPopup.SetWait(present, total); });
    clientSession.SetServerDrivenOwnTruckHandler([this](const VehicleSnapshot& vehicle) { FollowServerDrivenTruck(vehicle); });
    if (!RegisterListener<&ClientMode::OnSaveGameRequest>() || !RegisterListener<&ClientMode::OnLoadGameRequest>())
    {
        Log::Write("a client's save and load NOT taken to the server: a client saves and loads its own copy");
    }
    if (!RegisterListener<&ClientMode::OnGunFireOrder>())
    {
        Log::Write("the own truck's trigger is NOT sent (no GunFireOrderEvent): the others' copies do not fire");
    }
    if (!RegisterListener<&ClientMode::OnObjectCreating>() || !RegisterListener<&ClientMode::OnBarricadeRoll>())
    {
        Log::Write("barricades NOT the server's: each game keeps or removes the level's by its own chance");
    }
    if (!RegisterListener<&ClientMode::OnVehicleGetUnstuckAsked>())
    {
        Log::Write("a client's truck gets unstuck in its own game, not the server's (no VehicleGetUnstuckAskedEvent)");
    }
    if (!RegisterListener<&ClientMode::OnKeyboardInput>())
    {
        Log::Write("the player's keys do NOT count as activity (AFK)");
    }
    if (!RegisterListener<&ClientMode::OnApplicationFocus>())
    {
        Log::Write("the game window's activation does NOT count as activity (AFK)");
    }
}

void ClientMode::StartNetworkRole()
{
    if (steam.IsStarted())
    {
        steam.SetJoinHandler([this](const std::string& address) { JoinThroughSteam(address); });
    }
    if (const std::optional<std::string> joinAddress = SteamPlatform::TakeCommandLineJoin())
    {
        JoinThroughSteam(*joinAddress);
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (configuration.autoConnect)
    {
        Log::Write("{}", ConnectTo(*configuration.autoConnect, "auto-connect"));
    }
#endif
    // alone until Host Cooperative or Connect
}

// The main menu's own New Game / Load Game: a singleplayer game (the server is told).
void ClientMode::PlayAlone()
{
    if (!session.IsStarted())
    {
        return;
    }
    Log::Write("left the server: playing alone now");
    LeaveServer();
    EngineGame::SetTownStoragesFilledByGame(true);  // the next level's towns are its own
    ForgetSession();
    ReleaseServerDayTime();
    connectedServerName.clear();
    caravanDestroyedSeen = false;
}

void ClientMode::LeaveServer()
{
    // The server this player started and plays on: without its host-role player it ends by itself (ended here once
    // its Leave is sent, if not). One it never reached or lost the connection to (a window's Back to menu) is not
    // this player's quit: it runs on until its window is closed or this game ends (its job object).
    const bool ownServerLeft = clientSession.IsLocalHostRole() && !clientSession.HasLostServer();
    session.Stop();
    transport.Close();
    if (ownServerLeft)
    {
        serverProcess.EndAfterLeaving();
    }
}

// The game updates no player controls in a cutscene, so its guns get no order until it ends: a trigger held at its
// start is never let go (no GunFireOrderEvent), and the others' copies of this truck would fire through it. It goes
// out let go; after the cutscene the fire key is released (the cutscene's fire block), and the game's next orders
// start from there.
void ClientMode::OnOwnCinematicStarted([[maybe_unused]] bool storyCutscene)
{
    heldWeapons = 0;
    pressedWeapons = 0;
}

// A cutscene's end may let the place be taken (FollowServer), and the play mode come (a truck placed during it).
void ClientMode::OnOwnCinematicEnded(bool storyCutscene)
{
    if (!session.IsStarted())
    {
        return;
    }
    if (clientSession.GetJoinStep() == ClientSession::JoinStep::Playing)
    {
        // (once the game left the cutscene)
        scheduler.RunNextFrame([this, storyCutscene]
        {
            EnterGameMode();
            if (storyCutscene)
            {
                clientSceneManager.GetClientTowns().ReturnCameraAfterCutscene();
                townReturnPending = true;
                ReturnToTownWhenFree();
            }
        });
    }
    RequestRefresh();
}

// Its clock differs from the server's (a cinematic or a pause stood it still, a script set it): it asks for the
// server's.
void ClientMode::FollowGameTimeChange([[maybe_unused]] std::int64_t after)
{
    clientSession.RequestGameTime();
}

void ClientMode::OnWeatherAppliedRole()
{
    weatherApplied = true;
    if (session.IsStarted())
    {
        scheduler.RunNextFrame([this] { FollowServerWeather(); });  // the server's again (not inside the apply)
    }
}

// The server's caravan; it ends with the server.
void ClientMode::UpdateCaravan()
{
    if (clientSession.HasLostServer())
    {
        DisbandCaravan();
    }
}

// The server's scripts run here on this game's copy of the story teller's truck (SceneListener::SetStoryVehicle):
// only the story teller's truck takes part in a cutscene, its moves come from its own game (a puppet's are its
// player's), and the others' trucks stay where they are. The game's player truck is the own one.
void ClientMode::UpdateStoryTeller()
{
    int sceneObjectId = -1;
    if (session.IsStarted() && GetCaravan().Exists() && GetCaravan().GetStoryTeller() != session.GetLocalPlayerId())
    {
        sceneObjectId = vehiclesManager.FindPuppetObjectId(GetCaravan().GetStoryTeller());
    }
    SceneListener::SetStoryVehicle(sceneObjectId);
    SetStoryVehicle(-1);
}

// The level changes only with the server's (its LevelChange loads it here): a map exit the own truck reached runs
// the server's script here too, and its own load of the next level would be loaded again for the server's (two
// levels' loads at once run out of the game's memory).
EventResult ClientMode::OnPassToMap(const PassToMapEvent& event)
{
    if (!session.IsStarted() || !session.IsConnected())
    {
        return EventResult::Continue;
    }
    Log::Write("map exit to '{}' not taken here: the server's level change brings this game there", event.mapName);
    return EventResult::Block;
}

int ClientMode::FindPlayerTruckId(PlayerId playerId) const
{
    return playerId != session.GetLocalPlayerId() ? GameMode::FindPlayerTruckId(playerId)
                                                  : EngineGame::GetOwnPlayerVehicleId();
}

void ClientMode::OnSessionStartedRole(bool sessionStarted)
{
    if (!sessionStarted)
    {
        speedometerLines.RestoreCounter();
    }
    // the shared world goes on while the player is in another window (alt-tab): the game's own stop there held its
    // updates, so the server's messages waited and the other trucks stood; alone it stops again
    EngineGame::SetRunWhileInactive(sessionStarted);
}

// not below what the server has added (it never takes that back)
void ClientMode::OnOwnRepairUndone(float health)
{
    const std::optional<ServerHealthReport>& report = clientSession.GetServerHealthReport();
    ownHealing = std::max(ownHealing - health, report ? report->healing : 0.0f);
    clientSession.SetLocalHealing(ownHealing);
}

void ClientMode::OnPlayerActivity()
{
    clientSession.ReportActivity(GetSecondsSinceStart());
}

void ClientMode::DescribeOverlayRole(MultiplayerExtensionOverlay::Status& status) const
{
    status.serverName = std::format("{} ({})", connectedServerName, clientSession.GetServerAddress().ToString());
    status.serverTicksPerSecond = clientSession.GetServerTicksPerSecond();
    status.serverViewExposed = clientSession.IsServerViewExposed();
}

bool ClientMode::IsHostRolePlayer(PlayerId playerId) const
{
    return playerId == session.GetLocalPlayerId() && clientSession.IsLocalHostRole();
}

#ifdef MULTIPLAYER_EXTENSION_DEBUG
// It knows the server's bots as world vehicles of their name.
void ClientMode::AddOverlayBots(MultiplayerExtensionOverlay::Status& status, const OverlayVehicleReader& readWorldVehicle) const
{
    if (!session.IsStarted())
    {
        return;
    }
    for (const auto& [serverObjectId, worldVehicle] : clientSession.GetWorldVehicles())
    {
        const WorldVehicleSnapshot& snapshot = worldVehicle.snapshot;
        if (snapshot.objectName.starts_with(NetworkProtocol::DebugBotNamePrefix))
        {
            status.bots.push_back({serverObjectId, snapshot.objectName, -1, snapshot.vehicle.health <= 0.0f,
                                   readWorldVehicle(serverObjectId)});
        }
    }
}
#endif

bool ClientMode::IsOwnTruck(int objectId) const
{
    return objectId >= 0 && objectId == EngineGame::GetOwnPlayerVehicleId();
}

void ClientMode::ForgetRemoteGameRole()
{
    locationExitPopup.SetWait(0, 0);
    clientGunReloadsManager.ForgetAll();
    // a new connection counts the own truck's appearances from the start again (ClientSession::Start)
    appliedOwnAppearance = 0;
    // the radar settings and the spawn of the server's level before
    pendingServerRadar.reset();
    scheduler.Cancel(radarRetry);
    scheduler.Cancel(spawnRetry);
}

void ClientMode::StopRole()
{
    voiceChat.Stop();
    LeaveServer();
}

void ClientMode::OnLevelLoadedEarly()
{
    playersInTownWindow.ForgetCinematic();
    // a held level's lobby window covers it from its first frame; the server's SpawnWaits follow
    ownSpawnWait = clientSession.IsAdmittedLevelHeld() ? SpawnWait::Lobby : SpawnWait::Queue;
}

void ClientMode::OnLevelLoadedRole(bool leftLevel)
{
    followedServerWeather = -1;  // the host sends its own again for the new level
    followedServerDayTime = -1;
    for (const int truckId : std::exchange(caravanColoredTruckIds, {}))
    {
        EngineVehicle::SetHudColor(truckId, 0);  // (the ids are given out again)
    }
    caravanDestroyedSeen = false;
    gameModeEntered = false;
    speakerMarks.SetPoints({});
    // A played level left for the main menu is the player's own Quit to Main Menu (a client never goes there for
    // the server): it leaves the server (no joining the server's level again by itself).
    if (leftLevel && !levelPlayed && session.IsStarted())
    {
        PlayAlone();
    }
    if (levelPlayed && session.IsStarted())
    {
        playersInTownWindow.AddToCurrentPanel();
        speedometerLines.AddToCurrentHud();
    }
    clientSession.SetLocalLevel(levelName);
    if (levelPlayed && session.IsConnected())
    {
        clientSceneManager.StartServerLevel();  // before the level's first trigger update
    }
}

bool ClientMode::RefreshSession()
{
    // its fuel is the server's count alone (FollowOwnSupplies); a game played alone burns its own
    EngineGame::SetPlayerFuelBurn(!session.IsStarted());
    playerControls.OnSessionChanged();
    chatWindow.SetAvailable(levelTicking && session.IsStarted() && session.IsConnected());
    const bool voiceAvailable = levelTicking && session.IsStarted() && session.IsConnected();
    voiceChat.SetChannels(voiceAvailable ? NetworkProtocol::GetAllowedVoiceChannels(session.GetServerVoiceChatMode()) : 0,
                          session.GetServerLocalVoiceDistance());
    if (session.IsStarted() && FollowServer())
    {
        // a level loads (after this frame): its own refresh follows. "Waiting for joining" goes first: a modal window
        // still open runs its loop on in the loaded level, where it is no window of the menu and stays
        ShowConnection();
        return false;
    }
    return true;
}

void ClientMode::RefreshLevel()
{
    if (session.IsStarted() && session.IsLocalPlayerDestroyed())
    {
        DestroyOwnTruck();
    }
}

void ClientMode::TickAfterSession(bool hasLocalVehicle, double now)
{
    clientCinematicsManager.UpdateWaitingSkip();
    if (session.IsStarted() && !weatherEventKnown)
    {
        FollowServerWeather();  // no WeatherAppliedEvent: this game's own weather is looked for every tick
    }
    if (hasLocalVehicle && !session.IsLocalPlayerDestroyed() &&
        clientSession.GetJoinStep() == ClientSession::JoinStep::Playing)
    {
        UpdateLocalTruck(now);
    }
}

void ClientMode::TickEnd([[maybe_unused]] const VehicleSnapshot* localVehicle, [[maybe_unused]] double now)
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (localVehicle != nullptr)
    {
        WriteAimDiagnostic(now, *localVehicle);
        WriteFiringDiagnostic(*localVehicle);
    }
#endif
}

// client: a key counts as activity (the host counts a player AFK without it)
EventResult ClientMode::OnKeyboardInput(const KeyboardInputEvent& event)
{
    if (event.pressed != 0)
    {
        clientSession.ReportActivity(GetSecondsSinceStart());
    }
    return EventResult::Continue;
}

// client: the window activated again is the player's activity (AFK)
void ClientMode::OnApplicationFocus(const ApplicationFocusEvent& event)
{
    if (event.active != 0)
    {
        clientSession.ReportActivity(GetSecondsSinceStart());
    }
}

void ClientMode::EnginePrepare()
{
    // the game lets one copy of itself run (its single-instance mutex): the server is a second one
    if (!EngineGame::ReleaseSingleInstanceMutex())
    {
        Log::Write("engine: the game's single-instance mutex is not released: a server may refuse to start");
    }
    // the community builds' library.dll: the server opens the log this game holds, or it ends at once
    if (!EngineGame::ReleaseCommunityPatchMemoryLog())
    {
        Log::Write("engine: the community patch's memory log is still held: a server may end at once");
    }
}

// client: the game turns its interface on for play (the Esc menu, inventory, map and the other
// keys of the interface) only when it changes to its play mode, and after a level load that comes at
// the end of the level's start cinematic (r1m1's trFirstRolik). A client does not run the level's
// own scripts, so without it the keys did nothing until the first cinematic shared with the host
// ended. Its first truck in the level asks for the play mode instead (LuaGame::ChangeModeToGame).
void ClientMode::EnterGameMode()
{
    // once per level, not inside a cutscene (the play mode would cut it): at its end then
    if (gameModeEntered || cinematicsManager.IsPlaying())
    {
        return;
    }
    gameModeEntered = true;
    if (LuaGame::ChangeModeToGame())
    {
        Log::Write("game mode: play mode asked for (the level's start cinematic is the host's)");
    }
    else
    {
        Log::Write("game mode: the switch to play mode failed: {}", LuaScript::GetLastError());
    }
}

void ClientMode::UpdateVoice(const Vector3* ownPosition, double now)
{
    const auto positionOf = [this, ownPosition](PlayerId playerId) -> std::optional<Vector3> {
        if (playerId == NetworkProtocol::UnassignedPlayerId)
        {
            return ownPosition != nullptr ? std::optional(*ownPosition) : std::nullopt;
        }
        Vector3 position;
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        return puppet != nullptr && puppet->GetPosition(position) ? std::optional(position) : std::nullopt;
    };
    voiceChat.Update(clientSession, positionOf, now);
    talkingIcon.SetShown(voiceChat.IsTalking());
    if (!configuration.voiceSpeakerIcon)
    {
        return;
    }
    std::vector<Vector3> points;
    // none over a window of the game (the map, the inventory, a talk) or in a cutscene
    if (EngineUserInterface::GetKeyboardWindow() == nullptr && !EngineGame::IsCinematicPlaying())
    {
        for (const PlayerId playerId : voiceChat.GetSpeakingPlayers(now))
        {
            if (const std::optional<Vector3> position = positionOf(playerId))
            {
                points.push_back(*position + Vector3(0.0f, SpeakerIconHeight, 0.0f));
            }
        }
    }
    speakerMarks.SetPoints(std::move(points));
}

void ClientMode::OnGunFireOrder(const GunFireOrderEvent& event)
{
    if (!started || event.vehicleObjectId != EngineGame::GetOwnPlayerVehicleId())
    {
        return;
    }
    // the gun ordered, or the members of a CompoundGun ordered (a side gun: the order goes to the part in its slot,
    // the weapons are its members one by one); none: a gadget (nitro), not a weapon
    const std::vector<EngineGun*> weapons = WrappedPlayerVehicle::Find().GetWeapons();
    std::uint16_t bit = 0;
    for (std::size_t index = 0; index < weapons.size() && index < 16; ++index)
    {
        if (weapons[index]->GetId() == event.gunObjectId || weapons[index]->GetParentId() == event.gunObjectId)
        {
            bit |= static_cast<std::uint16_t>(1u << index);
        }
    }
    if (bit == 0)
    {
        return;
    }
    heldWeaponsVehicleId = event.vehicleObjectId;
    if (event.fire != 0)
    {
        heldWeapons |= bit;
        pressedWeapons |= bit;
    }
    else
    {
        heldWeapons &= static_cast<std::uint16_t>(~bit);
    }
}

EventResult ClientMode::OnPlayerVehicleDestroyed(const PlayerVehicleDestroyedEvent& event)
{
    if (!session.IsStarted() || !levelPlayed)
    {
        return EventResult::Continue;
    }
    if (clientSession.GetJoinStep() != ClientSession::JoinStep::Playing)
    {
        return EventResult::Continue;  // not in the host's game yet: as alone
    }
    Log::Write("own truck destroyed (by object {}){}: no death screen", event.damageSourceObjectId,
               session.IsLocalPlayerDestroyed() ? " as the host decided" : ", the host decides");
    return EventResult::Block;
}

// client: the level's own barricades are not made - each game that loads the level keeps or
// removes them by its own chance (BarricadeRollEvent) -, the host's come with its scene objects
// (SceneObjects) when the truck spawns. Their children (walls, turret) are loaded only by them.
EventResult ClientMode::OnObjectCreating(ObjectCreatingEvent& event)
{
    if (!session.IsStarted() || SceneObjects::IsCreatingBarricade() ||
        !EnginePrototype::IsKindOf(event.prototypeId, EngineClasses::Barricade))
    {
        return EventResult::Continue;
    }
    Log::Write("barricade '{}' of the level not made: the host's come from the host", event.objectName);
    event.resultObjectId = -1;
    return EventResult::Block;
}

// client: a barricade of the host's (SceneObjects::Mirror) stays as the host's game has it: no roll.
EventResult ClientMode::OnBarricadeRoll([[maybe_unused]] BarricadeRollEvent& event)
{
    return SceneObjects::IsCreatingBarricade() ? EventResult::Block : EventResult::Continue;
}

EventResult ClientMode::FilterDamage(VehicleDamageEvent& event)
{
    if (!session.IsStarted() || !levelPlayed ||
        (clientSession.GetJoinStep() != ClientSession::JoinStep::Playing &&
         clientSession.GetJoinStep() != ClientSession::JoinStep::WaitingForPlace))
    {
        return EventResult::Continue;  // alone, or not in the server's level yet
    }
    const int ownTruckId = EngineGame::GetOwnPlayerVehicleId();
    if (ownTruckId >= 0 && event.damageSourceObjectId == ownTruckId && event.objectId != ownTruckId)
    {
        if (vehiclesManager.FindPlayerOfPuppet(event.objectId))
        {
            event.hitMarksOnly = 1;
            return EventResult::Block;
        }
        // a ram is the server's to work out (its contact, the truck's speed from its States): no prediction here, whose
        // damage the server's may not match
        return event.damageType == EngineVehicle::CollisionDamageType ? EventResult::Block : EventResult::Continue;
    }
    return EventResult::Block;
}

// client: in the host's level without its truck yet, a vehicle's spawn may be the level's own truck
// (FollowServer waits for it).
void ClientMode::OnVehicleSpawned([[maybe_unused]] const VehicleSpawnedEvent& event)
{
    if (session.IsStarted() && clientSession.GetJoinStep() == ClientSession::JoinStep::WaitingForPlace)
    {
        RequestRefresh();
    }
}

// client: the server runs the game's own get-unstuck routine on this player's puppet, so the key's
// request goes to the server and this game's routine does not run; the server's answer places the own
// truck where its routine left the puppet (PlaceOwnTruckUnstuck).
EventResult ClientMode::OnVehicleGetUnstuckAsked([[maybe_unused]] const VehicleGetUnstuckAskedEvent& event)
{
    if (!session.IsStarted() || !session.IsConnected())
    {
        return EventResult::Continue;  // a game played alone keeps the key
    }
    if (!clientSession.RequestGetUnstuck())
    {
        Log::Write("get unstuck: not sent to the host");
    }
    return EventResult::Block;
}

PlayerCard ClientMode::GetPlayerCard(PlayerId playerId) const
{
    const Session::PlayerCharacter character = session.GetPlayerCharacter(playerId);
    return {playerId, session.GetPlayerName(playerId), character.model, character.skin, character.cfg};
}

