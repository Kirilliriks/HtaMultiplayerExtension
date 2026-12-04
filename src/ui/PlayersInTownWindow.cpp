// PlayersInTownWindow.cpp

#include "ui/PlayersInTownWindow.h"
#include "tools/PathText.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineNpc.h"
#include "objects/EngineWindow.h"
#include "ui/LayoutWindow.h"

#include <algorithm>
#include <string_view>

namespace
{
    constexpr const char* FrameLayoutFile = "playersintownwnd.xml";
    constexpr const char* BorderLayoutFile = "playersintownborder.xml";
    constexpr const char* ListLayoutFile = "playersintownlist.xml";
    constexpr const char* RowLayoutFile = "playersintownrow.xml";
    constexpr std::string_view FrameName = "MultiplayerExtensionPlayersInTown";
    constexpr std::string_view RowName = "MultiplayerExtensionPlayerInTown";
    constexpr std::string_view PortraitName = "wndPlayerModel";
    constexpr std::string_view NameButtonName = "btnPlayerName";
    constexpr int NameId = 700101;
    // as many as fit the list's height, a row's height apart from where the first row's layout puts it
    constexpr std::size_t MaximumRows = 5;
    // a hidden child: far off the screen (the panel keeps it, as it keeps its own)
    constexpr float HiddenPlace = -10000.0f;

    int GetPanelId()
    {
        return EngineUserInterface::GetWindowId(EngineWindows::MotherPanelName);
    }

    // The window of a page the column shows on: the town's own page, the pages with its people (the
    // bar, the additional building); null for another page.
    const char* GetPageWindowName(int panelPage)
    {
        switch (panelPage)
        {
        case EngineWindows::MotherPanelTownPage:
            return EngineWindows::TownName;
        case EngineWindows::MotherPanelBarPage:
            return EngineWindows::BarName;
        case EngineWindows::MotherPanelAdditionalBuildingPage:
            return EngineWindows::AdditionalBuildingName;
        default:
            return nullptr;
        }
    }

    // one of those pages, with its window in the panel already (the column comes with it): a page is a
    // child of the panel, shown by its own flag (EngineUserInterface::IsWindowShown tells of top windows).
    // The flag stays from the last time the page was open, so the parent tells it is open now.
    bool ShowsColumn(int panelPage)
    {
        const char* const windowName = GetPageWindowName(panelPage);
        const EngineWindow* const window =
            windowName != nullptr ? EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(windowName)) : nullptr;
        return window != nullptr && window->IsShown() && window->GetParent() != nullptr;
    }

    bool IsPageWindow(int windowId)
    {
        for (const char* const name : {EngineWindows::TownName, EngineWindows::BarName, EngineWindows::AdditionalBuildingName})
        {
            if (windowId >= 0 && windowId == EngineUserInterface::GetWindowId(name))
            {
                return true;
            }
        }
        return false;
    }
}

bool PlayersInTownWindow::Start(const std::filesystem::path& dataDirectory, InTownFunction newWanted,
                                InTownFunction newInTown, InTownFunction newTalkOpen, PlayersFunction newPlayers,
                                OwnPlayerFunction newOwnPlayer, ActionFunction newAction)
{
    wanted = std::move(newWanted);
    inTown = std::move(newInTown);
    talkOpen = std::move(newTalkOpen);
    players = std::move(newPlayers);
    ownPlayer = std::move(newOwnPlayer);
    action = std::move(newAction);
    frameLayoutFile = LayoutPath(dataDirectory, FrameLayoutFile);
    borderLayoutFile = LayoutPath(dataDirectory, BorderLayoutFile);
    listLayoutFile = LayoutPath(dataDirectory, ListLayoutFile);
    rowLayoutFile = LayoutPath(dataDirectory, RowLayoutFile);
    if (!RegisterListener<&PlayersInTownWindow::OnWindowCreated>() ||
        !RegisterListener<&PlayersInTownWindow::OnWindowShown>() ||
        !RegisterListener<&PlayersInTownWindow::OnWindowHidden>() ||
        !RegisterListener<&PlayersInTownWindow::OnWindowCommand>() ||
        !RegisterListener<&PlayersInTownWindow::OnWindowToFront>() ||
        !RegisterListener<&PlayersInTownWindow::OnMotherPanelPage>() ||
        !RegisterListener<&PlayersInTownWindow::OnCinematic>())
    {
        Log::Write("players in town: no column (the window events are not available)");
        UnregisterListeners();
        return false;
    }
    return true;
}

