// ItemComparator.cpp

#include "optional/ItemComparator.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineItemInfo.h"
#include "objects/EngineWindow.h"
#include "ui/MultiplayerToolsTab.h"

#include <algorithm>
#include <cctype>
#include <cmath>
#include <cstdlib>
#include <format>
#include <string_view>
#include <unordered_set>

namespace
{
    constexpr const char* ComparedPane = "PaneMpSlotCompared";  // src/game_files/frames: the game's highlight, gold
    constexpr std::uint32_t GoldColor = 0xFFFED11B;             // the game's gold text (its buttons' captions)
    constexpr int MaximumDepth = 32;
    // slots this close in height are one row (interface units; a slot is about 60 high)
    constexpr float RowHeight = 20.0f;

    // A number of a line's value: where it is in the text and its value.
    struct Number
    {
        std::size_t start = 0;
        std::size_t length = 0;
        double value = 0.0;
    };

    // Whether a higher number of the line is better (1), a lower one (-1), or neither is (0: not coloured).
    int BetterDirection(EngineItemInfoWindow::Line kind)
    {
        switch (kind)
        {
        case EngineProtocolItemInfoLine_Armor:
        case EngineProtocolItemInfoLine_Durability:
        case EngineProtocolItemInfoLine_MaxSpeed:
        case EngineProtocolItemInfoLine_Torque:
        case EngineProtocolItemInfoLine_EnginePower:
        case EngineProtocolItemInfoLine_Damage:
        case EngineProtocolItemInfoLine_FiringRate:
        case EngineProtocolItemInfoLine_FiringRange:
        case EngineProtocolItemInfoLine_Resistance:
        case EngineProtocolItemInfoLine_ShellPool:
        case EngineProtocolItemInfoLine_ChargeSize:
        case EngineProtocolItemInfoLine_BasketCapacity:
        case EngineProtocolItemInfoLine_Accuracy:
            return 1;
        case EngineProtocolItemInfoLine_RechargingTime:
            return -1;
        default:
            return 0;
        }
    }

    bool IsHexDigit(char character)
    {
        return std::isxdigit(static_cast<unsigned char>(character)) != 0;
    }

    // The text without its colour tags ("@" and 8 hex digits): the game's own texts have none.
    std::string StripColorTags(std::string_view text)
    {
        std::string plain;
        plain.reserve(text.size());
        for (std::size_t at = 0; at < text.size();)
        {
            if (text[at] == '@' && at + 9 <= text.size() &&
                std::all_of(text.begin() + static_cast<std::ptrdiff_t>(at + 1),
                            text.begin() + static_cast<std::ptrdiff_t>(at + 9), IsHexDigit))
            {
                at += 9;
                continue;
            }
            plain += text[at++];
        }
        return plain;
    }

    // The numbers after the line's label (its first ':'; the labels are the game's texts and hold none): "5" of
    // "Damage: 5 (bullets)", "205" and "210" of "Clip size (cur/max): 205/210", "7.00" of a reload time.
    std::vector<Number> FindNumbers(const std::string& text)
    {
        std::vector<Number> numbers;
        const std::size_t colon = text.find(':');
        if (colon == std::string::npos)
        {
            return numbers;
        }
        for (std::size_t at = colon + 1; at < text.size();)
        {
            if (!std::isdigit(static_cast<unsigned char>(text[at])))
            {
                ++at;
                continue;
            }
            std::size_t end = at;
            while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])))
            {
                ++end;
            }
            if (end + 1 < text.size() && text[end] == '.' && std::isdigit(static_cast<unsigned char>(text[end + 1])))
            {
                ++end;
                while (end < text.size() && std::isdigit(static_cast<unsigned char>(text[end])))
                {
                    ++end;
                }
            }
            numbers.push_back({at, end - at, std::strtod(text.substr(at, end - at).c_str(), nullptr)});
            at = end;
        }
        return numbers;
    }

    // The window's place on the screen: its own and its parents' places added up.
    std::pair<float, float> ScreenPosition(const EngineWindow* window)
    {
        float x = 0.0f;
        float y = 0.0f;
        for (int depth = 0; window != nullptr && depth < MaximumDepth; ++depth, window = window->GetParent())
        {
            const EngineWindow::Rectangle rectangle = window->GetRectangle();
            x += rectangle.x;
            y += rectangle.y;
        }
        return {x, y};
    }

    template <typename Visit>
    void ForEachWindow(EngineWindow* window, int depth, const Visit& visit)
    {
        for (EngineWindow* child = window != nullptr && depth < MaximumDepth ? window->GetFirstChild() : nullptr;
             child != nullptr; child = child->GetNextSibling())
        {
            visit(child);
            ForEachWindow(child, depth + 1, visit);
        }
    }

    // A tooltip's line of a kind: its index, -1 for none.
    int FindLine(const EngineItemInfoWindow* tooltip, EngineItemInfoWindow::Line kind, std::string& text)
    {
        for (int index = 0; index < tooltip->GetLineCount(); ++index)
        {
            EngineItemInfoWindow::Line lineKind{};
            if (tooltip->GetLine(index, lineKind, text) && lineKind == kind)
            {
                return index;
            }
        }
        return -1;
    }
}

