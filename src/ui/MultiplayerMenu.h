// MultiplayerMenu.h
//
// The mod's windows in the game's own look (EngineProtocol's UI events and windows):
//  - a "Multiplayer Extension" button in the main menu, below "Load Game" (the buttons below it
//    move down to make room, on the mod's override of their background with a place more:
//    game_files/override/data);
//  - the server list it opens (ui\serverlistwnd.xml, a copy of the Change Profile dialog): the
//    saved servers (ServerList, servers.toml), Connect, Add, Delete, Host Cooperative, Exit, and
//    a status line;
//  - "Add server" (ui\addserverwnd.xml, a copy of New Profile): a name and "host", "host:port" or
//    "steam:<Steam ID>", and a line that says when the address is none of them;
//  - "Host Cooperative" (ui\hostcoopwnd.xml): Start a new game or Load. The game starts the co-op
//    server and joins it (Actions::host): Start a new game first shows the game's own difficulty
//    window (New Game's), its choice is the server's new game's; Load opens the main menu's load
//    window, and its load (the menu's OnLoadGameRequest, blocked) starts the server with that save.
//    The main menu's own New Game and Load Game start a singleplayer game (Actions::playAlone);
//  - "Waiting for joining" (ui\waitjoinwnd.xml): after Connect, until the host lets the player
//    in (SetWaitingForJoin), with what it waits for and Cancel (Actions::playAlone). Connect
//    closes the server list first (a modal left under "Waiting for joining" cannot be closed any
//    more and came back over the host's level once the player spawned); Cancel opens it again;
//  - a client's "Disconnected" (ui\hostlostwnd.xml) once the host went away (SetServerLost): "Host
//    closed the server" or "Host connection has lost (Crash/Network problems)", and Back to menu
//    (Actions::backToMenu);
//  - the host-role player's "Players in server: N" / "Are you sure?" (ui\quitconfirmwnd.xml) before the Esc
//    menu's Quit to Main Menu or Quit to Windows does what it does, while players are connected
//    (Actions::playerCount): Yes sends the Esc menu that command again, Back closes it;
//  - "Your truck got destroyed" (ui\respawnwnd.xml, at the bottom of the screen): while the
//    player watches a teammate, who it is and "Respawn" (Actions::respawn: next to the story teller);
//  - "Your caravan got destroyed" when every player's truck is: the host-role player's
//    (ui\caravanhostwnd.xml) with Start a new game, Load save and Close server and quit
//    (Actions::restartNewGame, restartLoadGame - hidden while the load window it opened is shown,
//    back once it closed without a load -, closeServer), a client's (ui\caravanwaitwnd.xml)
//    with "Wait until host restarts" or "Host has closed the server" and Quit server
//    (Actions::backToMenu);
//  - the lobby (a dedicated server holds its level until the host-role player starts): the
//    host-role player's (ui\lobbyhostwnd.xml) with "Connected players: N", Start caravan
//    adventure (Actions::startAdventure) and Close server and quit (Actions::backToMenu: the
//    host-role player leaves, the server closes), the others' (ui\lobbywaitwnd.xml) with the same and
//    "Waiting for the host to start", Quit server (Actions::backToMenu); both over a black screen,
//    the players in the lobby above their frame (LobbyPlayersStrip).
// The layouts are files of the extension (data\extensions\multiplayer-extension\ui), the game's
// files stay as they are. They are the game's modal windows (ModalWnd), which nest: showing one
// runs the game's loop until it ends, and only the top one can end (the game ignores the end of
// another, which then stays modal under the new one, and the main menu never comes back). So a
// dialog is hidden once, and shown only once no dialog of the menu is closing (one that
// shows a state, e.g. "Waiting for joining", also waits until no other dialog of the menu is shown). Connecting and hosting are the extension's (Actions); the menu only
// resolves the address (on a thread of its own: a host name's lookup blocks) and shows what SetStatus says.

#pragma once

#include "listeners/EngineListener.h"
#include "network/NetworkAddress.h"
#include "tools/EngineProtocolScheduler.h"
#include "tools/WindowFit.h"
#include "ui/LobbyPlayersStrip.h"
#include "ui/ServerList.h"