void PlayersInTownWindow::Refresh()
{
    Update(EngineUserInterface::GetMotherPanelPage());
}

void PlayersInTownWindow::Update(int panelPage)
{
    if (!HasPanel())
    {
        return;
    }
    // A town's entry opens the town's page before its cutscene ends: nothing of the column until then. A talk
    // shown in the panel leaves the panel's page as it was, the town's window under the talk's.
    const bool open = inTown && inTown() && EngineUserInterface::IsWindowShown(GetPanelId()) && !cinematicPlaying &&
                      !(talkOpen && talkOpen());
    // Once shown they stay while the panel is there: a leave's cinematic or a closing page ends "open" while
    // the panel still slides out. The panel's own hiding takes them (OnWindowHidden).
    frameShown = (open && panelPage >= 0) || (frameShown && EngineUserInterface::IsWindowShown(GetPanelId()));
    ShowAt(frame, frameShown, frameX, frameY);
    ShowAt(border, frameShown, frameX, frameY);
    const bool wanted = open && ShowsColumn(panelPage);
    if (wanted != shown)
    {
        Log::Write("players in town: {} (the panel's page {})", wanted ? "shown" : "hidden", panelPage);
    }
    else if (!wanted && GetPageWindowName(panelPage) != nullptr)
    {
        Log::Write("players in town: not shown on page {}: in a town {}, panel shown {}, cutscene {}, page window in the panel {}",
                   panelPage, inTown && inTown(), EngineUserInterface::IsWindowShown(GetPanelId()), cinematicPlaying,
                   ShowsColumn(panelPage));
    }
    if (wanted)
    {
        Show();
    }
    else
    {
        Hide();
    }
}

// The panel is made again with the interface (a level's load): the frame with it.
void PlayersInTownWindow::OnWindowCreated(const WindowCreatedEvent& event)
{
    if (event.windowId >= 0 && event.windowId == GetPanelId())
    {
        // a panel made for a game played alone gets nothing (its pointers of the old panel go all the same)
        AddToPanel(wanted && wanted() ? static_cast<EngineWindow*>(event.window) : nullptr);
    }
}

void PlayersInTownWindow::AddToCurrentPanel()
{
    const int panelId = GetPanelId();
    EngineWindow* const current = panelId >= 0 ? EngineUserInterface::GetWindow(panelId) : nullptr;
    if (current != nullptr && current->FindChild(FrameName) == nullptr)
    {
        AddToPanel(current);
    }
}

// The panel, the town's window, the bar's or the additional building's shown: the column comes with
// the page's window (and over it).
void PlayersInTownWindow::OnWindowShown(const WindowShownEvent& event)
{
    if (event.windowId == GetPanelId() || IsPageWindow(event.windowId))
    {
        Refresh();
    }
}

void PlayersInTownWindow::OnWindowHidden(const WindowHiddenEvent& event)
{
    if (!HasPanel())
    {
        return;
    }
    if (event.windowId == GetPanelId() && !EngineUserInterface::IsWindowShown(event.windowId))
    {
        Hide();
        frameShown = false;
        ShowAt(frame, false, frameX, frameY);
        ShowAt(border, false, frameX, frameY);
    }
    else if (IsPageWindow(event.windowId))
    {
        Refresh();
    }
}

