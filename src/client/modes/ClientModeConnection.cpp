// ClientModeConnection.cpp - ClientMode's the connection to a server and the main menu's actions (ClientMode.h)

#include "client/modes/ClientMode.h"

#include "EngineProtocol.h"
#include "client/ClientSession.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include <algorithm>
#include <cstdint>
#include <format>
#include <optional>
#include <string>

namespace
{
    constexpr std::uint32_t LoopbackAddress = 0x7F000001;  // 127.0.0.1
    constexpr int MainMenuQuitMaximumAttempts = 5;
    // Back to menu: the game may ignore the first quit (in a cutscene it only ends the cutscene, as the game changes
    // its state), so it is posted again while the level stays
    constexpr double MainMenuQuitRetrySeconds = 2.0;
}

void ClientMode::AddMenuActions(MultiplayerMenu::Actions& menuActions)
{
    menuActions.connect = [this](const NetworkAddress& address, const std::string& name, std::string& status)
    {
        status = ConnectTo(address, name);
        return session.IsStarted();
    };
    menuActions.host = [this](int difficulty, const std::string& save, std::string& status)
    { return HostCooperative(difficulty, save, status); };
    menuActions.playAlone = [this] { PlayAlone(); };
    menuActions.backToMenu = [this] { BackToMenu(); };
    menuActions.respawn = [this] { clientSession.RequestRespawn(); };
    // "Your caravan got destroyed": the host-role player's choices, done by the server
    menuActions.restartNewGame = [this] { SendCaravanChoice(NetworkProtocol::HostRoleCommandKind::NewGame); };
    // the lobby's Start: the host-role player has the server run its level
    menuActions.startAdventure = [this]
    {
        adventureStartSent = clientSession.SendHostRoleCommand({NetworkProtocol::HostRoleCommandKind::StartAdventure});
        if (!adventureStartSent)
        {
            Log::Write("lobby: the start cannot go to the server");
        }
        RequestRefresh();
    };
    // its load window's load goes to the server (OnLoadGameRequest); closed without one, the caravan's window comes
    // back
    menuActions.restartLoadGame = [this]
    {
        const bool shown = EngineGame::ShowLoadWindow();
        if (!shown)
        {
            Log::Write("caravan: the load window cannot be opened");
        }
        RequestRefresh();
        return shown;
    };
    menuActions.closeServer = [this] { SendCaravanChoice(NetworkProtocol::HostRoleCommandKind::CloseServer); };
    // the host-role player's quit ends the server for the others
    menuActions.playerCount = [this]
    { return clientSession.IsLocalHostRole() ? std::max<std::size_t>(session.GetPlayerIds().size(), 1) - 1 : 0; };
    menuActions.savingIsHosts = [this]
    { return session.IsStarted() && session.IsConnected() && !clientSession.IsLocalHostRole(); };
}

// Host Cooperative's Start a new game (difficulty: the difficulty window's level) or Load (save:
// the load window's): the server starts on this PC with that game, this player connects to it with
// the server's key: the host role is its.
bool ClientMode::HostCooperative(int difficulty, const std::string& save, std::string& status)
{
    MultiplayerExtensionConfiguration server = configuration;
    std::string errorMessage;
    EnginePrepare();  // the server is a second game from this folder
    // the player sees which step failed, the log has the details
    const char* failure = nullptr;
    if (!MultiplayerExtensionConfiguration::LoadCoopMode(EngineProtocol::GetDataDirectory() / "coop-mode.toml", server,
                                                         errorMessage))
    {
        failure = "ep_mp_CannotStartServerSettings";
    }
    else if (!serverProcess.Start(difficulty, save, errorMessage))
    {
        failure = "ep_mp_CannotStartServerProcess";
    }
    if (failure != nullptr)
    {
        Log::Write("Host Cooperative: no server: {}", errorMessage);
        status = EngineTexts::Get(failure);
        return false;
    }
    // (the connection waits for the server's hosting, a few seconds into its start)
    status = ConnectTo(NetworkAddress{LoopbackAddress, server.port}, EngineTexts::Get("ep_mp_OwnServer"),
                       serverProcess.GetHostRoleKey());
    if (!session.IsStarted())
    {
        serverProcess.Terminate();
        return false;
    }
    return true;
}

// A client's Back to menu after the host went away: so is its level (a copy of it is all this
// game has): no server, and the main menu, as the in-game menu's "Quit to Main Menu".
void ClientMode::BackToMenu()
{
    PlayAlone();
    if (!levelPlayed)
    {
        return;
    }
    if (!EngineGame::QuitToMainMenu())
    {
        Log::Write("cannot go back to the main menu (the game's Esc menu has \"Quit to Main Menu\")");
        return;
    }
    mainMenuQuitAttempts = 1;
    scheduler.Cancel(mainMenuQuit);
    mainMenuQuit = scheduler.RunEvery(MainMenuQuitRetrySeconds, [this] { RepeatMainMenuQuit(); });
}

