// MultiplayerMenu.cpp

#include "ui/MultiplayerMenu.h"
#include "tools/PathText.h"

#include "multiplayer/Session.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "network/GnsTransport.h"
#include "objects/EngineClass.h"
#include "EngineProtocol.h"
#include "multiplayer/CoopSave.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/LayoutWindow.h"

#include <algorithm>
#include <array>
#include <charconv>
#include <cmath>
#include <format>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace
{
    // The game's windows (EngineWindows).
    constexpr const char* MainMenuWindowName = EngineWindows::MainMenuName;
    constexpr int NewGameId = EngineWindows::MainMenuNewGameId;
    constexpr int LoadGameId = EngineWindows::MainMenuLoadGameId;
    constexpr int QuitToMainMenuId = EngineWindows::GameMenuQuitToMainMenuId;  // the in-game menu's
    constexpr int QuitToWindowsId = EngineWindows::GameMenuQuitToWindowsId;
    constexpr std::int32_t GameMenuClickCommand = EngineWindows::GameMenuClickCommand;
    constexpr int ModalCloseId = EngineWindows::ModalCloseId;  // waitjoinwnd.xml's Cancel, quitconfirmwnd.xml's Back

    // The extension's button on the main menu.
    constexpr const char* MainMenuButtonFile = "mainmenubutton.xml";
    constexpr int MainMenuButtonId = 600107;
    constexpr std::string_view MainMenuButtonName = "itemMultiplayerExtension";
    // The buttons' background picture with 7 places instead of 6, between the same first and last
    // place, is the mod's override of the game's (GameDataOverrideSystem): override\data\if\ico\MainMenu\
    // menu_bkg.dds (the 1024 x 768 menu: 50 px apart instead of 60) and override\data\if\ico_hd\MainMenu\
    // menu_bkg.dds (the Community Remaster's 16:9 menu: 70 px apart instead of 84); PlaceMainMenuButton
    // spreads the buttons as evenly between the first and last place.

    // serverlistwnd.xml
    constexpr int ConnectId = 700001;
    constexpr int AddId = 700002;
    constexpr int DeleteId = 700003;
    constexpr int HostCooperativeId = 700005;
    constexpr std::string_view ListName = "wndServerList";
    constexpr std::string_view StatusName = "lblStatus";
    constexpr int RenameProfileId = 700007;
    constexpr std::string_view SelectedProfileName = "lblSelectedProfile";
    constexpr std::string_view ConnectButtonName = "btnConnect";
    constexpr std::string_view HostCooperativeButtonName = "btnHostCooperative";

    // A longer name does not fit the windows that show a player: no game with it until it is renamed.
    bool IsProfileNameTooLong()
    {
        return EngineGame::GetProfileName().size() > NetworkProtocol::MaximumPlayerNameLength;
    }

    // addserverwnd.xml
    constexpr int AddServerId = 700011;
    constexpr std::string_view NameEditName = "editName";
    constexpr std::string_view AddressEditName = "editAddress";
    constexpr std::string_view AddServerStatusName = "lblStatus";

    // renameprofilewnd.xml
    constexpr int ApplyProfileNameId = 700014;
    constexpr std::string_view ProfileEditName = "editName";
    constexpr std::string_view ProfileNameStatusName = "lblStatus";

    // hostcoopwnd.xml
    constexpr int HostNewGameId = 700021;
    constexpr int HostLoadGameId = 700022;

    // waitjoinwnd.xml
    constexpr std::string_view WaitingStatusName = "lblStatus";

    // respawnwnd.xml
    constexpr std::string_view TruckDestroyedStatusName = "lblStatus";
    constexpr std::string_view RespawnButtonName = "btnRespawn";
    constexpr std::string_view TruckDestroyedCaptionName = "lbl";
    constexpr int RespawnId = 700041;
    constexpr int SpectatePreviousId = 700042;
    constexpr int SpectateNextId = 700043;
    constexpr std::string_view SpectatorCameraButtonName = "btnSpectatorCamera";
    constexpr int SpectatorCameraId = 700044;

    // caravanhostwnd.xml
    constexpr int CaravanNewGameId = 700031;
    constexpr int CaravanLoadGameId = 700032;
    constexpr int CaravanCloseServerId = 700033;

    // caravanwaitwnd.xml
    constexpr std::string_view CaravanStatusName = "lblStatus";
    constexpr int CaravanQuitServerId = 700034;

    // lobbyhostwnd.xml, lobbywaitwnd.xml
    constexpr std::string_view LobbyStatusName = "lblStatus";
    constexpr int LobbyStartId = 700071;
    constexpr int LobbyQuitServerId = 700072;
    constexpr int LobbyCloseServerId = 700073;
    constexpr int LobbyPlayersPreviousId = 700074;
    constexpr int LobbyPlayersNextId = 700075;
    constexpr const char* LobbyPlayerCellFile = "lobbyplayercell.xml";

    // hostlostwnd.xml
    constexpr std::string_view ServerLostStatusName = "lblStatus";
    constexpr int ServerLostBackToMenuId = 700051;

    // quitconfirmwnd.xml
    constexpr std::string_view QuitConfirmTitleName = "lbl";
    constexpr int QuitConfirmYesId = 700061;

    // A dialog that was hidden but is still there after this long stays so (another modal window
    // of the game is over it): the others do not wait for it.
    constexpr auto ClosingWaitLimit = std::chrono::seconds(1);

    std::string Trim(std::string_view text)
    {
        const std::size_t first = text.find_first_not_of(" \t");
        if (first == std::string_view::npos)
        {
            return {};
        }
        return std::string(text.substr(first, text.find_last_not_of(" \t") - first + 1));
    }

    // "host", "host:port" or "steam:<Steam ID>" (taken as it is, the port unused); false when the port is not a
    // number 1..65535 or the Steam ID none.
    bool SplitAddress(std::string_view text, std::uint16_t defaultPort, std::string& host, std::uint16_t& port)
    {
        const std::string whole = Trim(text);
        if (whole.starts_with(NetworkAddress::SteamPrefix))
        {
            host = whole;
            port = defaultPort;
            return NetworkAddress::ParseSteam(whole).has_value();
        }
        const std::size_t colon = text.rfind(':');
        host = Trim(text.substr(0, colon));
        port = defaultPort;
        if (colon == std::string_view::npos)
        {
            return !host.empty();
        }
        const std::string portText = Trim(text.substr(colon + 1));
        unsigned value = 0;
        const auto [end, error] = std::from_chars(portText.data(), portText.data() + portText.size(), value);
        if (error != std::errc() || end != portText.data() + portText.size() || value == 0 || value > 65535)
        {
            return false;
        }
        port = static_cast<std::uint16_t>(value);
        return !host.empty();
    }
}

