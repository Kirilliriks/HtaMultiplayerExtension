// NoticePopup.h
//
// A notice without buttons, where its layout of the extension's ui folder puts it: its texts are
// the layout's text ids, and a child named lblStatus (when it has one) shows a status line set
// here. The co-op shows three:
//  - ghostwnd.xml while the player's truck is still a ghost after its passage through a town's gate
//    (PlayerControls' Ghost reason): "Ghost mode: you pass through the other trucks / Drive clear of
//    them - weapons and inventory are off until then";
//  - spawnwaitwnd.xml while a client is in the host's level without its truck yet: "Waiting for a
//    place next to the story teller" and why (a cutscene plays, the story teller is in a town, ...);
//  - voicetalkwnd.xml while the player talks in the voice chat: an icon left of the HUD's nearby
//    town and chests icons.
// Not a modal window: the game goes on. It is kept over the other shown windows, and shown again
// when the game hides it.

#pragma once

#include "listeners/EngineListener.h"
#include "ui/LayoutWindow.h"
#include "tools/EngineProtocolScheduler.h"
#include "tools/WindowFit.h"

#include <filesystem>
#include <string>

class NoticePopup : public EngineListener, private LayoutWindow
{
public:
    // dataDirectory: the extension's folder (ui\); layoutFile: its layout there. False when a window
    // brought to the front later may cover it (logged).
    bool Start(const std::filesystem::path& dataDirectory, const char* layoutFile, EngineProtocolScheduler& scheduler);

    // Shown, with that status line (lblStatus; empty: the layout's own text), or hidden.
    void SetShown(bool shown, const std::string& status = {});

private:
    void OnWindowToFront(const WindowToFrontEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);

    bool wanted = false;  // as the last SetShown asked
    std::string shownStatus;
    WindowFit fit;  // the window widened for its texts (a language's longer ones)
    EngineProtocolScheduler* scheduler = nullptr;
    EngineProtocolScheduler::Handle showAgainTask = 0;  // after the game hid it
};