bool ItemComparator::Start(std::string& errorMessage)
{
    if (!scheduler.Start() || !RegisterListener<&ItemComparator::OnItemInfoFilled>() ||
        !RegisterListener<&ItemComparator::OnItemSlotHighlight>() || !RegisterListener<&ItemComparator::OnWindowHidden>())
    {
        errorMessage = "the item tooltip's and item slots' events are not available";
        return false;
    }
    if (!RegisterListener<&ItemComparator::OnMouseInput>())
    {
        Log::Write("item comparator: the mouse wheel does not step to another slot's item (no MouseInputEvent)");
    }
    return true;
}

void ItemComparator::Stop()
{
    scheduler.Cancel(pendingRefresh);
    EngineItemInfoWindow::Pair(nullptr, nullptr);
    EngineTool::Stop();
}

// Our own tooltip's fill comes from Refresh (its colours follow there), or from the game refreshing it (its money,
// its item changed): then its name has the game's colour again.
void ItemComparator::OnItemInfoFilled(const ItemInfoFilledEvent& event)
{
    if (!refreshing || event.window != tooltip)
    {
        ScheduleRefresh();
    }
}

// The mouse left the item (every slot unhighlighted): the next item starts at the first slot.
void ItemComparator::OnItemSlotHighlight(const ItemSlotHighlightEvent& event)
{
    if (event.highlighted == 0)
    {
        choice = 0;
    }
    ScheduleRefresh();
}

void ItemComparator::OnWindowHidden(const WindowHiddenEvent& event)
{
    if (event.windowId == EngineItemInfoWindow::GetGameWindowId())
    {
        ScheduleRefresh();
    }
}

// The wheel steps to the next slot's item (down) or the one before (up), around. The game gets no mouse in that frame:
// its wheel would scroll the window under the tooltip.
EventResult ItemComparator::OnMouseInput(const MouseInputEvent& event)
{
    ForgetDeletedTooltip();
    if (event.wheel == 0 || tooltip == nullptr || tooltip->GetParent() == nullptr || candidateCount < 2)
    {
        return EventResult::Continue;
    }
    choice = (choice + (event.wheel < 0 ? 1 : candidateCount - 1)) % candidateCount;
    ScheduleRefresh();
    return EventResult::Block;
}

void ItemComparator::ScheduleRefresh()
{
    if (!scheduler.IsScheduled(pendingRefresh))
    {
        pendingRefresh = scheduler.RunNextFrame([this] { Refresh(); });
    }
}

// diagnosis: each refresh's outcome, once per change
void ItemComparator::Trace(const std::string& outcome)
{
    if (outcome != lastTrace)
    {
        lastTrace = outcome;
        Log::Write("item comparator: {}", outcome);
    }
}