MultiplayerMenu::~MultiplayerMenu()
{
    // a lookup still running posts nothing more: the scheduler may end with the menu's owner
    std::lock_guard guard(lookup->lock);
    lookup->scheduler = nullptr;
}

bool MultiplayerMenu::Start(const std::filesystem::path& dataDirectory, std::uint16_t newDefaultPort,
                            Actions newActions, EngineProtocolScheduler& newScheduler)
{
    scheduler = &newScheduler;
    {
        std::lock_guard guard(lookup->lock);
        lookup->scheduler = scheduler;
    }
    defaultPort = newDefaultPort;
    actions = std::move(newActions);
    layoutDirectory = LayoutPath(dataDirectory);
    lobbyHostPlayers.SetCellLayout(GetLayoutPath(LobbyPlayerCellFile));
    lobbyClientPlayers.SetCellLayout(GetLayoutPath(LobbyPlayerCellFile));
    servers.Load(dataDirectory / "servers.toml");
    if (!RegisterListener<&MultiplayerMenu::OnWindowToFront>())
    {
        Log::Write("Esc menu: Save Game and Load Game may not look disabled (the event is not available)");
    }
    if (!RegisterListener<&MultiplayerMenu::OnWindowCreated>() || !RegisterListener<&MultiplayerMenu::OnWindowCommand>() ||
        !RegisterListener<&MultiplayerMenu::OnKeyboardInput>() || !RegisterListener<&MultiplayerMenu::OnLoadGameRequest>() ||
        !RegisterListener<&MultiplayerMenu::OnWindowShown>() || !RegisterListener<&MultiplayerMenu::OnWindowHidden>())
    {
        Log::Write("no Multiplayer Extension menu: the game's interface events are not available");
        UnregisterListeners();
        return false;
    }
    return true;
}

namespace
{
    constexpr std::uint32_t DisabledTextColor = 0xFFD8D8D8;  // as the disabled buttons of the mod's layouts

    bool IsSavingId(int commandId)
    {
        return commandId == EngineWindows::GameMenuSaveGameId || commandId == EngineWindows::GameMenuLoadGameId ||
               commandId == EngineWindows::GameMenuLoadLastGameId;
    }

    // its buttons that save or load, at any depth
    void DisableSavingButtons(EngineWindow* parent, int depth)
    {
        constexpr int MaximumDepth = 8;
        for (EngineWindow* child = depth < MaximumDepth ? parent->GetFirstChild() : nullptr; child != nullptr;
             child = child->GetNextSibling())
        {
            if (IsSavingId(child->GetCommandId()))
            {
                child->SetPane("PaneMpBtnGray1");  // a game's item, drawn as the mod's disabled buttons
                child->SetEnabled(false);
                child->SetTextColor(DisabledTextColor);
            }
            DisableSavingButtons(child, depth + 1);
        }
    }
}

// The main menu shown; the Esc menu. Both have Load Game: the saves are read again first, the server's
// (another process) among them.
void MultiplayerMenu::OnWindowShown(const WindowShownEvent& event)
{
    const bool mainMenu = event.windowId == EngineUserInterface::GetWindowId(MainMenuWindowName);
    if (mainMenu)
    {
        mainMenuShown = true;
        ReportWindowsChanged();
    }
    EngineWindow* const window = EngineUserInterface::GetWindow(event.windowId);
    const bool gameMenu = window != nullptr && window->IsKindOf(EngineClasses::GameMenuWindow);
    if ((mainMenu || gameMenu) && !EngineGame::RefreshSaveList())
    {
        Log::Write("the saves are not read again: the load window may miss the server's");
    }
}

// A client's Esc menu: saving and loading are the host's, the buttons look disabled. The menu is a modal
// window: its WindowShownEvent comes only once it is closed. It makes its items anew just before it
// becomes the active window, which brings it to the front, before its loop.
void MultiplayerMenu::OnWindowToFront(const WindowToFrontEvent& event)
{
    auto* const window = static_cast<EngineWindow*>(event.window);
    if (window != nullptr && window->IsKindOf(EngineClasses::GameMenuWindow) && IsSavingOff())
    {
        DisableSavingButtons(window, 0);
    }
}

// The event comes after every hide the UI manager was asked for: a modal under another one ignores
// it and stays shown.
void MultiplayerMenu::OnWindowHidden(const WindowHiddenEvent& event)
{
    const bool stillShown = EngineUserInterface::IsWindowShown(event.windowId);
    bool ours = false;
    if (event.windowId == EngineUserInterface::GetWindowId(MainMenuWindowName))
    {
        mainMenuShown = stillShown;
        ours = true;
    }
    for (Dialog* const dialog : dialogs)
    {
        if (dialog->windowId == event.windowId)
        {
            dialog->shown = stillShown;
            ours = true;
        }
    }
    // the load window hides itself before it loads the chosen save (LoadGameRequestEvent): the
    // load is known once that frame ended
    if (loadWindowFor != LoadWindowFor::None && !stillShown &&
        event.windowId == EngineUserInterface::GetWindowId(EngineWindows::LoadWindowName))
    {
        scheduler->RunNextFrame([this] {
            loadWindowFor = LoadWindowFor::None;
            ReportWindowsChanged();
        });
    }
    if (ours)
    {
        ReportWindowsChanged();
    }
}

void MultiplayerMenu::ReportWindowsChanged()
{
    if (actions.windowsChanged)
    {
        actions.windowsChanged();
    }
    RunWhenFree();
}

void MultiplayerMenu::SetStatus(const std::string& text)
{
    if (text != status)
    {
        status = text;
        ShowStatus();
    }
}

void MultiplayerMenu::SetWaitingForJoin(bool waiting, const std::string& text)
{
    if (!waiting && IsShown(waitingForJoin) && !waitingForJoin.closing)
    {
        connectedFromServerList = false;  // the host let the player in (or it went away): no list again
    }
    ShowOrHide(waitingForJoin, waiting, [this, &text](bool fresh) {
        if (fresh || text != waitingText)
        {
            waitingText = text;
            SetChildText(waitingForJoin, WaitingStatusName, text);
        }
    });
}