// A Back to menu the game did not act on: the level is still there, so the quit is posted again
// (a level's script may start a cutscene when the player's truck is destroyed, and a cutscene
// takes the first quit as its end). Loading the main menu stops it (OnLevelLoaded).
void ClientMode::RepeatMainMenuQuit()
{
    if (!levelPlayed || mainMenuQuitAttempts >= MainMenuQuitMaximumAttempts)
    {
        if (levelPlayed)
        {
            Log::Write("still in level '{}' after {} quits to the main menu (the game's Esc menu has \"Quit to Main "
                       "Menu\")",
                       levelName, mainMenuQuitAttempts);
        }
        scheduler.Cancel(mainMenuQuit);
        return;
    }
    ++mainMenuQuitAttempts;
    Log::Write("still in level '{}': quit to the main menu again (try {}, cutscene playing: {})", levelName,
               mainMenuQuitAttempts, EngineGame::IsCinematicPlaying());
    EngineGame::QuitToMainMenu();
}

// The server list's Connect: from now on this game is that host's client.
std::string ClientMode::ConnectTo(const NetworkAddress& serverAddress, const std::string& serverName,
                                      const std::string& hostRoleKey)
{
    session.Stop();
    menu.ForgetHostCooperativeLoad();
    clientSession.SetHostRoleKey(hostRoleKey);
    // the own server (Host Cooperative's, the one with a key) is waited for as long as its process runs
    clientSession.SetKeepConnecting(hostRoleKey.empty() ? std::function<bool()>() : [this] { return serverProcess.IsRunning(); });
    UseProfileName();
    std::string errorMessage;
    // no listening of its own: another game on this PC may host
    if (!transport.Open(0, &steam, [](const std::string& message) { Log::Write("{}", message); }, errorMessage))
    {
        Log::Write("cannot connect to {}: {}", serverAddress.ToString(), errorMessage);
        return EngineTexts::Format("ep_mp_NetworkError", {errorMessage});
    }
    ForgetRemoteGame();
    DisbandCaravan();  // the host's comes once the truck spawns
    levelLoadFailed = false;
    clientSession.Start(serverAddress, transport, [](const std::string& message) { Log::Write("{}", message); });
    connectedServerName = serverName;
    Log::Write("connecting to {} ('{}')", serverAddress.ToString(), serverName);
    // a friend's Join game reaches the same server; a server on this PC (Host Cooperative's) gives
    // its own address, the loopback one reaches nobody else
    if (serverAddress.IsSteam() || (serverAddress.ipAddress >> 24) != (LoopbackAddress >> 24))
    {
        steam.SetJoinAddress(serverAddress.ToString());
    }
    return DescribeConnection();
}

// A friend's Join game through Steam (or the command line Steam started this game with): connects as
// the server list's Connect does.
void ClientMode::JoinThroughSteam(const std::string& text)
{
    const std::optional<NetworkAddress> address = NetworkAddress::Parse(text, MultiplayerExtensionConfiguration::DefaultPort);
    if (!address)
    {
        Log::Write("Steam: cannot join '{}' (not an address)", text);
        return;
    }
    // shortcut: a join while playing or in a session is not followed; from the main menu it is
    if (levelPlayed || session.IsStarted())
    {
        Log::Write("Steam: the join of {} is not followed (in a game: from the main menu it is)", text);
        return;
    }
    menu.SetStatus(ConnectTo(*address, EngineTexts::Get("ep_mp_FriendThroughSteam")));
}

// The server list's status line.
std::string ClientMode::DescribeConnection() const
{
    if (!session.IsStarted())
    {
        return "";
    }
    // a Steam ID means nothing to a player: its host goes by its name alone
    const bool throughSteam = clientSession.GetServerAddress().IsSteam();
    const std::string server = throughSteam ? connectedServerName
                                            : std::format("{} ({})", connectedServerName, clientSession.GetServerAddress().ToString());
    switch (clientSession.GetJoinStep())
    {
    case ClientSession::JoinStep::Connecting:
        return throughSteam ? EngineTexts::Get("ep_mp_ConnectingThroughSteam") : EngineTexts::Format("ep_mp_ConnectingTo", {server});
    case ClientSession::JoinStep::ServerLost:
        return EngineTexts::Get(clientSession.GetServerFailure() == NetworkTransport::Failure::SteamUnavailable ? "ep_mp_SteamUnavailable"
                                : clientSession.GetServerFailure() == NetworkTransport::Failure::NoAnswer      ? "ep_mp_HostNoAnswer"
                                : clientSession.HasServerClosedConnection()                                     ? "ep_mp_HostClosedServer"
                                                                                                        : "ep_mp_HostConnectionLost");
    case ClientSession::JoinStep::WaitingForLevel:
        return EngineTexts::Format("ep_mp_WaitingForHostLevel", {server});
    case ClientSession::JoinStep::WaitingToJoin:
        return EngineTexts::Format("ep_mp_WaitingToJoin", {server});
    case ClientSession::JoinStep::LoadingLevel:
        return EngineTexts::Format(levelLoadFailed ? "ep_mp_CannotLoadLevel" : "ep_mp_LoadingLevel", {server, clientSession.GetServerLevelName()});
    case ClientSession::JoinStep::WaitingForPlace:
        return EngineTexts::Format("ep_mp_WaitingForPlace", {server});
    case ClientSession::JoinStep::Playing:
        break;
    }
    return EngineTexts::Format("ep_mp_PlayingOn", {server});
}