#include <optional>

#include <array>
#include <chrono>
#include <cstdint>
#include <filesystem>
#include <functional>
#include <memory>
#include <mutex>
#include <string>
#include <string_view>

class EngineWindow;

class MultiplayerMenu : public EngineListener
{
public:
    // What the menu asks the extension to do.
    struct Actions
    {
        // Connects to a server chosen in the list; false (status: why) when it cannot.
        std::function<bool(const NetworkAddress& address, const std::string& name, std::string& status)> connect;
        // Host Cooperative: this game starts the co-op server and joins it, with a new game of that
        // difficulty (Start a new game: the difficulty window's level index, -1: the profile's own) or
        // with that saved game (Load: the load window's save folder; empty: a new game); false (status:
        // why) when it cannot.
        std::function<bool(int difficulty, const std::string& save, std::string& status)> host;
        // The main menu's own New Game or Load Game, or Cancel while waiting for joining: a
        // singleplayer game, no host, no server.
        std::function<void()> playAlone;
        // A client's Back to menu after the host went away (and its Quit server when the caravan
        // is destroyed): no host, no server, and the game leaves the host's level for the main menu.
        std::function<void()> backToMenu;
        // Respawn: the own truck is destroyed, a new one is asked for (next to the story teller).
        std::function<void()> respawn;
        // the spectating window's < / >: -1 the player before the watched one, 1 the one after
        std::function<void(int step)> spectate;
        // the spectating window's camera button: free view <-> the watched player's view
        std::function<void()> switchSpectatorCamera;
        // The host-role player's "Your caravan got destroyed": Start a new game, Load save (true:
        // the load window opens) and Close server and quit, done by the server.
        std::function<void()> restartNewGame;
        std::function<bool()> restartLoadGame;
        std::function<void()> closeServer;
        // The lobby's Start caravan adventure (the host-role player's): the host runs its level.
        std::function<void()> startAdventure;
        // the other players a quit ends the server for (0: none; the host-role player's quit closes
        // it); the Esc menu's Quit to Main Menu and Quit to Windows ask first while there are some.
        std::function<std::size_t()> playerCount;
        // Saving and loading are the host's (its co-op save): true while this game is a client of
        // one - the Esc menu's Save Game, Load Game and Load Last Game are greyed out and do nothing.
        // true: this player's Esc menu has Save Game and Load Game greyed (a client without the
        // host role: saving and loading are the host-role player's)
        std::function<bool()> savingIsHosts;
        // A dialog of the menu or the game's main menu was shown or hidden: a dialog that waited
        // for it may open now (the Set... functions are called again).
        std::function<void()> windowsChanged;
    };

    // Which "Your caravan got destroyed" window is shown.
    enum class CaravanWindow
    {
        None,
        Host,                // Start a new game, Load save, Close server and quit
        ClientWaiting,       // "Wait until host restarts", Quit server
        ClientServerClosed,  // "Host has closed the server", Quit server
    };

    ~MultiplayerMenu() override;

    // Registers the UI events; false when this game build has none (logged), the mod then runs
    // without its menu. dataDirectory: the extension's folder (ui\ and servers.toml); scheduler:
    // what opens a dialog or sends the main menu a command (outside any event), it stays.
    bool Start(const std::filesystem::path& dataDirectory, std::uint16_t defaultPort, Actions actions,
               EngineProtocolScheduler& scheduler);

    // The status line of the server list ("Connected to ...").
    void SetStatus(const std::string& text);

    // Whether "Waiting for joining" is shown (a client the host has not let in yet), and what it
    // waits for. The Set... functions are called when what they show may have changed, at the
    // start of a frame (a dialog is a modal window); a dialog another one keeps closed opens with
    // the next call (Actions::windowsChanged).
    void SetWaitingForJoin(bool waiting, const std::string& text);

