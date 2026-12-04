// LayoutWindow.cpp

#include "ui/LayoutWindow.h"
#include "tools/PathText.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineWindow.h"

std::filesystem::path LayoutPath(const std::filesystem::path& dataDirectory, std::string_view file)
{
    const std::filesystem::path directory = dataDirectory / "ui";
    std::filesystem::path path = directory.lexically_relative(EngineProtocol::GetGameDirectory());
    if (path.empty())
    {
        path = directory;
    }
    return file.empty() ? path : path / file;
}

void LayoutWindow::SetLayout(const std::filesystem::path& dataDirectory, std::string_view file, std::string_view newWhat)
{
    layoutFile = LayoutPath(dataDirectory, file);
    what = newWhat;
}

bool LayoutWindow::HasWindow()
{
    if (window != nullptr && EngineUserInterface::GetWindow(windowId) == window)
    {
        return true;
    }
    window = nullptr;
    shown = false;
    return false;
}

EngineWindow* LayoutWindow::GetWindow()
{
    if (HasWindow() || failed || layoutFile.empty())
    {
        return window;
    }
    window = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, layoutFile);
    windowId = window != nullptr ? EngineUserInterface::AddWindow(window) : -1;
    if (windowId < 0)
    {
        Log::Write("{}: window {} not opened", what, PathText(layoutFile));
        window = nullptr;
        failed = true;
    }
    return window;
}

void LayoutWindow::ShowInFront()
{
    if (!HasWindow())
    {
        return;
    }
    if (!shown)
    {
        EngineUserInterface::ShowWindow(windowId);
        shown = true;
    }
    BringToFront();
}

void LayoutWindow::BringToFront()
{
    if (!shown || !HasWindow())
    {
        return;
    }
    EngineWindow* const parent = window->GetParent();
    if (parent != nullptr && !parent->MoveChildToFront(window) && !frontFailed)
    {
        Log::Write("{}: {} cannot be put over the other windows", what, PathText(layoutFile));
        frontFailed = true;
    }
}

void LayoutWindow::Hide()
{
    const bool wasShown = shown;
    shown = false;
    if (wasShown && HasWindow())
    {
        EngineUserInterface::HideWindow(windowId);
    }
}

bool LayoutWindow::WasHiddenByGame(int hiddenWindowId)
{
    if (!shown || hiddenWindowId != windowId || EngineUserInterface::IsWindowShown(windowId))
    {
        return false;
    }
    shown = false;
    Log::Write("{}: the game hid {}", what, PathText(layoutFile));
    return true;
}
