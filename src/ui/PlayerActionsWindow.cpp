// PlayerActionsWindow.cpp

#include "ui/PlayerActionsWindow.h"

#include "logging/Log.h"

#include <algorithm>
#include <utility>

namespace
{
    // the window (playeractionswnd.xml): the pattern of the portrait, the name, the place of the rows, the frame
    constexpr std::string_view PortraitName = "wndPlayerModel";
    constexpr std::string_view PlayerNameName = "lblPlayerName";
    constexpr std::string_view ActionsPlaceName = "wndActions";
    constexpr std::string_view MainFrameName = "wndMainFrame";
    // a row (playeractionrow.xml): its button, whose click its row gets
    constexpr std::string_view ActionButtonName = "btnPlayerAction";
    constexpr int ActionButtonId = 700111;
    constexpr float HiddenPlace = -10000.0f;
}

void PlayerActionsWindow::SetFunctions(CardFunction newCards, ActionFunction newAction)
{
    cards = std::move(newCards);
    action = std::move(newAction);
}

void PlayerActionsWindow::OpenFor(PlayerId playerId)
{
    if (!cards || !cards(playerId))
    {
        Log::Write("player actions: player {} is not in the session: no window", playerId);
        return;
    }
    player = playerId;
    buttons.clear();
    Open();
}

void PlayerActionsWindow::AddButton(std::string trigger, std::string caption)
{
    buttons.push_back({std::move(trigger), std::move(caption)});
}

bool PlayerActionsWindow::OnClick(const EngineWindow* sender, int commandId)
{
    if (commandId != ActionButtonId || !IsShown())
    {
        return false;
    }
    const auto row = std::ranges::find(rows, sender);
    const auto index = static_cast<std::size_t>(row - rows.begin());
    if (row == rows.end() || index >= buttons.size())
    {
        return false;
    }
    const std::string trigger = buttons[index].trigger;
    Close();
    if (action)
    {
        action(trigger, player);
    }
    return true;
}

void PlayerActionsWindow::OnCreated()
{
    rows.clear();  // gone with the old window
    EngineWindow* const window = GetWindow();
    portrait = EngineModelWindow::CreateFromPattern(window->FindChild(PortraitName));
    // the places its layout gives, which each fill moves from
    layout.clear();
    for (EngineWindow* child = window->GetFirstChild(); child != nullptr; child = child->GetNextSibling())
    {
        layout.push_back({child, std::string(child->GetName()), child->GetRectangle()});
    }
}

void PlayerActionsWindow::Fill()
{
    EngineWindow* const window = GetWindow();
    const std::optional<PlayerCard> card = cards ? cards(player) : std::nullopt;
    if (EngineWindow* const name = window->FindChild(PlayerNameName))
    {
        name->SetText(card ? card->name : std::string());
    }
    if (card)
    {
        ShowPlayerCharacter(portrait, *card);
    }
    while (rows.size() < buttons.size())
    {
        EngineWindow* const row =
            EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, GetLayoutPath("playeractionrow.xml"));
        if (row == nullptr || !window->AddChild(row))
        {
            Log::Write("player actions: a button was not added (playeractionrow.xml)");
            break;
        }
        window->MoveChildToFront(row);  // over the window's backgrounds, its last children
        rows.push_back(row);
    }
    // The window grows for its buttons: what is around wndActions gets taller, what is below it moves down, and
    // the whole stays centred, up to the screen's height (the dialog's own, as its top Node fills the screen).
    const auto place = std::ranges::find(layout, ActionsPlaceName, &Placed::name);
    const EngineWindow::Rectangle area = place != layout.end() ? place->rectangle : EngineWindow::Rectangle{};
    const auto frame = std::ranges::find(layout, MainFrameName, &Placed::name);
    const float rowHeight = !rows.empty() ? rows.front()->GetRectangle().height : 0.0f;
    const float maximumGrowth =
        frame != layout.end() ? std::max(0.0f, window->GetRectangle().height - frame->rectangle.height) : 0.0f;
    std::size_t shown = std::min(rows.size(), buttons.size());
    if (rowHeight > 0.0f)
    {
        shown = std::min(shown, static_cast<std::size_t>((area.height + maximumGrowth) / rowHeight));
    }
    if (shown < buttons.size())
    {
        Log::Write("player actions: {} button(s) of {} fit the screen", shown, buttons.size());
    }
    const float growth = std::max(0.0f, static_cast<float>(shown) * rowHeight - area.height);
    const float frameTop = frame != layout.end() ? frame->rectangle.y : 0.0f;
    const float shift = -std::min(growth / 2.0f, frameTop);
    const float areaBottom = area.y + area.height;
    for (const Placed& placed : layout)
    {
        EngineWindow::Rectangle rectangle = placed.rectangle;
        if (rectangle.y >= areaBottom)
        {
            rectangle.y += growth;
        }
        else if (rectangle.y <= area.y && rectangle.y + rectangle.height >= areaBottom)
        {
            rectangle.height += growth;
        }
        rectangle.y += shift;
        placed.window->SetRectangle(rectangle);
    }
    for (std::size_t index = 0; index < rows.size(); ++index)
    {
        if (index >= shown)
        {
            rows[index]->SetPosition(HiddenPlace, HiddenPlace);
            continue;
        }
        rows[index]->SetPosition(area.x, area.y + shift + static_cast<float>(index) * rowHeight);
        if (EngineWindow* const caption = rows[index]->FindChild(ActionButtonName))
        {
            caption->SetText(ResolveText(buttons[index].caption));
        }
    }
    buttons.resize(shown);  // a click's row is its button's index
}