EventResult PlayersInTownWindow::OnWindowCommand(const WindowCommandEvent& event)
{
    const auto* const window = static_cast<const EngineWindow*>(event.window);
    if (window == nullptr || event.commandType != EngineWindow::ClickedCommand || event.commandId != NameId ||
        window->GetName() != RowName)
    {
        return EventResult::Continue;
    }
    const auto row = std::ranges::find(rows, window);
    const auto index = static_cast<std::size_t>(row - rows.begin());
    if (row != rows.end() && index < rowPlayers.size() && rowPlayers[index] != ownPlayer() && action)
    {
        action(rowPlayers[index]);
    }
    return EventResult::Block;
}

// A page's window joins the panel by the panel's AddChild and MoveChildToFront, with no WindowShownEvent:
// the list starts its slide here, with the page's own. The panel itself comes to the front as it is shown:
// a town's entry selects the town's page before that, and the panel's WindowShownEvent comes only once it
// is closed, its modal loop being inside the Show.
void PlayersInTownWindow::OnWindowToFront(const WindowToFrontEvent& event)
{
    const auto* const window = static_cast<const EngineWindow*>(event.window);
    if (window == nullptr || !HasPanel())
    {
        return;
    }
    // A talk's window joins the panel the same way, in front of the frame, the list and the border: the list
    // goes. The talk's art covers the frame and the border, which stay under it.
    if (window == panel ||
        (event.parent == panel && (IsPageWindow(window->GetWindowId()) || window == EngineNpc::GetTalkWindow())))
    {
        Refresh();
    }
}

// The panel selected one of its pages (a tab, a key, a town's window): the column follows it. A page only
// selected may open later: only its window's joining the panel shows the list, not this.
void PlayersInTownWindow::OnMotherPanelPage(const MotherPanelPageEvent& event)
{
    if (event.opened != 0 || GetPageWindowName(event.page) == nullptr)
    {
        Update(event.page);
    }
}

void PlayersInTownWindow::OnCinematic(const CinematicEvent& event)
{
    if (event.stage == EngineProtocolCinematicStage_Started)
    {
        cinematicPlaying = true;
        Refresh();
    }
    else if (event.stage == EngineProtocolCinematicStage_Ended || event.stage == EngineProtocolCinematicStage_Skipped)
    {
        cinematicPlaying = false;
        Refresh();
    }
}

// The frame and its border at their layouts' place, hidden until they are needed. The list and its
// rows went with the old panel.
// shortcut: a list out of the panel when the interface is made again is not deleted with it (one small
// window per level load, its portraits empty); delete it then if that ever matters
void PlayersInTownWindow::AddToPanel(EngineWindow* newPanel)
{
    Forget();
    cinematicPlaying = false;
    if (newPanel == nullptr || newPanel->FindChild(FrameName) != nullptr)
    {
        return;
    }
    EngineWindow* const newFrame = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, frameLayoutFile);
    // added last, it would be drawn under the panel's background
    if (newFrame == nullptr || !newPanel->AddChild(newFrame) || !newPanel->MoveChildToFront(newFrame))
    {
        Log::Write("players in town: the frame was not added ({})", PathText(frameLayoutFile));
        return;
    }
    panel = newPanel;
    frame = newFrame;
    const EngineWindow::Rectangle place = frame->GetRectangle();
    frameX = place.x;
    frameY = place.y;
    ShowAt(frame, false, frameX, frameY);
    EngineWindow* const newBorder = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, borderLayoutFile);
    if (newBorder == nullptr || !newPanel->AddChild(newBorder))
    {
        Log::Write("players in town: the border was not added ({})", PathText(borderLayoutFile));
    }
    else
    {
        border = newBorder;
        ShowAt(border, false, frameX, frameY);
    }
    Log::Write("players in town: frame added to the in-game panel");
}

bool PlayersInTownWindow::HasPanel()
{
    if (panel != nullptr && EngineUserInterface::GetWindow(GetPanelId()) == panel)
    {
        return true;
    }
    Forget();
    return false;
}

