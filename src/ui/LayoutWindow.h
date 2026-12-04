// LayoutWindow.h
//
// A top window of one layout file of the extension's ui folder that a popup or the chat makes when it first needs it:
// not modal (the game goes on and keeps the mouse). The game deletes its windows with the interface (a level's load)
// while the pointer kept here stays as it was, so nothing touches the window before HasWindow or GetWindow said it is
// still the game's; a new interface gets a new one. A layout that cannot be opened is logged once and not tried
// again. The class that shows the window derives from it and reads window and windowId. A popup kept over the other
// shown windows shows it with ShowInFront, calls BringToFront when another window may have come over it (the window
// shown and to-front events) and WasHiddenByGame at the window hidden event.

#pragma once

#include <filesystem>
#include <string>
#include <string_view>

class EngineWindow;

// A file of the extension's ui folder (dataDirectory\ui; no file: the folder) as the game opens its layouts: by its
// path from the game's folder (data\...), or by the whole path when the extension's folder is not under the game's.
std::filesystem::path LayoutPath(const std::filesystem::path& dataDirectory, std::string_view file = {});

class LayoutWindow
{
protected:
    // The layout file of the extension's ui folder; what: the window as the log names it (e.g. "votes").
    void SetLayout(const std::filesystem::path& dataDirectory, std::string_view file, std::string_view what);
    // Whether the window made last is still the game's; when it is not, it is forgotten and counts as hidden.
    bool HasWindow();
    // The window, made from the layout and added to the game's windows when first needed and again for a new
    // interface; null before SetLayout and when it cannot be made (logged once).
    EngineWindow* GetWindow();

    // Shows the window when it is not shown yet, then puts it over the other shown windows. Nothing without a window.
    void ShowInFront();
    // Puts the shown window over its siblings: the first child of a window is drawn over them, the root's top windows
    // too, so a window shown later is added after this one, under it.
    void BringToFront();
    // Hides the window when it is shown and still the game's. It counts as hidden before the game's hide, so the
    // window hidden event that hide raises is not taken for the game's own.
    void Hide();
    // At a window hidden event: true when the game itself hid the shown window (a cutscene's end, the game's mode
    // changing), which then counts as hidden. The caller shows it again in the next frame, once the game's own windows
    // changed, while it is still wanted.
    bool WasHiddenByGame(int hiddenWindowId);

    EngineWindow* window = nullptr;
    int windowId = -1;
    bool shown = false;  // from ShowInFront until Hide, the game's hiding or the window's loss

private:
    std::filesystem::path layoutFile;  // relative to the game folder, as the game's own
    std::string what;
    bool failed = false;       // the layout could not be opened
    bool frontFailed = false;  // the window could not be put over the others (logged once)
};