void ItemComparator::Refresh()
{
    ForgetDeletedTooltip();
    if (toolsTab != nullptr && !toolsTab->IsItemComparatorOn())
    {
        Trace("switched off on the Options page");
        Hide();
        return;
    }
    refreshing = true;
    EngineItemInfoWindow* const game = EngineItemInfoWindow::GetGameWindow();
    // the game deletes its tooltip when the mouse leaves the item (and makes a new one for the next): while it exists it
    // is shown, though its own shown flag stays off
    EngineWindow* const parent = game != nullptr ? game->GetParent() : nullptr;
    const EngineItemSlotWindow* const gameSlot = game != nullptr ? game->GetSlot() : nullptr;
    if (parent == nullptr || (gameSlot != nullptr && !gameSlot->IsKindOf(EngineClasses::RepositoryItemWindow)))
    {
        // no tooltip, or it shows an item in the truck's slot: one compared with, not a new one
        Trace(std::format("idle (game tooltip {}, parent {}, slot {})", static_cast<const void*>(game),
                          static_cast<const void*>(parent), static_cast<const void*>(gameSlot)));
        Hide();
        refreshing = false;
        return;
    }
    root = parent;
    const std::vector<EngineItemSlotWindow*> candidates = FindCandidates();
    candidateCount = candidates.size();
    {
        int slots = 0;
        std::string states;
        ForEachWindow(root, 0, [&](EngineWindow* window) {
            if (EngineItemSlotWindow* const slot = EngineItemSlotWindow::From(window);
                slot != nullptr && !slot->IsKindOf(EngineClasses::RepositoryItemWindow))
            {
                ++slots;
                states += std::format(" {}:{}", slot->IsHighlighted(), slot->GetObjectId());
            }
        });
        Trace(std::format("game tooltip {} lines {}, root {}, truck slots {} (highlighted:object{}), candidates {}",
                          static_cast<const void*>(game), game->GetLineCount(), static_cast<const void*>(root), slots,
                          states, candidates.size()));
    }
    if (tooltip == nullptr && !candidates.empty())
    {
        // made as the game makes its own (the class's constructor gives it the tooltip's frame), kept by the UI
        // manager: shown and hidden by its id, it lives on while it is off the screen
        EngineWindow* const window = EngineUserInterface::CreateWindowOfClass(EngineClasses::ItemInfoWindow);
        tooltipId = window != nullptr ? EngineUserInterface::AddWindow(window) : -1;
        tooltip = tooltipId >= 0 ? window->As<EngineItemInfoWindow>() : nullptr;
        if (tooltip == nullptr)
        {
            Log::Write("item comparator: no tooltip (an item tooltip window was not made)");
        }
    }
    EngineItemSlotWindow* const slot = candidates.empty() ? nullptr : candidates[choice % candidates.size()];
    if (slot == nullptr || tooltip == nullptr || !tooltip->ShowSlotItem(slot))
    {
        if (slot != nullptr)
        {
            Trace(std::format("slot {} not shown (tooltip {})", static_cast<const void*>(slot), static_cast<const void*>(tooltip)));
        }
        Hide();
        refreshing = false;
        return;
    }
    if (tooltip->GetParent() == nullptr)
    {
        EngineUserInterface::ShowWindow(tooltipId);
    }
    if (tooltip->GetParent() != root)
    {
        // beside the game's tooltip, on its parent
        if (EngineWindow* const oldParent = tooltip->GetParent())
        {
            oldParent->RemoveChild(tooltip);
        }
        root->AddChild(tooltip);
    }
    root->MoveChildToFront(tooltip);  // over the panel the slots are in
    EngineItemInfoWindow::Pair(game, tooltip);
    MarkSlot(slot);
    ColorLines(game);
    Trace(std::format("compared with slot {} (pane '{}', marked {}), our lines {}, shown {}, parent {}",
                      static_cast<const void*>(slot), slot->GetHighlightPane(), markedSlot == slot,
                      tooltip->GetLineCount(), tooltip->IsShown(), static_cast<const void*>(tooltip->GetParent())));
    refreshing = false;
}

// The UI manager deletes every window it was given when a level loads (exmachina.log: "Interface: is clearing"),
// the tooltip too: the address kept is then freed memory, and the next refresh makes a new tooltip.
void ItemComparator::ForgetDeletedTooltip()
{
    if (tooltip != nullptr && EngineUserInterface::GetWindow(tooltipId) != tooltip)
    {
        tooltip = nullptr;
        tooltipId = -1;
    }
}

void ItemComparator::Hide()
{
    EngineItemInfoWindow::Pair(nullptr, nullptr);
    if (tooltip != nullptr && tooltip->GetParent() != nullptr)
    {
        EngineUserInterface::HideWindow(tooltipId);
        if (EngineWindow* const parent = tooltip->GetParent())
        {
            parent->RemoveChild(tooltip);  // the manager keeps its reference
        }
    }
    MarkSlot(nullptr);
    candidateCount = 0;
    if (EngineItemInfoWindow* const game = EngineItemInfoWindow::GetGameWindow(); game != nullptr && colored)
    {
        UncolorLines(game);
    }
}