    // Which client's "Disconnected" window is shown (the host went away).
    enum class ServerLostWindow
    {
        None,
        Closed,          // "Host closed the server": it said so
        ConnectionLost,  // "Host connection has lost (Crash/Network problems)": nothing comes
        NicknameTaken,   // another player plays with this nickname
        Kicked,          // an admin or the caravan's vote removed this player
        Banned,          // the server's ban list has this player
        Full,            // the server has as many players as its max-players
        NoAnswer,        // the connection never came up: the host did not answer
        SteamUnavailable,  // the connection never came up: this PC cannot reach Steam's relays
    };
    void SetServerLost(ServerLostWindow window);

    // The spectating window (respawnwnd.xml: the camera follows a teammate's truck, < / > switch it):
    // "Your truck got destroyed" (the player's truck), "Server view" (a dedicated server's shown
    // window: no Respawn) or none; what it says (who is watched), whether Respawn can be pressed, the
    // town Respawn names (the shown name of the town the story teller is in, where the new truck starts;
    // empty: next to the story teller) and the camera's mode its camera button shows (the watched
    // player's view, else free view).
    enum class SpectatorWindow
    {
        None,
        TruckDestroyed,
        ServerView,
    };
    void SetSpectating(SpectatorWindow window, const std::string& text, bool respawnAvailable,
                       const std::string& respawnTown, bool followsPlayerView);

    // Which "Your caravan got destroyed" window is shown.
    void SetCaravanDestroyed(CaravanWindow window);

    // Which lobby window is shown, with the players waiting in the lobby.
    enum class LobbyWindow
    {
        None,
        Host,    // Start caravan adventure
        Client,  // waiting for the host-role player's start, Quit server
    };
    void SetLobby(LobbyWindow window, const std::vector<PlayerCard>& players);

    // The game shows its main menu window. In the main menu's scene a dialog waits for it: the
    // scene's first ticks come from its load (the level's first updates), before the game shows the
    // main menu, and a modal dialog shown there runs the game's loop inside that load.
    bool IsMainMenuShown() const;

    // The main menu's own New Game (or Load Game), as Host Cooperative sends it, once the main
    // menu is shown and no dialog is closing (a caravan's restart from the level: the main menu's
    // scene loads first). Pending until then.
    void RequestMainMenuGame(bool newGame);
    // The current profile's saved game of that folder name, loaded once the main menu is shown as
    // its Load Game window does (a dedicated server's start: no window to choose it in).
    void RequestMainMenuSave(const std::string& save);
    // A dedicated server: the profile its game and save are in, made the one in use in the main
    // menu before the game the requests above start (empty: the one in use).
    void RequestMainMenuProfile(const std::string& profile) { pendingProfile = profile; }
    bool IsMainMenuGamePending() const { return pendingMainMenuGame.has_value() || !pendingSave.empty(); }
    // A connection starts: a later load window is the Esc menu's, whose load goes to the server.
    void ForgetHostCooperativeLoad()
    {
        if (loadWindowFor == LoadWindowFor::HostCooperative)
        {
            loadWindowFor = LoadWindowFor::None;
        }
    }
    // No player at this game (a dedicated server): New Game's difficulty window is chosen at once,
    // with this level (its index; -1: the profile's own).
    void SetUnattended(int difficulty)
    {
        unattended = true;
        unattendedDifficulty = difficulty;
    }

private:
    void OnWindowCreated(const WindowCreatedEvent& event);
    EventResult OnWindowCommand(const WindowCommandEvent& event);
    void OnWindowShown(const WindowShownEvent& event);
    void OnWindowToFront(const WindowToFrontEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);
    void ReportWindowsChanged();
    // What waits for the dialogs to be gone runs at the start of the next frame where none is
    // closing: the Esc menu's command after Yes, the main menu's after Host Cooperative or a
    // caravan's restart, the server list after Cancel (each opens a modal window or loads a level).
    void RunWhenFree();
    void RunPending();
    bool StartMainMenuGame(bool newGame);
    bool IsSavingOff() const { return actions.savingIsHosts && actions.savingIsHosts(); }