// The server list's status line, "Waiting for joining" while the host has not let this client
// in, and "Disconnected" once the host went away.
void ClientMode::ShowConnection()
{
    const std::string text = DescribeConnection();
    menu.SetStatus(text);
    const ClientSession::JoinStep step = clientSession.GetJoinStep();
    // (the host closed the server after the caravan was destroyed: "Your caravan got destroyed" says so)
    const bool client = session.IsStarted() && !IsCaravanClosedByHost();
    // In the main menu's scene the dialogs wait until the game shows its main menu: the debug
    // auto-connect's "Waiting for joining" opened in the scene's first tick, inside its load
    // (the level's first updates, before the menu is shown), and Cancel then left the scene without
    // the main menu.
    const bool dialogsShown = levelPlayed || menu.IsMainMenuShown();
    menu.SetWaitingForJoin(dialogsShown && client &&
                               (step == ClientSession::JoinStep::Connecting ||
                                step == ClientSession::JoinStep::WaitingForLevel ||
                                step == ClientSession::JoinStep::WaitingToJoin),
                           text);
    menu.SetServerLost(!dialogsShown || !client || !clientSession.HasLostServer() ? MultiplayerMenu::ServerLostWindow::None
                     : clientSession.GetJoinRefusal() == NetworkProtocol::JoinRefusal::NicknameTaken ? MultiplayerMenu::ServerLostWindow::NicknameTaken
                     : clientSession.GetJoinRefusal() == NetworkProtocol::JoinRefusal::Kicked ? MultiplayerMenu::ServerLostWindow::Kicked
                     : clientSession.GetJoinRefusal() == NetworkProtocol::JoinRefusal::Banned ? MultiplayerMenu::ServerLostWindow::Banned
                     : clientSession.GetJoinRefusal() == NetworkProtocol::JoinRefusal::Full ? MultiplayerMenu::ServerLostWindow::Full
                     : clientSession.GetServerFailure() == NetworkTransport::Failure::SteamUnavailable ? MultiplayerMenu::ServerLostWindow::SteamUnavailable
                     : clientSession.GetServerFailure() == NetworkTransport::Failure::NoAnswer ? MultiplayerMenu::ServerLostWindow::NoAnswer
                     : clientSession.HasServerClosedConnection() ? MultiplayerMenu::ServerLostWindow::Closed
                                                         : MultiplayerMenu::ServerLostWindow::ConnectionLost);
}

// client: the game's save window or quick save saves the game: the player with the host role has
// the host save it (its world, its trucks; a client's game holds copies), any other player none.
EventResult ClientMode::OnSaveGameRequest(SaveGameRequestEvent& event)
{
    if (!session.IsStarted())
    {
        return EventResult::Continue;  // a game of its own
    }
    const bool sent = clientSession.SendHostRoleCommand(
        {NetworkProtocol::HostRoleCommandKind::Save, event.saveName, event.description, event.quick != 0});
    event.result = sent ? 1 : 0;
    Log::Write("save: '{}' ('{}') {}", event.saveName, event.description,
               sent ? "goes to the host, which saves it" : "NOT saved (the host saves; only the host-role player asks)");
    return EventResult::Block;
}

// client: the game's load window or quick load loads a saved game: the player with the host role
// has the host load it (every player then joins its level), any other player none.
EventResult ClientMode::OnLoadGameRequest(LoadGameRequestEvent& event)
{
    if (!session.IsStarted())
    {
        return EventResult::Continue;
    }
    const bool sent = clientSession.SendHostRoleCommand({NetworkProtocol::HostRoleCommandKind::Load, event.saveName});
    event.result = sent ? 1 : 0;
    caravanChoiceMade = caravanChoiceMade || sent;  // (a load from "Your caravan got destroyed")
    Log::Write("load: '{}' {}", event.saveName,
               sent ? "goes to the host, which loads it" : "NOT loaded (the host loads; only the host-role player asks)");
    return EventResult::Block;
}

// client with the host role: a choice of "Your caravan got destroyed", done by the host.
void ClientMode::SendCaravanChoice(NetworkProtocol::HostRoleCommandKind kind)
{
    caravanChoiceMade = true;
    if (!clientSession.SendHostRoleCommand({kind}))
    {
        Log::Write("caravan: the choice cannot go to the host");
    }
    RequestRefresh();
}
