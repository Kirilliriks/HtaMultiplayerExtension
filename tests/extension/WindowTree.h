// WindowTree.h
//
// The game's interface as text: the windows on the screen's root window (the shown top windows)
// and their children, depth first, each with its screen place (its origin and its parents'), so a
// test reads what the player sees and clicks a window by its name. A top window is shown by its
// flags (EngineWindow::IsShown); a child shows with its parent - a fixed child of a layout keeps
// its own flag 0 - so a page its parent hid is listed too (all: with its flags, to tell it).

#pragma once

#include <optional>
#include <string>
#include <string_view>
#include <vector>

class EngineWindow;

namespace WindowTree
{
    struct Entry
    {
        const EngineWindow* window = nullptr;
        int depth = 0;  // 0: a top window
        int x = 0;      // screen pixels
        int y = 0;
        int width = 0;
        int height = 0;
        bool shown = false;  // its top window shown
    };

    // The shown windows (all: the hidden ones and their children too), depth first; empty before
    // the application has its interface.
    std::vector<Entry> Read(bool all);
    // The first shown window, depth first, named path's last part ("a/b": a shown b in a shown a's
    // children, at any depth).
    std::optional<Entry> FindShown(std::string_view path);
    // A line each: indented by depth, the name, its "text" when it has one, x,y widthxheight,
    // id=<command id>; flags: flags=<its flags>, "hidden" for a window of a hidden top window.
    // Depths are counted from baseDepth.
    std::string Describe(const std::vector<Entry>& entries, int baseDepth = 0, bool flags = false);
    // The window and its shown children, as Read lists them.
    std::vector<Entry> ReadSubtree(const Entry& top);
}