void MultiplayerMenu::SetSpectating(SpectatorWindow window, const std::string& text, bool respawnAvailable,
                                    const std::string& respawnTown, bool followsPlayerView)
{
    const bool respawn = respawnAvailable && window == SpectatorWindow::TruckDestroyed;
    ShowOrHide(truckDestroyed, window != SpectatorWindow::None,
               [this, window, &text, respawn, &respawnTown, followsPlayerView](bool fresh) {
        if (fresh || followsPlayerView != followsPlayerViewShown)
        {
            followsPlayerViewShown = followsPlayerView;
            SetChildText(truckDestroyed, SpectatorCameraButtonName,
                         EngineTexts::Get(followsPlayerView ? "ep_mp_CameraPlayerView" : "ep_mp_CameraFreeView"));
        }
        if (fresh || window != spectatorShown)
        {
            spectatorShown = window;
            SetChildText(truckDestroyed, TruckDestroyedCaptionName,
                         EngineTexts::Get(window == SpectatorWindow::ServerView ? "ep_mp_ServerView" : "ep_mp_TruckDestroyed"));
        }
        if (fresh || text != truckDestroyedText)
        {
            truckDestroyedText = text;
            SetChildText(truckDestroyed, TruckDestroyedStatusName, text);
        }
        if (fresh || respawn != respawnShownAvailable)
        {
            respawnShownAvailable = respawn;
            if (EngineWindow* const button = truckDestroyed.window->FindChild(RespawnButtonName))
            {
                button->SetEnabled(respawn);
            }
        }
        if (fresh || respawnTown != respawnTownShown)
        {
            respawnTownShown = respawnTown;
            SetChildText(truckDestroyed, RespawnButtonName,
                         respawnTown.empty() ? EngineTexts::Get("ep_mp_RespawnAtLastSave")
                                             : EngineTexts::Format("ep_mp_RespawnInTown", {respawnTown}));
        }
    });
}

void MultiplayerMenu::SetCaravanDestroyed(CaravanWindow window)
{
    ShowOrHide(caravanHost, window == CaravanWindow::Host && loadWindowFor != LoadWindowFor::Caravan, {});
    const bool client = window == CaravanWindow::ClientWaiting || window == CaravanWindow::ClientServerClosed;
    ShowOrHide(caravanClient, client, [this, window](bool fresh) {
        if (fresh || window != caravanClientShown)
        {
            caravanClientShown = window;
            SetChildText(caravanClient, CaravanStatusName,
                         EngineTexts::Get(window == CaravanWindow::ClientWaiting ? "ep_mp_WaitUntilHostRestarts" : "ep_mp_HostClosedServer"));
        }
    });
}

void MultiplayerMenu::SetLobby(LobbyWindow window, const std::vector<PlayerCard>& players)
{
    const auto update = [this, &players](Dialog& dialog, LobbyPlayersStrip& strip, const char* textId)
    {
        return [this, &players, &dialog, &strip, textId](bool fresh)
        {
            if (fresh || players.size() != lobbyShownCount)
            {
                lobbyShownCount = players.size();
                SetChildText(dialog, LobbyStatusName, EngineTexts::Format(textId, {std::to_string(players.size())}));
            }
            strip.Show(dialog.window, players);
        };
    };
    // a hidden lobby's portraits keep no model: the next level's load may take it (before
    // the shows: a modal's show returns only once it is closed again)
    if (window != LobbyWindow::Host)
    {
        lobbyHostPlayers.Hide(IsOpen(lobbyHost) ? lobbyHost.window : nullptr);
    }
    if (window != LobbyWindow::Client)
    {
        lobbyClientPlayers.Hide(IsOpen(lobbyClient) ? lobbyClient.window : nullptr);
    }
    ShowOrHide(lobbyHost, window == LobbyWindow::Host, update(lobbyHost, lobbyHostPlayers, "ep_mp_LobbyPlayers"));
    ShowOrHide(lobbyClient, window == LobbyWindow::Client,
               update(lobbyClient, lobbyClientPlayers, "ep_mp_LobbyWaiting"));
}

void MultiplayerMenu::SetServerLost(ServerLostWindow window)
{
    ShowOrHide(serverLost, window != ServerLostWindow::None, [this, window](bool fresh) {
        if (fresh || window != serverLostShown)
        {
            serverLostShown = window;
            SetChildText(serverLost, ServerLostStatusName,
                         EngineTexts::Get(window == ServerLostWindow::NicknameTaken      ? "ep_mp_NicknameTaken"
                                          : window == ServerLostWindow::Kicked           ? "ep_mp_Kicked"
                                          : window == ServerLostWindow::Banned           ? "ep_mp_Banned"
                                          : window == ServerLostWindow::Full             ? "ep_mp_ServerFull"
                                          : window == ServerLostWindow::Closed           ? "ep_mp_HostClosedServer"
                                          : window == ServerLostWindow::NoAnswer         ? "ep_mp_HostNoAnswer"
                                          : window == ServerLostWindow::SteamUnavailable ? "ep_mp_SteamUnavailable"
                                                                                       : "ep_mp_HostConnectionLost"));
            serverLost.fit.Apply(serverLost.window);
        }
    });
}

bool MultiplayerMenu::IsMainMenuShown() const
{
    return mainMenuShown;
}

void MultiplayerMenu::RequestMainMenuGame(bool newGame)
{
    pendingMainMenuGame = newGame;
    RunWhenFree();
}

void MultiplayerMenu::RequestMainMenuSave(const std::string& save)
{
    pendingSave = save;
    RunWhenFree();
}

// Only once the main menu is shown: the main menu scene's first ticks come from its load, before
// the menu is up, and a New Game sent from there was carried out twice (the level loaded, then
// loaded again over its start cinematic, which then could not be skipped).
bool MultiplayerMenu::StartMainMenuGame(bool newGame)
{
    if (!IsMainMenuShown() || IsAnyClosing())
    {
        return false;
    }
    EngineWindow* const mainMenu = EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(MainMenuWindowName));
    if (newGame && unattended)
    {
        // New Game runs its difficulty window's modal loop inside SendCommand: the next frame is in it
        scheduler->RunNextFrame([difficulty = unattendedDifficulty] {
            const int id = EngineUserInterface::GetWindowId(EngineWindows::RequestDifficultyName);
            EngineWindow* const window = EngineUserInterface::IsWindowShown(id) ? EngineUserInterface::GetWindow(id) : nullptr;
            auto* const levels = window != nullptr ? window->FindChildAs<EngineComboBoxWindow>(
                                                         EngineWindows::RequestDifficultyLevelsName)
                                                   : nullptr;
            if (difficulty >= 0 && (levels == nullptr || levels->SelectData(difficulty) < 0))
            {
                Log::Write("New Game: no difficulty {} in its window, the profile's own kept", difficulty);
            }
            const bool chosen = window != nullptr && window->SendCommand(EngineWindows::RequestDifficultyChooseId);
            Log::Write("New Game: {}", chosen ? std::format("difficulty {} chosen", difficulty) : "NO difficulty window to choose in");
        });
    }
    if (mainMenu == nullptr || !mainMenu->SendCommand(newGame ? NewGameId : LoadGameId))
    {
        return false;
    }
    Log::Write("main menu: {} started", newGame ? "New Game" : "Load Game");
    return true;
}

