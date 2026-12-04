// GateQueuePopup.h
//
// The town gate queue popup (ui\gatequeuewnd.xml), at the top centre of the screen below the vote
// popup, while the player's truck waits in line at a town's gate (TownsManager's own wait):
//
//     Waiting in line at the town gate to drive in
//                [ Cancel (F10) ]
//
// Cancel - its button, or the gate-queue-cancel key of the Multiplayer Extension's page in the
// game's Options - leaves the line. Not a modal window: the game goes on (in play the mouse turns
// the camera, so the key is the way to cancel there; in a town's window the button). The texts are
// ids (each game shows them in its own language). It is kept over the other shown windows (the
// town's window).

#pragma once

#include "listeners/EngineListener.h"
#include "ui/LayoutWindow.h"
#include "tools/WindowFit.h"

#include <filesystem>
#include <functional>
#include <optional>

class EngineWindow;
class MultiplayerToolsTab;

class GateQueuePopup : public EngineListener, private LayoutWindow
{
public:
    // Registers the keyboard and button events; false when the key is not available (logged).
    // dataDirectory: the extension's folder (ui\); keys: the player's keys (null: the defaults).
    bool Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* keys,
               std::function<void()> cancel);

    // The wait shown: to enter (false) or to leave (true) a town; nothing: hidden.
    void SetWait(std::optional<bool> leaving);

private:
    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    EventResult OnWindowCommand(const WindowCommandEvent& event);
    void OnWindowShown(const WindowShownEvent& event);

    void Refresh();
    int GetCancelKey() const;

    const MultiplayerToolsTab* keys = nullptr;
    std::function<void()> cancel;
    std::optional<bool> wait;
    WindowFit fit;  // the window widened for its texts (a language's longer ones)
};
