// LobbyPlayersStrip.cpp

#include "ui/LobbyPlayersStrip.h"
#include "tools/PathText.h"

#include "logging/Log.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <string_view>

namespace
{
    constexpr std::string_view PortraitName = "wndPlayerModel";
    constexpr std::string_view NameButtonName = "btnPlayerName";
    constexpr std::string_view PreviousName = "btnPlayersPrev";
    constexpr std::string_view NextName = "btnPlayersNext";
    constexpr std::string_view StatusName = "lblStatus";
    constexpr std::string_view FrameName = "wndMainFrame";
    // The row lies under the status line, in the middle of the dialog's frame, which grows with a long
    // status text. The rectangles are the layouts' as mapped onto this interface's screen, which the
    // dialog's size does not tell (a 16:9 interface scales a layout by its height and centres it).
    constexpr float RowGap = 0.125f;     // between the line and the row, in the line's heights
    constexpr float CellGap = 1.0f / 12.0f;  // between two cells, in a cell's widths
    constexpr std::size_t Places = 3;

    // A child shown in the dialog, or taken out of it while it is not needed. Not moved off the
    // screen: the dialog's WindowFit grows the dialog until every child fits it, and one far away
    // made it as wide as the distance, centred off the screen.
    // shortcut: a child out of the dialog when the interface is made again is not deleted with it
    // (a few small windows per lobby); delete it then if that ever matters
    void SetInDialog(EngineWindow* dialog, EngineWindow* child, bool inDialog)
    {
        if (child == nullptr || (child->GetParent() == dialog) == inDialog)
        {
            return;
        }
        if (!inDialog)
        {
            dialog->RemoveChild(child);
        }
        else if (dialog->AddChild(child))
        {
            dialog->MoveChildToFront(child);  // added last, it would be drawn under the dialog's background
        }
    }
}

void LobbyPlayersStrip::Show(EngineWindow* dialog, const std::vector<PlayerCard>& shown)
{
    if (dialog == nullptr)
    {
        return;
    }
    if (dialog != owner)
    {
        owner = dialog;
        cells.clear();
        first = 0;
        previous = dialog->FindChild(PreviousName);
        next = dialog->FindChild(NextName);
    }
    else if (shown == players && !cells.empty())
    {
        return;
    }
    players = shown;
    Place();
}

void LobbyPlayersStrip::Scroll(int step)
{
    if (owner == nullptr || players.size() <= Places)
    {
        return;
    }
    const std::size_t last = players.size() - Places;
    first = step < 0 ? (first > 0 ? first - 1 : 0) : std::min(first + 1, last);
    Place();
}

void LobbyPlayersStrip::Hide(EngineWindow* dialog)
{
    if (dialog == nullptr)
    {
        owner = nullptr;  // its cells went with the interface
        cells.clear();
        return;
    }
    if (dialog != owner || players.empty())
    {
        return;  // nothing shown in it
    }
    for (EngineWindow* const cell : cells)
    {
        if (EngineModelWindow* const portrait = cell->FindChildAs<EngineModelWindow>(PortraitName))
        {
            portrait->ShowCharacter("", 0, 0);
        }
    }
    players.clear();
}

// The players from the first shown on, in the middle of the frame; the arrows, beside the places, only
// while some do not fit.
void LobbyPlayersStrip::Place()
{
    const std::size_t count = std::min(players.size(), Places);
    first = std::min(first, players.size() - count);
    const EngineWindow* const status = owner->FindChild(StatusName);
    const EngineWindow* const frame = owner->FindChild(FrameName);
    if (status == nullptr || frame == nullptr)
    {
        Log::Write("lobby: the dialog has no status line or frame to place the players by");
        return;
    }
    const EngineWindow::Rectangle line = status->GetRectangle();
    const EngineWindow::Rectangle area = frame->GetRectangle();
    const float middle = area.x + area.width / 2.0f;
    float cellWidth = 0.0f;
    for (std::size_t place = 0; place < count; ++place)
    {
        if (place == cells.size())
        {
            EngineWindow* const cell = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, cellLayoutFile);
            // added last, it would be drawn under the dialog's background
            if (cell == nullptr || !owner->AddChild(cell) || !owner->MoveChildToFront(cell))
            {
                Log::Write("lobby: a player's place was not added ({})", PathText(cellLayoutFile));
                break;
            }
            EngineModelWindow::CreateFromPattern(cell->FindChild(PortraitName));
            cells.push_back(cell);
        }
        EngineWindow* const cell = cells[place];
        SetInDialog(owner, cell, true);
        const PlayerCard& player = players[first + place];
        cellWidth = cell->GetRectangle().width;
        const float step = cellWidth * (1.0f + CellGap);
        const float left = middle - (static_cast<float>(count) * step - cellWidth * CellGap) / 2.0f;
        cell->SetPosition(left + static_cast<float>(place) * step, line.y + line.height * (1.0f + RowGap));
        if (EngineWindow* const name = cell->FindChild(NameButtonName))
        {
            name->SetText(player.name);
            name->SetEnabled(false);  // it only frames the name
        }
        EngineModelWindow* const portrait = cell->FindChildAs<EngineModelWindow>(PortraitName);
        ShowPlayerCharacter(portrait, player);
        const EngineWindow::Rectangle shownAt = portrait != nullptr ? portrait->GetRectangle() : EngineWindow::Rectangle{};
        Log::Write("lobby: place {} of dialog {}: '{}', character '{}' skin {} cfg {}, portrait {} at {} {} size {} {}, "
                   "model loaded {}, its texture sets {}",
                   place, static_cast<const void*>(owner), player.name, player.characterModel, player.characterSkin,
                   player.characterCfg, static_cast<const void*>(portrait), shownAt.x, shownAt.y, shownAt.width,
                   shownAt.height, EngineGame::IsAnimatedModelLoaded(player.characterModel.c_str()),
                   portrait != nullptr ? portrait->GetTextureSetCount() : -1);
    }
    for (std::size_t place = count; place < cells.size(); ++place)
    {
        SetInDialog(owner, cells[place], false);
        if (EngineModelWindow* const portrait = cells[place]->FindChildAs<EngineModelWindow>(PortraitName))
        {
            portrait->ShowCharacter("", 0, 0);
        }
    }
    const bool scrolls = players.size() > Places;
    SetInDialog(owner, previous, scrolls);
    SetInDialog(owner, next, scrolls);
    if (scrolls && previous != nullptr && next != nullptr)
    {
        const float rowHalf = (static_cast<float>(Places) * (1.0f + CellGap) - CellGap) * cellWidth / 2.0f;
        const EngineWindow::Rectangle arrow = previous->GetRectangle();
        previous->SetPosition(middle - rowHalf - cellWidth * CellGap - arrow.width, arrow.y);
        next->SetPosition(middle + rowHalf + cellWidth * CellGap, arrow.y);
    }
    if (previous != nullptr)
    {
        previous->SetEnabled(first > 0);
    }
    if (next != nullptr)
    {
        next->SetEnabled(first + Places < players.size());
    }
}
