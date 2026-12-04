// LocationExitPopup.h
//
// The popup at a level's exit (ui\locationexitwnd.xml), at the top centre of the screen below the vote
// popup, for the players within the server's location-travel-radius of it while the others come:
//
//     Waiting at the exit: 2 of 3
//
// Not a modal window: the game goes on. The host says when (LocationExitWait). The text is an id (each
// game shows it in its own language). It is kept over the other shown windows.

#pragma once

#include "listeners/EngineListener.h"
#include "ui/LayoutWindow.h"
#include "tools/WindowFit.h"

#include <cstdint>
#include <filesystem>

class EngineWindow;

class LocationExitPopup : public EngineListener, private LayoutWindow
{
public:
    // dataDirectory: the extension's folder (ui\).
    void Start(const std::filesystem::path& dataDirectory);

    // How many players are at the exit of how many; total 0: hidden.
    void SetWait(std::uint8_t present, std::uint8_t total);

private:
    void OnWindowShown(const WindowShownEvent& event);

    WindowFit fit;  // the window widened for its text (a language's longer one)
};