void MultiplayerMenu::RunWhenFree()
{
    if (scheduler == nullptr || scheduler->IsScheduled(freeTask))
    {
        return;
    }
    freeTask = scheduler->RunNextFrame([this] {
        if (!IsAnyClosing())  // else that dialog's hiding (or ClosingWaitLimit) comes here again
        {
            RunPending();
        }
    });
}

void MultiplayerMenu::RunPending()
{
    if (pendingMainMenuCommand != 0)
    {
        const int command = pendingMainMenuCommand;
        pendingMainMenuCommand = 0;
        EngineWindow* const mainMenu = EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(MainMenuWindowName));
        if (mainMenu == nullptr || !mainMenu->SendCommand(command))
        {
            loadWindowFor = LoadWindowFor::None;
            Log::Write("Host Cooperative: the main menu did not take command {}", command);
        }
    }
    if (pendingHostNewGame && IsMainMenuShown())
    {
        pendingHostNewGame = false;
        HostNewGame();  // returns once its difficulty window is closed again
    }
    if (pendingServerList && IsMainMenuShown())
    {
        pendingServerList = false;
        OpenServerList();  // returns once it is closed again
    }
    if (quitConfirmed)
    {
        // the Esc menu is still there: now it does what was clicked (and asks its own question)
        EngineWindow* const gameMenu = quitWindow;
        quitConfirmed = false;
        quitWindow = nullptr;
        if (gameMenu != nullptr && !gameMenu->SendCommand(quitCommandId, quitCommandType))
        {
            Log::Write("Esc menu: command {} not taken after Yes", quitCommandId);
        }
    }
    // the profile first: a new game is saved into it, a save is loaded from it
    if (!pendingProfile.empty() && IsMainMenuShown())
    {
        const std::string profile = std::exchange(pendingProfile, std::string());
        if (profile == EngineGame::GetProfileName())
        {
            Log::Write("main menu: profile '{}' in use already", profile);
        }
        else if (EngineGame::SetProfile(profile))
        {
            EngineGame::RefreshSaveList();
            Log::Write("main menu: profile '{}' in use", profile);
        }
        else
        {
            Log::Write("main menu: profile '{}' NOT in use (no such profile): '{}' stays", profile,
                       EngineGame::GetProfileName());
        }
    }
    // taken before it is sent: the main menu's New Game loads the level inside SendCommand
    if (pendingMainMenuGame && IsMainMenuShown())
    {
        const bool newGame = *pendingMainMenuGame;
        pendingMainMenuGame.reset();
        if (!StartMainMenuGame(newGame))
        {
            pendingMainMenuGame = newGame;  // the main menu is not shown: its showing comes here again
        }
    }
    if (!pendingSave.empty() && IsMainMenuShown())
    {
        const std::string save = std::exchange(pendingSave, std::string());
        const bool loaded = EngineGame::LoadSavedGame(save);
        Log::Write("main menu: saved game '{}' {}", save, loaded ? "loaded" : "NOT loaded (not a save of the current profile?)");
    }
}

bool MultiplayerMenu::IsShown(const Dialog& dialog) const
{
    return IsOpen(dialog) && dialog.shown;
}

void MultiplayerMenu::Hide(Dialog& dialog)
{
    if (!dialog.closing && IsShown(dialog))
    {
        EngineUserInterface::HideWindow(dialog.windowId);
        MarkClosing(dialog);
    }
}

void MultiplayerMenu::MarkClosing(Dialog& dialog)
{
    dialog.closing = true;
    dialog.closingSince = std::chrono::steady_clock::now();
    // a dialog still there after ClosingWaitLimit does not keep the others waiting
    constexpr double AfterLimitSeconds = 0.05;
    scheduler->RunAfter(std::chrono::duration<double>(ClosingWaitLimit).count() + AfterLimitSeconds,
                        [this] { ReportWindowsChanged(); });
}

bool MultiplayerMenu::IsAnyClosing()
{
    bool closing = false;
    for (Dialog* const dialog : dialogs)
    {
        if (dialog->closing && IsShown(*dialog) &&
            std::chrono::steady_clock::now() - dialog->closingSince < ClosingWaitLimit)
        {
            closing = true;
        }
        else if (dialog->closing)
        {
            if (IsShown(*dialog))
            {
                Log::Write("window {} still there after it was closed (under another one?)", dialog->layoutFile);
            }
            dialog->closing = false;
        }
    }
    return closing;
}

void MultiplayerMenu::ShowOrHide(Dialog& dialog, bool shown, const std::function<void(bool fresh)>& update)
{
    if (!shown)
    {
        Hide(dialog);
        return;
    }
    if (IsShown(dialog))
    {
        if (!dialog.closing && update)
        {
            update(false);
        }
        return;
    }
    // Not over another dialog of the menu: the one under it could not be hidden (the
    // client's "Waiting for joining" opened over "Your caravan got destroyed" when the host went
    // to the main menu, which then stayed into the next level). It opens once that one is gone.
    if (!dialog.failed && !IsAnyOtherShown(dialog))
    {
        Open(dialog, update ? std::function<void()>([&update] { update(true); }) : std::function<void()>());
    }
}

bool MultiplayerMenu::IsAnyOtherShown(const Dialog& dialog) const
{
    for (const Dialog* const other : dialogs)
    {
        if (other != &dialog && IsShown(*other))
        {
            return true;
        }
    }
    return false;
}

void MultiplayerMenu::SetChildText(Dialog& dialog, std::string_view childName, const std::string& text)
{
    if (EngineWindow* const child = dialog.window->FindChild(childName))
    {
        child->SetText(text);
        dialog.fit.Apply(dialog.window);
    }
}

