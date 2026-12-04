// ItemComparator.h
//
// The item under the mouse beside the item it would replace. While the game's item tooltip shows an item that is
// not in one of the truck's slots (an item in the trunk, on the ground, in a shop) and the truck's slots that take
// it (the game highlights them) hold an item, a second tooltip right of the game's shows one of those items: the
// first in reading order (the top row first, left to right); the mouse wheel steps to the next one or back. The
// game's tooltip then colours each number of a line by the same line of that item: better green, worse red, the
// same in the game's colour (higher is better but for the reload time; the price, the count and the texts stay).
// The compared slot is framed in gold in place of the game's green (the frames files' PaneMpSlotCompared), and the
// compared item's name is gold.
//
// Every game but a dedicated server, alone or in a session: it reads only the player's own windows. On unless the
// player switched it off on the extension's Options page (MultiplayerToolsTab item-comparator), read at each refresh.

#pragma once

#include "tools/EngineProtocolScheduler.h"
#include "tools/EngineTool.h"

#include <cstddef>
#include <string>
#include <vector>

class EngineItemInfoWindow;
class EngineItemSlotWindow;
class EngineWindow;
class MultiplayerToolsTab;

class ItemComparator : public EngineTool
{
public:
    // toolsTab: the Options page that switches it (null: always on)
    explicit ItemComparator(const MultiplayerToolsTab* newToolsTab) : EngineTool("item-comparator"), toolsTab(newToolsTab) {}

    bool Start(std::string& errorMessage) override;
    void Stop() override;

private:
    void OnItemInfoFilled(const ItemInfoFilledEvent& event);
    void OnItemSlotHighlight(const ItemSlotHighlightEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);
    EventResult OnMouseInput(const MouseInputEvent& event);

    // The windows change inside the game's own loops (a broadcast to every slot, a hide): the comparison follows
    // at the next frame's start, once for all of a frame's changes.
    void ScheduleRefresh();
    void Refresh();
    void Hide();
    void ForgetDeletedTooltip();
    void Trace(const std::string& outcome);
    // the root's highlighted item slots that hold an item, in reading order, one per item
    std::vector<EngineItemSlotWindow*> FindCandidates() const;
    void MarkSlot(EngineItemSlotWindow* slot);
    void ColorLines(EngineItemInfoWindow* game);
    void UncolorLines(EngineItemInfoWindow* game);
    // window is (still) on the screen: under the root window (compared by address, nothing read from it)
    bool IsOnScreen(const EngineWindow* window) const;

    const MultiplayerToolsTab* toolsTab = nullptr;
    EngineProtocolScheduler scheduler;
    EngineProtocolScheduler::Handle pendingRefresh = 0;
    EngineItemInfoWindow* tooltip = nullptr;     // the compared item's: made once a level, the root's child while shown
    int tooltipId = -1;                          // its id in the UI manager, which keeps it alive until a level load
    EngineWindow* root = nullptr;                // the screen's root window, the game's tooltip's parent
    EngineItemSlotWindow* markedSlot = nullptr;  // framed in gold
    std::string markedPane;                      // its own highlight pane
    std::size_t choice = 0;                      // the candidate the wheel stepped to
    std::size_t candidateCount = 0;
    bool colored = false;                        // the game's tooltip has the comparison's colours
    bool refreshing = false;
    std::string lastTrace;
};