void PlayersInTownWindow::Forget()
{
    panel = nullptr;
    frame = nullptr;
    border = nullptr;
    list = nullptr;
    rows.clear();
    rowPlayers.clear();
    shown = false;
    frameShown = false;
}

EngineWindow* PlayersInTownWindow::GetList()
{
    if (list == nullptr && !listFailed)
    {
        list = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, listLayoutFile);
        if (list == nullptr)
        {
            Log::Write("players in town: the list window was not made ({})", PathText(listLayoutFile));
            listFailed = true;
        }
    }
    return list;
}

// In front of the page's window, back to front: the frame, the list sliding in over it, the border over
// the list. As the bar's list, the list is a child of the panel, whose AddChild plays its show animation.
void PlayersInTownWindow::Show()
{
    if (frame == nullptr || GetList() == nullptr)
    {
        return;
    }
    // Before the rows: a model to load then costs this frame, and the list's slide has started with the
    // page's. A list still sliding out is still a child; AddChild ends its closing and slides it back in.
    if (!shown)
    {
        panel->AddChild(list);
    }
    Fill();
    panel->MoveChildToFront(frame);
    panel->MoveChildToFront(list);
    panel->MoveChildToFront(border);
    shown = true;
}

void PlayersInTownWindow::Hide()
{
    if (!shown)
    {
        return;
    }
    shown = false;
    if (EngineWindow* const parent = list != nullptr ? list->GetParent() : nullptr)
    {
        parent->RemoveChild(list);  // it slides out
    }
    for (EngineWindow* const row : rows)
    {
        if (EngineModelWindow* const portrait = row->FindChildAs<EngineModelWindow>(PortraitName))
        {
            portrait->ShowCharacter("", 0, 0);  // its model may go with the next level's load
        }
    }
    rowPlayers.clear();
}

// A row per player, each player's character loaded as it is shown; the rows not needed hidden.
void PlayersInTownWindow::Fill()
{
    if (GetList() == nullptr || !players)
    {
        return;
    }
    const std::vector<Player> shownPlayers = players();
    const std::size_t count = std::min(shownPlayers.size(), MaximumRows);
    std::vector<PlayerId> filled;
    for (std::size_t index = 0; index < count; ++index)
    {
        if (index == rows.size())
        {
            EngineWindow* const row = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, rowLayoutFile);
            if (row == nullptr || !list->AddChild(row))
            {
                Log::Write("players in town: a row was not added ({})", PathText(rowLayoutFile));
                break;
            }
            EngineModelWindow::CreateFromPattern(row->FindChild(PortraitName));
            if (rows.empty())
            {
                firstRowY = row->GetRectangle().y;
            }
            rows.push_back(row);
        }
        EngineWindow* const row = rows[index];
        const Player& player = shownPlayers[index];
        ShowAt(row, true, 0.0f, firstRowY + static_cast<float>(index) * row->GetRectangle().height);
        if (EngineWindow* const name = row->FindChild(NameButtonName))
        {
            name->SetText(player.name);
            name->SetEnabled(player.playerId != ownPlayer() && action);
        }
        ShowPlayerCharacter(row->FindChildAs<EngineModelWindow>(PortraitName), player);
        filled.push_back(player.playerId);
    }
    for (std::size_t index = filled.size(); index < rows.size(); ++index)
    {
        ShowAt(rows[index], false, 0.0f, 0.0f);
        if (EngineModelWindow* const portrait = rows[index]->FindChildAs<EngineModelWindow>(PortraitName))
        {
            portrait->ShowCharacter("", 0, 0);
        }
    }
    if (filled != rowPlayers)
    {
        Log::Write("players in town: {} player(s) shown", filled.size());
    }
    rowPlayers = std::move(filled);
}

void PlayersInTownWindow::ShowAt(EngineWindow* window, bool shownHere, float x, float y) const
{
    if (window != nullptr)
    {
        window->SetPosition(shownHere ? x : HiddenPlace, shownHere ? y : HiddenPlace);
    }
}