std::filesystem::path MultiplayerMenu::GetLayoutPath(const char* layoutFile) const
{
    return layoutDirectory / layoutFile;
}

void MultiplayerMenu::OnWindowCreated(const WindowCreatedEvent& event)
{
    if (event.className != nullptr && event.className == EngineClasses::MainMenuWindow.GetName())
    {
        mainMenuShown = false;  // a new main menu (the main menu's scene loads): shown later
        AddMainMenuButton(static_cast<EngineWindow*>(event.window));
    }
}

void MultiplayerMenu::AddMainMenuButton(EngineWindow* mainMenu)
{
    if (mainMenu->FindChild(MainMenuButtonName) != nullptr)
    {
        return;
    }
    EngineWindow* const button =
        EngineUserInterface::CreateWindowFromLayout(EngineClasses::ButtonWindow, GetLayoutPath(MainMenuButtonFile));
    // added last, it would be drawn under the background
    if (button == nullptr || !mainMenu->AddChild(button) || !mainMenu->MoveChildToFront(button))
    {
        Log::Write("main menu: the Multiplayer Extension button was not added ({})", PathText(GetLayoutPath(MainMenuButtonFile)));
        return;
    }
    PlaceMainMenuButton(mainMenu, button);
    Log::Write("main menu: Multiplayer Extension button added");
}

// The button joins the menu's column of buttons (those as wide as Load Game and in line with it)
// below Load Game, in its size; the column keeps its first and last rows, its buttons evenly apart
// between them. The column is the game's layout's: 1024 x 768 or a 16:9 interface's.
void MultiplayerMenu::PlaceMainMenuButton(EngineWindow* mainMenu, EngineWindow* button)
{
    const EngineWindow* const load = mainMenu->FindChild(EngineWindows::MainMenuLoadGameName);
    if (load == nullptr)
    {
        return;  // the layout's place
    }
    const EngineWindow::Rectangle loadPlace = load->GetRectangle();
    std::vector<EngineWindow*> column;
    for (EngineWindow* child = mainMenu->GetFirstChild(); child != nullptr; child = child->GetNextSibling())
    {
        const EngineWindow::Rectangle place = child->GetRectangle();
        if (child != button && std::abs(place.x - loadPlace.x) < 1.0f && std::abs(place.width - loadPlace.width) < 1.0f)
        {
            column.push_back(child);
        }
    }
    std::ranges::sort(column, {}, [](const EngineWindow* window) { return window->GetRectangle().y; });
    const auto loadAt = std::ranges::find(column, load);
    if (column.size() < 2 || loadAt == column.end())
    {
        return;
    }
    const float first = column.front()->GetRectangle().y;
    const float step = (column.back()->GetRectangle().y - first) / static_cast<float>(column.size());
    column.insert(loadAt + 1, button);
    button->SetRectangle({loadPlace.x, 0.0f, loadPlace.width, loadPlace.height});
    for (std::size_t row = 0; row < column.size(); ++row)
    {
        column[row]->SetPosition(column[row]->GetRectangle().x, first + step * static_cast<float>(row));
    }
}

EventResult MultiplayerMenu::OnWindowCommand(const WindowCommandEvent& event)
{
    const bool clicked = event.commandType == EngineWindow::ClickedCommand;
    if (AskBeforeQuitting(event))
    {
        return EventResult::Block;
    }
    // a command of the Esc menu may make its items anew (another page, back from one)
    if (IsSavingOff() && scheduler != nullptr && event.window != nullptr &&
        static_cast<EngineWindow*>(event.window)->IsKindOf(EngineClasses::GameMenuWindow))
    {
        scheduler->RunNextFrame([this, windowId = static_cast<EngineWindow*>(event.window)->GetWindowId()]
        {
            EngineWindow* const window = EngineUserInterface::GetWindow(windowId);
            if (window != nullptr && window->IsKindOf(EngineClasses::GameMenuWindow) && IsSavingOff())
            {
                DisableSavingButtons(window, 0);
            }
        });
    }
    if (IsSavingOff() && IsSavingId(event.commandId) &&
        (clicked || event.commandType == EngineWindows::GameMenuClickCommand) && event.window != nullptr &&
        static_cast<EngineWindow*>(event.window)->IsKindOf(EngineClasses::GameMenuWindow))
    {
        Log::Write("Esc menu: saving and loading are the host's");
        return EventResult::Block;
    }
    // a click of 1..3 ends a modal window (OK, Cancel, Close): it closes itself
    if (clicked && event.commandId >= 1 && event.commandId <= 3)
    {
        for (Dialog* const dialog : dialogs)
        {
            if (IsOpen(*dialog) && event.window == dialog->window)
            {
                MarkClosing(*dialog);
            }
        }
    }
    if (event.commandId == MainMenuButtonId && clicked)
    {
        OpenServerList();
        return EventResult::Block;
    }
    // the main menu's own New Game / Load Game (Host Cooperative sends them without this event)
    if ((event.commandId == NewGameId || event.commandId == LoadGameId) && clicked &&
        event.window == EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(MainMenuWindowName)))
    {
        loadWindowFor = LoadWindowFor::None;
        actions.playAlone();
        return EventResult::Continue;
    }
    // a dialog of the menu: its own handler (nothing: not one of its commands)
    for (Dialog* const dialog : dialogs)
    {
        if (IsOpen(*dialog) && event.window == dialog->window && dialog->onCommand != nullptr)
        {
            if (const std::optional<EventResult> result = (this->*dialog->onCommand)(event, clicked))
            {
                return *result;
            }
        }
    }
    return EventResult::Continue;
}

std::optional<EventResult> MultiplayerMenu::OnServerListCommand(const WindowCommandEvent& event, bool clicked)
{
    switch (event.commandId)
    {
    case RenameProfileId:
        if (clicked)
        {
            OpenRenameProfile();
        }
        return EventResult::Block;
    case ConnectId:
        if (clicked)
        {
            ConnectToSelected();
        }
        return EventResult::Block;
    case AddId:
        if (clicked)
        {
            OpenAddServer();
        }
        return EventResult::Block;
    case DeleteId:
        if (clicked)
        {
            DeleteSelected();
        }
        return EventResult::Block;
    case HostCooperativeId:
        if (clicked)
        {
            Open(hostCooperative);
        }
        return EventResult::Block;
    default:
        break;
    }
    const EngineWindow* const list = serverList.window->FindChild(ListName);
    if (list != nullptr && event.sender == list && event.commandType == EngineListBoxWindow::ItemChosenCommand)
    {
        ConnectToSelected();
        return EventResult::Block;
    }
    return std::nullopt;
}

