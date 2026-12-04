// GateQueuePopup.cpp

#include "ui/GateQueuePopup.h"

#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/MultiplayerToolsTab.h"

#include <string>
#include <utility>

namespace
{
    constexpr const char* LayoutFile = "gatequeuewnd.xml";
    constexpr std::string_view TextName = "lblGateQueue";
    constexpr std::string_view CancelName = "btnGateQueueCancel";
    constexpr int CancelId = 700071;  // the Cancel button's id in gatequeuewnd.xml (its clicks)
}

bool GateQueuePopup::Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* newKeys,
                           std::function<void()> newCancel)
{
    keys = newKeys;
    cancel = std::move(newCancel);
    SetLayout(dataDirectory, LayoutFile, "towns");
    const bool keyboard = RegisterListener<&GateQueuePopup::OnKeyboardInput>();
    if (!RegisterListener<&GateQueuePopup::OnWindowCommand>())
    {
        Log::Write("towns: the gate queue popup's Cancel button does nothing (the window command event is not available)");
    }
    if (!RegisterListener<&GateQueuePopup::OnWindowShown>())
    {
        Log::Write("towns: a window shown later may cover the gate queue popup (the window shown event is not available)");
    }
    return keyboard;
}

void GateQueuePopup::SetWait(std::optional<bool> leaving)
{
    if (leaving == wait)
    {
        return;
    }
    wait = leaving;
    Refresh();
}

int GateQueuePopup::GetCancelKey() const
{
    return keys != nullptr ? keys->GetGateQueueCancelKey() : MultiplayerToolsTab::DefaultGateQueueCancelKey;
}

EventResult GateQueuePopup::OnKeyboardInput(const KeyboardInputEvent& event)
{
    if (event.pressed == 0 || !shown || event.keyCode == KeySetting::None || event.keyCode != GetCancelKey())
    {
        return EventResult::Continue;  // releases go on: nothing held stays on
    }
    if (cancel)
    {
        cancel();
    }
    return EventResult::Block;
}

EventResult GateQueuePopup::OnWindowCommand(const WindowCommandEvent& event)
{
    if (!shown || window == nullptr || event.window != window || event.commandType != EngineWindow::ClickedCommand ||
        event.commandId != CancelId)
    {
        return EventResult::Continue;
    }
    if (cancel)
    {
        cancel();
    }
    return EventResult::Block;
}

void GateQueuePopup::Refresh()
{
    if (!wait)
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
        text->SetText(EngineTexts::Get(*wait ? "ep_mp_GateQueueLeave" : "ep_mp_GateQueueEnter"));
    }
    if (EngineWindow* const button = window->FindChild(CancelName))
    {
        const int key = GetCancelKey();
        const std::string text = EngineTexts::Get("ep_mp_GateQueueCancel");
        button->SetText(key != KeySetting::None ? text + " (" + std::string(KeySetting::GetKeyName(key)) + ")" : text);
    }
    fit.Apply(window);
    ShowInFront();  // over the town's window, which covers the whole screen
}

// A window shown after the popup (the town's window) would lie over it.
void GateQueuePopup::OnWindowShown(const WindowShownEvent& event)
{
    if (event.windowId != windowId)
    {
        BringToFront();
    }
}
