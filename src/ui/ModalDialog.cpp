// ModalDialog.cpp

#include "ui/ModalDialog.h"

#include "logging/Log.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"

#include <algorithm>

namespace
{
    constexpr int MaximumShowWaitFrames = 120;  // a dialog still closing after this long: the next one is dropped
}

std::string ModalDialog::ResolveText(std::string_view text)
{
    if (text.size() > 2 && text.front() == '^' && text.back() == '^')
    {
        return EngineTexts::Get(text.substr(1, text.size() - 2));
    }
    return std::string(text);
}

ModalDialog::~ModalDialog()
{
    std::erase(dialogs, this);
}

void ModalDialog::Start(EngineProtocolScheduler& newScheduler, const std::filesystem::path& newLayoutDirectory)
{
    scheduler = &newScheduler;
    layoutDirectory = newLayoutDirectory;
    if (std::ranges::find(dialogs, this) == dialogs.end())
    {
        dialogs.push_back(this);
    }
}

void ModalDialog::Open()
{
    wanted = true;
    ScheduleShow();
}

void ModalDialog::Close()
{
    wanted = false;
    if (IsShown())
    {
        EngineUserInterface::HideWindow(windowId);
    }
}

bool ModalDialog::IsShown() const
{
    return dialogWindow != nullptr && EngineUserInterface::GetWindow(windowId) == dialogWindow &&
           EngineUserInterface::IsWindowShown(windowId);
}

void ModalDialog::ScheduleShow()
{
    if (scheduler != nullptr && !scheduler->IsScheduled(showTask))
    {
        showTask = scheduler->RunNextFrame([] { ShowWanted(); });
    }
}

void ModalDialog::ShowWanted()
{
    const auto next = std::ranges::find_if(dialogs, [](const ModalDialog* dialog) { return dialog->wanted; });
    if (next == dialogs.end())
    {
        return;
    }
    ModalDialog& dialog = **next;
    if (modalShowing || std::ranges::any_of(dialogs, [](const ModalDialog* shown) { return shown->IsShown(); }))
    {
        if (++showWaitFrames < MaximumShowWaitFrames)
        {
            ScheduleShow();
            return;
        }
        Log::Write("dialogs: {} not opened: the dialog before it did not close", dialog.layoutFile);
        showWaitFrames = 0;
        dialog.wanted = false;
        return;
    }
    showWaitFrames = 0;
    dialog.wanted = false;
    if (dialog.Create() == nullptr)
    {
        return;
    }
    dialog.Fill();
    modalShowing = true;
    if (!EngineUserInterface::ShowWindow(dialog.windowId))
    {
        Log::Write("dialogs: {} not shown: the game refused it", dialog.layoutFile);
    }
    modalShowing = false;
    if (std::ranges::any_of(dialogs, [](const ModalDialog* other) { return other->wanted; }))
    {
        ScheduleShow();
    }
}

EngineWindow* ModalDialog::Create()
{
    if (dialogWindow != nullptr && EngineUserInterface::GetWindow(windowId) == dialogWindow)
    {
        return dialogWindow;
    }
    dialogWindow = nullptr;
    if (failed)
    {
        return nullptr;
    }
    EngineWindow* const made =
        EngineUserInterface::CreateWindowFromLayout(EngineClasses::ModalWindow, GetLayoutPath(layoutFile));
    windowId = made != nullptr ? EngineUserInterface::AddWindow(made) : -1;
    if (windowId < 0)
    {
        Log::Write("dialogs: window {} not opened", layoutFile);
        failed = true;
        return nullptr;
    }
    dialogWindow = made;
    OnCreated();
    return dialogWindow;
}
