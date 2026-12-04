// WindowTree.cpp

#include "WindowTree.h"

#include "EngineProtocol.h"
#include "objects/EngineMemory.h"
#include "objects/EngineWindow.h"

#include <cmath>
#include <format>

namespace
{
    constexpr int MaximumDepth = 32;  // the game's windows are a few levels deep; a loop is not followed

    void Visit(const EngineWindow& window, int depth, float parentX, float parentY, bool parentShown, bool all,
               std::vector<WindowTree::Entry>& entries)
    {
        const EngineWindow::Rectangle rectangle = window.GetRectangle();
        const float x = parentX + rectangle.x;
        const float y = parentY + rectangle.y;
        const bool shown = depth == 0 ? window.IsShown() : parentShown;
        if (!shown && !all)
        {
            return;
        }
        entries.push_back({&window, depth, static_cast<int>(std::lround(x)), static_cast<int>(std::lround(y)),
                           static_cast<int>(std::lround(rectangle.width)), static_cast<int>(std::lround(rectangle.height)),
                           shown});
        if (depth >= MaximumDepth)
        {
            return;
        }
        for (const EngineWindow* child = window.GetFirstChild(); child != nullptr; child = child->GetNextSibling())
        {
            Visit(*child, depth + 1, x, y, shown, all, entries);
        }
    }

    // the screen's root window, the parent of every shown top window; null before the interface
    const EngineWindow* FindRoot()
    {
        const EngineProtocolLayouts& layouts = EngineProtocol::GetLayouts();
        const auto application = EngineMemory::Read<std::uintptr_t>(layouts.applicationVariable);
        return application != 0 ? EngineWindow::At(application + layouts.applicationRootWindow) : nullptr;
    }
}

std::vector<WindowTree::Entry> WindowTree::Read(bool all)
{
    std::vector<Entry> entries;
    if (const EngineWindow* const root = FindRoot())
    {
        for (const EngineWindow* top = root->GetFirstChild(); top != nullptr; top = top->GetNextSibling())
        {
            Visit(*top, 0, 0.0f, 0.0f, true, all, entries);
        }
    }
    return entries;
}

std::vector<WindowTree::Entry> WindowTree::ReadSubtree(const Entry& top)
{
    std::vector<Entry> entries;
    const EngineWindow::Rectangle rectangle = top.window->GetRectangle();
    Visit(*top.window, top.depth, static_cast<float>(top.x) - rectangle.x, static_cast<float>(top.y) - rectangle.y, true,
          false, entries);
    return entries;
}

std::optional<WindowTree::Entry> WindowTree::FindShown(std::string_view path)
{
    std::vector<Entry> scope = Read(false);
    std::optional<Entry> found;
    while (!path.empty())
    {
        const std::size_t slash = path.find('/');
        const std::string_view name = path.substr(0, slash);
        path = slash == std::string_view::npos ? std::string_view() : path.substr(slash + 1);
        found.reset();
        for (const Entry& entry : scope)
        {
            if (entry.window->GetName() == name)
            {
                found = entry;
                break;
            }
        }
        if (!found)
        {
            return std::nullopt;
        }
        scope = ReadSubtree(*found);
        scope.erase(scope.begin());  // the next part is one of its children
    }
    return found;
}

std::string WindowTree::Describe(const std::vector<Entry>& entries, int baseDepth, bool flags)
{
    std::string text;
    for (const Entry& entry : entries)
    {
        const std::string_view caption = entry.window->GetText();
        text += std::format("{}{}{} {},{} {}x{} id={}{}{}\n", std::string(static_cast<std::size_t>(2 * (entry.depth - baseDepth)), ' '),
                            entry.window->GetName(), caption.empty() ? std::string() : std::format(" \"{}\"", caption),
                            entry.x, entry.y, entry.width, entry.height, entry.window->GetCommandId(),
                            flags ? std::format(" flags=0x{:X}", entry.window->GetFlags()) : std::string(),
                            entry.shown ? "" : " hidden");
    }
    if (!text.empty())
    {
        text.pop_back();  // (no newline after the last line)
    }
    return text;
}