// The slots are found anew each time on the screen, not kept from the events: a panel closed under the mouse takes
// its slots with it without telling them that the mouse left.
std::vector<EngineItemSlotWindow*> ItemComparator::FindCandidates() const
{
    std::vector<EngineItemSlotWindow*> candidates;
    std::unordered_set<int> items;
    ForEachWindow(root, 0, [&](EngineWindow* window) {
        EngineItemSlotWindow* const slot = EngineItemSlotWindow::From(window);
        // a shop's item cell is a new item, not the truck's
        if (slot == nullptr || slot->IsKindOf(EngineClasses::RepositoryItemWindow) || !slot->IsHighlighted())
        {
            return;
        }
        if (const int item = slot->GetObjectId(); item >= 0 && items.insert(item).second)
        {
            candidates.push_back(slot);
        }
    });
    std::stable_sort(candidates.begin(), candidates.end(), [](const EngineWindow* left, const EngineWindow* right) {
        const auto [leftX, leftY] = ScreenPosition(left);
        const auto [rightX, rightY] = ScreenPosition(right);
        const float leftRow = std::floor(leftY / RowHeight);
        const float rightRow = std::floor(rightY / RowHeight);
        return leftRow != rightRow ? leftRow < rightRow : leftX < rightX;
    });
    return candidates;
}

// The compared slot framed in gold, the one before it in its own pane again (when it is still on the screen).
void ItemComparator::MarkSlot(EngineItemSlotWindow* slot)
{
    if (slot == markedSlot)
    {
        return;
    }
    if (markedSlot != nullptr && IsOnScreen(markedSlot))
    {
        markedSlot->SetHighlightPane(markedPane.c_str());
    }
    markedSlot = nullptr;
    if (slot != nullptr)
    {
        markedPane = slot->GetHighlightPane();
        if (markedPane != ComparedPane && slot->SetHighlightPane(ComparedPane))
        {
            markedSlot = slot;
        }
    }
}

// Our tooltip's name gold; each number of the game's lines coloured by the same line's number in ours (in order:
// a "current/maximum" line's current against current, maximum against maximum).
void ItemComparator::ColorLines(EngineItemInfoWindow* game)
{
    std::string text;
    if (const int nameLine = FindLine(tooltip, EngineProtocolItemInfoLine_Name, text); nameLine >= 0)
    {
        tooltip->SetLineText(nameLine, EngineItemInfoWindow::ColorTag(GoldColor) + StripColorTags(text));
    }
    const std::string normal = EngineItemInfoWindow::ColorTag(EngineItemInfoWindow::GetTextColor());
    const std::string better = EngineItemInfoWindow::ColorTag(EngineItemInfoWindow::GetNameColor());
    const std::string worse = EngineItemInfoWindow::ColorTag(EngineItemInfoWindow::GetWarningColor());
    for (int index = 0; index < game->GetLineCount(); ++index)
    {
        EngineItemInfoWindow::Line kind{};
        if (!game->GetLine(index, kind, text))
        {
            continue;
        }
        const std::string plain = StripColorTags(text);
        std::string compared;
        const int direction = BetterDirection(kind);
        std::string result = plain;
        if (direction != 0 && FindLine(tooltip, kind, compared) >= 0)
        {
            const std::vector<Number> numbers = FindNumbers(plain);
            const std::vector<Number> comparedNumbers = FindNumbers(StripColorTags(compared));
            result.clear();
            std::size_t at = 0;
            for (std::size_t number = 0; number < numbers.size(); ++number)
            {
                const Number& own = numbers[number];
                result += plain.substr(at, own.start - at);
                const std::string digits = plain.substr(own.start, own.length);
                const double difference =
                    number < comparedNumbers.size() ? (own.value - comparedNumbers[number].value) * direction : 0.0;
                if (std::abs(difference) > 1e-6)
                {
                    result += (difference > 0.0 ? better : worse) + digits + normal;
                }
                else
                {
                    result += digits;
                }
                at = own.start + own.length;
            }
            result += plain.substr(at);
        }
        if (result != text)
        {
            game->SetLineText(index, result);
        }
    }
    colored = true;
}

void ItemComparator::UncolorLines(EngineItemInfoWindow* game)
{
    std::string text;
    for (int index = 0; index < game->GetLineCount(); ++index)
    {
        EngineItemInfoWindow::Line kind{};
        if (game->GetLine(index, kind, text) && StripColorTags(text) != text)
        {
            game->SetLineText(index, StripColorTags(text));
        }
    }
    colored = false;
}

bool ItemComparator::IsOnScreen(const EngineWindow* window) const
{
    bool found = false;
    ForEachWindow(root, 0, [&](EngineWindow* candidate) { found = found || candidate == window; });
    return found;
}