std::optional<EventResult> MultiplayerMenu::OnAddServerCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != AddServerId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        AddServerFromDialog();
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnRenameProfileCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != ApplyProfileNameId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        RenameProfile();
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnHostCooperativeCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != HostNewGameId && event.commandId != HostLoadGameId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        HostCooperative(event.commandId == HostNewGameId);
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnWaitingForJoinCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != ModalCloseId || !clicked)
    {
        return std::nullopt;
    }
    pendingServerList = connectedFromServerList;  // back to the list it was connected from
    connectedFromServerList = false;
    RunWhenFree();
    actions.playAlone();
    return EventResult::Continue;  // it closes itself
}

std::optional<EventResult> MultiplayerMenu::OnServerLostCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != ServerLostBackToMenuId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        Hide(serverLost);
        actions.backToMenu();
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnQuitConfirmCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != QuitConfirmYesId && event.commandId != ModalCloseId)
    {
        return std::nullopt;
    }
    if (!clicked)
    {
        return event.commandId == QuitConfirmYesId ? EventResult::Block : EventResult::Continue;
    }
    if (event.commandId == ModalCloseId)
    {
        quitWindow = nullptr;
        return EventResult::Continue;  // it closes itself
    }
    // the Esc menu's command goes once this dialog is gone (RunWhenFree): the game's own question
    // is a modal window too, which must not open over this one
    Hide(quitConfirm);
    quitConfirmed = true;
    RunWhenFree();
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnTruckDestroyedCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId == RespawnId)
    {
        if (clicked)
        {
            actions.respawn();
        }
        return EventResult::Block;
    }
    if (event.commandId == SpectatePreviousId || event.commandId == SpectateNextId)
    {
        if (clicked && actions.spectate)
        {
            actions.spectate(event.commandId == SpectatePreviousId ? -1 : 1);
        }
        return EventResult::Block;
    }
    if (event.commandId == SpectatorCameraId)
    {
        if (clicked && actions.switchSpectatorCamera)
        {
            actions.switchSpectatorCamera();
        }
        return EventResult::Block;
    }
    return std::nullopt;
}

