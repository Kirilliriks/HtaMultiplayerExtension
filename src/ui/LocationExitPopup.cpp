// LocationExitPopup.cpp

#include "ui/LocationExitPopup.h"

#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"

#include <string>
#include <string_view>

namespace
{
    constexpr const char* LayoutFile = "locationexitwnd.xml";
    constexpr std::string_view TextName = "lblLocationExit";
}

void LocationExitPopup::Start(const std::filesystem::path& dataDirectory)
{
    SetLayout(dataDirectory, LayoutFile, "location travel");
    if (!RegisterListener<&LocationExitPopup::OnWindowShown>())
    {
        Log::Write("location travel: a window shown later may cover the exit popup (the window shown event is not available)");
    }
}

void LocationExitPopup::SetWait(std::uint8_t present, std::uint8_t total)
{
    if (total == 0)
    {
        Hide();
        return;
    }
    if (GetWindow() == nullptr)
    {
        return;
    }
    if (EngineWindow* const text = window->FindChild(TextName))
    {
        text->SetText(EngineTexts::Format("ep_mp_LocationExitWait", {std::to_string(present), std::to_string(total)}));
    }
    fit.Apply(window);
    ShowInFront();
}

// A window shown after the popup would lie over it.
void LocationExitPopup::OnWindowShown(const WindowShownEvent& event)
{
    if (event.windowId != windowId)
    {
        BringToFront();
    }
}
