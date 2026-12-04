// NoticePopup.cpp

#include "ui/NoticePopup.h"

#include "logging/Log.h"
#include "objects/EngineWindow.h"

namespace
{
    constexpr std::string_view StatusName = "lblStatus";
}

bool NoticePopup::Start(const std::filesystem::path& dataDirectory, const char* file,
                        EngineProtocolScheduler& newScheduler)
{
    scheduler = &newScheduler;
    SetLayout(dataDirectory, file, "notices");
    if (!RegisterListener<&NoticePopup::OnWindowHidden>())
    {
        Log::Write("notices: {} stays hidden when the game hides it (the window hidden event is not available)", file);
    }
    if (!RegisterListener<&NoticePopup::OnWindowToFront>())
    {
        Log::Write("notices: a window brought to the front later may cover {} (the event is not available)", file);
        return false;
    }
    return true;
}

void NoticePopup::SetShown(bool newShown, const std::string& status)
{
    wanted = newShown;
    if (!newShown)
    {
        Hide();
        return;
    }
    if (GetWindow() == nullptr || (shown && status == shownStatus))
    {
        return;
    }
    if (EngineWindow* const line = !status.empty() ? window->FindChild(StatusName) : nullptr)
    {
        line->SetText(status);
    }
    fit.Apply(window);
    shownStatus = status;
    ShowInFront();
}

// A window the engine brings to the front after the popup (the game's view among the top windows
// at a cutscene's end) would lie over it.
void NoticePopup::OnWindowToFront(const WindowToFrontEvent& event)
{
    if (event.window != static_cast<void*>(window))
    {
        BringToFront();
    }
}

// Shown again in the next frame while it is still wanted.
void NoticePopup::OnWindowHidden(const WindowHiddenEvent& event)
{
    if (WasHiddenByGame(event.windowId) && scheduler != nullptr && !scheduler->IsScheduled(showAgainTask))
    {
        showAgainTask = scheduler->RunNextFrame([this] {
            if (wanted)
            {
                SetShown(true, shownStatus);
            }
        });
    }
}