std::optional<EventResult> MultiplayerMenu::OnCaravanHostCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != CaravanNewGameId && event.commandId != CaravanLoadGameId && event.commandId != CaravanCloseServerId)
    {
        return std::nullopt;
    }
    if (!clicked)
    {
        return EventResult::Block;
    }
    Hide(caravanHost);
    if (event.commandId == CaravanLoadGameId)
    {
        EngineGame::RefreshSaveList();  // (the server's saves among them)
    }
    if (event.commandId == CaravanNewGameId)
    {
        actions.restartNewGame();
    }
    else if (event.commandId == CaravanLoadGameId && actions.restartLoadGame())
    {
        loadWindowFor = LoadWindowFor::Caravan;  // a cancel brings this window back
    }
    else
    {
        actions.closeServer();
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnCaravanClientCommand(const WindowCommandEvent& event, bool clicked)
{
    if (event.commandId != CaravanQuitServerId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        Hide(caravanClient);
        actions.backToMenu();
    }
    return EventResult::Block;
}

// a lobby's < / > of its players' strip
std::optional<EventResult> MultiplayerMenu::ScrollLobbyPlayers(LobbyPlayersStrip& strip, const WindowCommandEvent& event,
                                                               bool clicked)
{
    if (event.commandId != LobbyPlayersPreviousId && event.commandId != LobbyPlayersNextId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        strip.Scroll(event.commandId == LobbyPlayersPreviousId ? -1 : 1);
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnLobbyHostCommand(const WindowCommandEvent& event, bool clicked)
{
    if (const std::optional<EventResult> scrolled = ScrollLobbyPlayers(lobbyHostPlayers, event, clicked))
    {
        return scrolled;
    }
    if (event.commandId != LobbyStartId && event.commandId != LobbyCloseServerId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        Hide(lobbyHost);
        if (event.commandId == LobbyStartId)
        {
            actions.startAdventure();
        }
        else
        {
            actions.backToMenu();  // the host-role player leaves: the server closes
        }
    }
    return EventResult::Block;
}

std::optional<EventResult> MultiplayerMenu::OnLobbyClientCommand(const WindowCommandEvent& event, bool clicked)
{
    if (const std::optional<EventResult> scrolled = ScrollLobbyPlayers(lobbyClientPlayers, event, clicked))
    {
        return scrolled;
    }
    if (event.commandId != LobbyQuitServerId)
    {
        return std::nullopt;
    }
    if (clicked)
    {
        Hide(lobbyClient);
        actions.backToMenu();
    }
    return EventResult::Block;
}

// The host-role player's Esc menu Quit to Main Menu / Quit to Windows while others play: first
// "Players in server: N" / "Are you sure?" (the click waits in quitWindow until Yes).
bool MultiplayerMenu::AskBeforeQuitting(const WindowCommandEvent& event)
{
    if ((event.commandId != QuitToMainMenuId && event.commandId != QuitToWindowsId) ||
        (event.commandType != EngineWindow::ClickedCommand && event.commandType != GameMenuClickCommand) ||
        event.window == nullptr || !static_cast<EngineWindow*>(event.window)->IsKindOf(EngineClasses::GameMenuWindow))
    {
        return false;
    }
    const std::size_t players = actions.playerCount ? actions.playerCount() : 0;
    if (players == 0 || quitConfirmed)
    {
        return false;  // the game's own question only
    }
    quitWindow = static_cast<EngineWindow*>(event.window);
    quitCommandId = event.commandId;
    quitCommandType = event.commandType;
    if (!Open(quitConfirm, [this, players] {
            SetChildText(quitConfirm, QuitConfirmTitleName, EngineTexts::Format("ep_mp_PlayersInServerCount", {std::to_string(players)}));
        }))
    {
        quitWindow = nullptr;
        return false;
    }
    return true;
}

bool MultiplayerMenu::IsOpen(const Dialog& dialog) const
{
    return dialog.window != nullptr && EngineUserInterface::GetWindow(dialog.windowId) == dialog.window;
}

EngineWindow* MultiplayerMenu::Create(Dialog& dialog)
{
    if (!IsOpen(dialog))
    {
        // new, or the UI manager is not the one it was added to
        dialog.window =
            EngineUserInterface::CreateWindowFromLayout(EngineClasses::ModalWindow, GetLayoutPath(dialog.layoutFile));
        dialog.windowId = dialog.window != nullptr ? EngineUserInterface::AddWindow(dialog.window) : -1;
        dialog.closing = false;
        dialog.shown = false;
        // a lobby's strip knows its dialog by its address alone, which a new window may take again
        if (&dialog == &lobbyHost)
        {
            lobbyHostPlayers.Hide(nullptr);
        }
        else if (&dialog == &lobbyClient)
        {
            lobbyClientPlayers.Hide(nullptr);
        }
        if (dialog.windowId < 0)
        {
            Log::Write("window {} not opened", PathText(GetLayoutPath(dialog.layoutFile)));
            dialog.window = nullptr;
            dialog.failed = true;
            return nullptr;
        }
    }
    return dialog.window;
}

bool MultiplayerMenu::Open(Dialog& dialog, const std::function<void()>& fill)
{
    if (IsShown(dialog))
    {
        return true;
    }
    if (IsAnyClosing() || Create(dialog) == nullptr)
    {
        return false;
    }
    if (fill)
    {
        fill();
    }
    dialog.fit.Apply(dialog.window);  // the layout's own texts too
    dialog.shown = true;
    // a modal's ShowWindow returns once its loop ended: from then on it is shown only while the game
    // still shows it (the hidden event comes while it still looks shown)
    const bool opened = EngineUserInterface::ShowWindow(dialog.windowId);
    if (!opened && !dialog.showRefused)
    {
        Log::Write("window {} not shown: the game refused it", dialog.layoutFile);
    }
    dialog.showRefused = !opened;
    dialog.shown = opened && EngineUserInterface::IsWindowShown(dialog.windowId);
    if (!dialog.shown)
    {
        ReportWindowsChanged();  // its hidden event, which came before, still saw it shown
    }
    return true;
}

void MultiplayerMenu::OpenServerList()
{
    Open(serverList, [this] {
        FillList();
        ShowStatus();
        ShowProfile();
    });
}

// The profile's name is the player's name in the game. While it is too long for the windows that show it
// the status line says so, and neither Connect nor Host Cooperative work until Rename profile changes it.
void MultiplayerMenu::ShowProfile()
{
    const std::string profile = EngineGame::GetProfileName();
    const bool tooLong = IsProfileNameTooLong();
    SetChildText(serverList, SelectedProfileName, EngineTexts::Format("ep_mp_SelectedProfile", {profile}));
    for (const std::string_view name : {ConnectButtonName, HostCooperativeButtonName})
    {
        if (EngineWindow* const button = serverList.window->FindChild(name))
        {
            button->SetEnabled(!tooLong);
        }
    }
}

void MultiplayerMenu::OpenRenameProfile()
{
    Open(renameProfile, [this] {
        SetChildText(renameProfile, ProfileEditName, EngineGame::GetProfileName());
        SetChildText(renameProfile, ProfileNameStatusName, "");
    });
}

// A name the game takes closes the window. Otherwise it stays open with the reason, so the player
// corrects what was typed.
void MultiplayerMenu::RenameProfile()
{
    const EngineWindow* const edit = renameProfile.window->FindChild(ProfileEditName);
    if (edit == nullptr)
    {
        return;
    }
    const std::string name(edit->GetText());
    const std::string oldName = EngineGame::GetProfileName();
    const auto result = name.size() > NetworkProtocol::MaximumPlayerNameLength ? EngineProtocolProfileRename_Invalid
                                                                               : EngineGame::RenameProfile(name);
    switch (result)
    {
    case EngineProtocolProfileRename_Done:
        // the co-op saves know a player by the name it played with, its first characters of a long one
        CoopSave::RenamePlayerInSaves(EngineProtocol::GetGameDirectory() / "data" / "profiles" / name / "saves",
                                      oldName.substr(0, NetworkProtocol::MaximumPlayerNameLength), name);
        Hide(renameProfile);
        SetStatus(EngineTexts::Format("ep_mp_ProfileRenamed", {name}));
        ShowProfile();
        return;
    case EngineProtocolProfileRename_Empty:
        SetChildText(renameProfile, ProfileNameStatusName, EngineTexts::Get("EmptyProfileName"));
        break;
    case EngineProtocolProfileRename_Exists:
        SetChildText(renameProfile, ProfileNameStatusName, EngineTexts::Get("ProfileExists"));
        break;
    case EngineProtocolProfileRename_Invalid:
        SetChildText(renameProfile, ProfileNameStatusName,
                     EngineTexts::Format("ep_mp_ProfileNameInvalid", {std::to_string(NetworkProtocol::MaximumPlayerNameLength)}));
        break;
    default:
        SetChildText(renameProfile, ProfileNameStatusName, EngineTexts::Get("ep_mp_ProfileRenameFailed"));
        break;
    }
    renameProfile.fit.Apply(renameProfile.window);
}

// The name's field takes no more than the windows can show of a name.
EventResult MultiplayerMenu::OnKeyboardInput(const KeyboardInputEvent& event)
{
    if (!IsOpen(renameProfile) || event.character < 0x20 || event.character == 0x7F)
    {
        return EventResult::Continue;
    }
    const EngineWindow* const edit = renameProfile.window->FindChild(ProfileEditName);
    return edit != nullptr && EngineUserInterface::GetKeyboardWindow() == edit &&
                   edit->GetText().size() >= NetworkProtocol::MaximumPlayerNameLength
               ? EventResult::Block
               : EventResult::Continue;
}

void MultiplayerMenu::FillList()
{
    EngineListBoxWindow* const list = serverList.window->FindChildAs<EngineListBoxWindow>(ListName);
    if (list == nullptr)
    {
        return;
    }
    list->Clear();
    for (const ServerEntry& entry : servers.GetEntries())
    {
        list->AddItem(entry.Describe());
    }
}

void MultiplayerMenu::ShowStatus()
{
    if (!IsOpen(serverList))
    {
        return;
    }
    if (EngineWindow* const line = serverList.window->FindChild(StatusName))
    {
        // a too long profile name's notice waits for no message: nothing can be joined until it is renamed
        line->SetText(!status.empty()          ? status
                      : IsProfileNameTooLong() ? EngineTexts::Format("ep_mp_ProfileNameTooLong", {std::to_string(NetworkProtocol::MaximumPlayerNameLength)})
                                               : EngineTexts::Get(servers.GetEntries().empty() ? "ep_mp_AddServerToConnect" : "ep_mp_ChooseServer"));
        serverList.fit.Apply(serverList.window);
    }
}

void MultiplayerMenu::ConnectToSelected()
{
    if (IsProfileNameTooLong())
    {
        return;  // a double click on the list: its button is disabled
    }
    const EngineListBoxWindow* const list = serverList.window->FindChildAs<EngineListBoxWindow>(ListName);
    const int selection = list != nullptr ? list->GetSelection() : -1;
    if (selection < 0 || static_cast<std::size_t>(selection) >= servers.GetEntries().size())
    {
        SetStatus(EngineTexts::Get("ep_mp_ChooseServerFirst"));
        return;
    }
    if (resolving)
    {
        return;  // the lookup before connects
    }
    const ServerEntry entry = servers.GetEntries()[static_cast<std::size_t>(selection)];
    resolving = true;
    SetStatus(EngineTexts::Format("ep_mp_LookingUpServer", {entry.address}));
    std::thread([this, shared = lookup, entry] {
        std::string error;
        std::optional<NetworkAddress> address = GnsTransport::Resolve(entry.address, entry.port, error);
        std::lock_guard guard(shared->lock);
        if (shared->scheduler != nullptr)
        {
            shared->scheduler->Post([this, entry, address, error] { ConnectToResolved(entry, address, error); });
        }
    }).detach();
}

void MultiplayerMenu::ConnectToResolved(const ServerEntry& entry, const std::optional<NetworkAddress>& address,
                                        const std::string& error)
{
    resolving = false;
    if (!IsShown(serverList))
    {
        Log::Write("server list: {} looked up after the list closed: not connected", entry.address);
        SetStatus({});
        return;
    }
    if (!address)
    {
        SetStatus(EngineTexts::Format("ep_mp_ServerNotFound", {entry.address}));
        Log::Write("server list: {}", error);
        return;
    }
    std::string connectStatus;
    const bool connecting = actions.connect(*address, entry.name, connectStatus);
    SetStatus(connectStatus);
    if (connecting)
    {
        // closed before "Waiting for joining" opens over it: under it, it could not be closed and
        // would stay over the host's level
        Hide(serverList);
        connectedFromServerList = true;
    }
}

void MultiplayerMenu::DeleteSelected()
{
    const EngineListBoxWindow* const list = serverList.window->FindChildAs<EngineListBoxWindow>(ListName);
    const int selection = list != nullptr ? list->GetSelection() : -1;
    if (selection < 0 || static_cast<std::size_t>(selection) >= servers.GetEntries().size())
    {
        SetStatus(EngineTexts::Get("ep_mp_ChooseServerFirst"));
        return;
    }
    servers.Remove(static_cast<std::size_t>(selection));
    servers.Save();
    FillList();
    ShowStatus();
}

void MultiplayerMenu::OpenAddServer()
{
    Open(addServer, [this] {
        for (const std::string_view name : {NameEditName, AddressEditName, AddServerStatusName})
        {
            SetChildText(addServer, name, "");
        }
    });
}

void MultiplayerMenu::AddServerFromDialog()
{
    const EngineWindow* const nameEdit = addServer.window->FindChild(NameEditName);
    const EngineWindow* const addressEdit = addServer.window->FindChild(AddressEditName);
    if (nameEdit == nullptr || addressEdit == nullptr)
    {
        return;
    }
    ServerEntry entry;
    if (!SplitAddress(addressEdit->GetText(), defaultPort, entry.address, entry.port))
    {
        // stays open: an empty field, a bad port or Steam ID
        SetChildText(addServer, AddServerStatusName, EngineTexts::Get("ep_mp_InvalidAddress"));
        return;
    }
    entry.name = Trim(nameEdit->GetText());
    if (entry.name.empty())
    {
        entry.name = entry.address;
    }
    servers.Add(std::move(entry));
    servers.Save();
    Hide(addServer);
    if (IsOpen(serverList))
    {
        FillList();
        ShowStatus();
    }
}

// Host Cooperative's Start a new game / Load, once both dialogs are gone (the game's difficulty
// window or load window must not open over them): the difficulty window, or the main menu's load
// window whose load starts the server (OnLoadGameRequest).
void MultiplayerMenu::HostCooperative(bool newGame)
{
    Hide(hostCooperative);
    if (EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(MainMenuWindowName)) == nullptr)
    {
        Log::Write("Host Cooperative: no main menu ({})", MainMenuWindowName);
        return;
    }
    Hide(serverList);
    if (newGame)
    {
        pendingHostNewGame = true;
    }
    else
    {
        pendingMainMenuCommand = LoadGameId;
        loadWindowFor = LoadWindowFor::HostCooperative;
    }
    RunWhenFree();
}

// The load window Host Cooperative's Load opened loads a save: not in this game, the co-op server it
// starts loads it, and this game joins it (its level comes from there). Any other load is the game's.
EventResult MultiplayerMenu::OnLoadGameRequest(LoadGameRequestEvent& event)
{
    if (loadWindowFor != LoadWindowFor::HostCooperative)
    {
        return EventResult::Continue;
    }
    std::string hostStatus;
    event.result = actions.host(-1, event.saveName, hostStatus) ? 1 : 0;
    SetStatus(hostStatus);
    return EventResult::Block;
}

// Host Cooperative's Start a new game: the difficulty window the main menu's New Game shows (the
// game's own, shown the same way: its modal loop runs inside the show, its choice goes into the
// profile), then the server starts with that difficulty. The main menu's New Game itself does not
// run: it would start the level in this game.
void MultiplayerMenu::HostNewGame()
{
    const int id = EngineUserInterface::GetWindowId(EngineWindows::RequestDifficultyName);
    if (id < 0 || !EngineUserInterface::ShowWindow(id))
    {
        Log::Write("Host Cooperative: no difficulty window: the profile's own difficulty");
    }
    EngineWindow* const window = id >= 0 ? EngineUserInterface::GetWindow(id) : nullptr;
    const auto* const levels =
        window != nullptr ? window->FindChildAs<EngineComboBoxWindow>(EngineWindows::RequestDifficultyLevelsName) : nullptr;
    const int difficulty = levels != nullptr ? levels->GetSelectedData() : -1;
    std::string hostStatus;
    const bool hosting = actions.host(difficulty, "", hostStatus);
    SetStatus(hostStatus);
    if (!hosting)
    {
        OpenServerList();  // with why
    }
}