    void AddMainMenuButton(EngineWindow* mainMenu);
    static void PlaceMainMenuButton(EngineWindow* mainMenu, EngineWindow* button);
    void OpenServerList();
    void OpenAddServer();
    void OpenRenameProfile();
    void ConnectToSelected();
    // The server's address looked up: connects while the server list is still shown.
    void ConnectToResolved(const ServerEntry& entry, const std::optional<NetworkAddress>& address,
                           const std::string& error);
    void DeleteSelected();
    void AddServerFromDialog();
    void HostCooperative(bool newGame);
    void HostNewGame();
    bool AskBeforeQuitting(const WindowCommandEvent& event);
    void FillList();
    void ShowProfile();
    void RenameProfile();
    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    EventResult OnLoadGameRequest(LoadGameRequestEvent& event);
    void ShowStatus();

    // A dialog's handler of a command of its window (a button's click, a list's choice): what the event gets, or
    // nothing when the command is none of its own. clicked: a button's click (else another of its commands).
    using CommandHandler = std::optional<EventResult> (MultiplayerMenu::*)(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnServerListCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnAddServerCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnRenameProfileCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnHostCooperativeCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnWaitingForJoinCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnServerLostCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnQuitConfirmCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnTruckDestroyedCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnCaravanHostCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnCaravanClientCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnLobbyHostCommand(const WindowCommandEvent& event, bool clicked);
    std::optional<EventResult> OnLobbyClientCommand(const WindowCommandEvent& event, bool clicked);
    static std::optional<EventResult> ScrollLobbyPlayers(LobbyPlayersStrip& strip, const WindowCommandEvent& event,
                                                         bool clicked);

    // One of the mod's dialogs, created when first opened.
    struct Dialog
    {
        const char* layoutFile = nullptr;
        CommandHandler onCommand = nullptr;  // its window's commands
        EngineWindow* window = nullptr;
        int windowId = -1;
        bool failed = false;  // its layout could not be opened (logged once, not tried again)
        // from its ShowWindow until its WindowHiddenEvent: set before the show, as a modal's
        // ShowWindow returns only once its loop ended
        bool shown = false;
        // hidden, or closing itself (a click of 1..3), until the game took it away
        bool closing = false;
        bool showRefused = false;  // the game's ShowWindow refused it (logged once until it shows)
        std::chrono::steady_clock::time_point closingSince{};
        WindowFit fit;  // its windows widened for its texts (a language's longer ones)
    };
    // Made (when first needed), fill sets its texts, then shown; false when it cannot be or a
    // dialog is still closing. The game's ShowWindow of a modal returns only once it is closed
    // again: everything it shows is set before.
    bool Open(Dialog& dialog, const std::function<void()>& fill = {});
    EngineWindow* Create(Dialog& dialog);
    bool IsOpen(const Dialog& dialog) const;  // made, in the current interface
    bool IsShown(const Dialog& dialog) const;
    void Hide(Dialog& dialog);
    void MarkClosing(Dialog& dialog);
    bool IsAnyClosing();
    bool IsAnyOtherShown(const Dialog& dialog) const;
    // Shows the dialog or hides it. update(fresh) brings its texts up to date: fresh before it is
    // shown (its texts are the layout's), then on every call while it is shown. It is not shown
    // while another dialog of the menu is (that one is hidden first, on its own call).
    void ShowOrHide(Dialog& dialog, bool shown, const std::function<void(bool fresh)>& update);
    void SetChildText(Dialog& dialog, std::string_view childName, const std::string& text);
    std::filesystem::path GetLayoutPath(const char* layoutFile) const;

    EngineProtocolScheduler* scheduler = nullptr;
    EngineProtocolScheduler::Handle freeTask = 0;  // RunWhenFree's
    std::filesystem::path layoutDirectory;  // relative to the game folder, as the game's own
    std::uint16_t defaultPort = 0;
    Actions actions;
    ServerList servers;
    // Connect's lookup of the server's address runs on a thread of its own (a host name's lookup blocks) and posts
    // its result to the scheduler, which the menu takes away as it ends (the thread is not waited for: the menu
    // may end under the loader lock, where no thread ends).
    struct Lookup
    {
        std::mutex lock;
        EngineProtocolScheduler* scheduler = nullptr;  // lock
    };
    std::shared_ptr<Lookup> lookup = std::make_shared<Lookup>();
    bool resolving = false;  // a lookup runs: Connect waits for it
    Dialog serverList{"serverlistwnd.xml", &MultiplayerMenu::OnServerListCommand};
    Dialog addServer{"addserverwnd.xml", &MultiplayerMenu::OnAddServerCommand};
    Dialog renameProfile{"renameprofilewnd.xml", &MultiplayerMenu::OnRenameProfileCommand};
    Dialog hostCooperative{"hostcoopwnd.xml", &MultiplayerMenu::OnHostCooperativeCommand};
    Dialog waitingForJoin{"waitjoinwnd.xml", &MultiplayerMenu::OnWaitingForJoinCommand};
    Dialog truckDestroyed{"respawnwnd.xml", &MultiplayerMenu::OnTruckDestroyedCommand};
    Dialog caravanHost{"caravanhostwnd.xml", &MultiplayerMenu::OnCaravanHostCommand};
    Dialog caravanClient{"caravanwaitwnd.xml", &MultiplayerMenu::OnCaravanClientCommand};
    Dialog serverLost{"hostlostwnd.xml", &MultiplayerMenu::OnServerLostCommand};
    Dialog quitConfirm{"quitconfirmwnd.xml", &MultiplayerMenu::OnQuitConfirmCommand};
    Dialog lobbyHost{"lobbyhostwnd.xml", &MultiplayerMenu::OnLobbyHostCommand};
    Dialog lobbyClient{"lobbywaitwnd.xml", &MultiplayerMenu::OnLobbyClientCommand};
    const std::array<Dialog*, 12> dialogs{&serverList,  &addServer,     &renameProfile, &hostCooperative, &waitingForJoin,
                                          &truckDestroyed, &caravanHost, &caravanClient, &serverLost,
                                          &quitConfirm, &lobbyHost,     &lobbyClient};
    std::string truckDestroyedText;
    bool respawnShownAvailable = false;
    std::string respawnTownShown;  // the town Respawn names (empty: next to the story teller)
    SpectatorWindow spectatorShown = SpectatorWindow::None;
    bool followsPlayerViewShown = false;  // what the spectating window's camera button says
    CaravanWindow caravanClientShown = CaravanWindow::None;  // what the client's says now
    std::size_t lobbyShownCount = 0;  // the players the lobby's window says now
    LobbyPlayersStrip lobbyHostPlayers;    // in lobbyHost
    LobbyPlayersStrip lobbyClientPlayers;  // in lobbyClient
    ServerLostWindow serverLostShown = ServerLostWindow::None;  // what it says now
    // the Esc menu's command that waits for Yes (quitWindow null: none), and after Yes until the
    // dialog is gone (quitConfirmed)
    EngineWindow* quitWindow = nullptr;
    int quitCommandId = 0;
    std::int32_t quitCommandType = 0;
    bool quitConfirmed = false;
    int pendingMainMenuCommand = 0;  // Host Cooperative's Load Game, once its dialogs are gone
    bool connectedFromServerList = false;  // "Waiting for joining"'s Cancel opens the server list again
    bool pendingServerList = false;        // after that Cancel, once its dialog is gone
    bool pendingHostNewGame = false;  // Host Cooperative's Start a new game: its difficulty window, once its dialogs are gone
    // who opened the load window shown (until it is hidden)
    enum class LoadWindowFor
    {
        None,
        HostCooperative,  // its load starts the server with that save
        Caravan,          // "Your caravan got destroyed"'s Load save: that window comes back after a cancel
    };
    LoadWindowFor loadWindowFor = LoadWindowFor::None;
    std::optional<bool> pendingMainMenuGame;  // RequestMainMenuGame: New Game (true) / Load Game
    std::string pendingSave;                  // RequestMainMenuSave
    std::string pendingProfile;               // RequestMainMenuProfile
    bool unattended = false;
    int unattendedDifficulty = -1;
    std::string waitingText;
    std::string status;
    bool mainMenuShown = false;  // WindowShownEvent / WindowHiddenEvent of the game's main menu
};
