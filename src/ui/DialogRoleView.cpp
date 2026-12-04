// DialogRoleView.cpp

#include "ui/DialogRoleView.h"
#include "tools/PathText.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineNpc.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "ui/LayoutWindow.h"

#include <cstdint>
#include <format>
#include <string_view>
#include <utility>

namespace
{
    constexpr const char* LayoutFile = "dialogrolewnd.xml";
    constexpr std::string_view LabelName = "MultiplayerExtensionDialogRole";
    // the word "Listener": a grey lighter than the label's text, still readable on its grey fill
    constexpr std::uint32_t ListenerColor = 0xFF7A7A7A;

    // A text colour inside a window's text: '@' and the colour's 8 hex digits (ARGB), as the
    // game's own strings write it (e.g. "@ffff0000Cannot buy").
    std::string ColorCode(std::uint32_t argb)
    {
        return std::format("@{:08x}", argb);
    }

    // text in color, then the window's own text colour again
    std::string Colored(std::string_view text, std::uint32_t color, std::uint32_t textColor)
    {
        return ColorCode(color) + std::string(text) + ColorCode(textColor);
    }

    // A player's name as text: its own '@' and '%' would be read as colours and formats.
    std::string PlainName(std::string_view name)
    {
        std::string plain;
        for (const char character : name)
        {
            if (character != '@' && character != '%')
            {
                plain += character;
            }
        }
        return plain;
    }
}

bool DialogRoleView::Start(const std::filesystem::path& dataDirectory, RoleFunction newRole)
{
    role = std::move(newRole);
    layoutFile = LayoutPath(dataDirectory, LayoutFile);
    if (!RegisterListener<&DialogRoleView::OnDialogMessageChanged>())
    {
        Log::Write("dialogs: the talk window shows no role (the dialog message event is not available)");
        return false;
    }
    return true;
}

// The label lives in the conversation window, which the game keeps from talk to talk: its text is
// set at each npc line (empty without a role).
void DialogRoleView::OnDialogMessageChanged(const DialogMessageChangedEvent& event)
{
    const State state = role ? role() : State{};
    EngineWindow* const label = GetLabel(static_cast<EngineWindow*>(event.textWindow), state.role != Role::None);
    if (label != nullptr)
    {
        label->SetText(state.role == Role::None ? std::string() : GetText(state, label->GetTextColor()));
    }
}

// Made once (again for a new interface, a level load) at the npc text box's bottom, over it: a
// window's first child is drawn over its siblings.
EngineWindow* DialogRoleView::GetLabel(EngineWindow* textWindow, bool create)
{
    EngineWindow* const conversation = EngineNpc::GetDialogWindow(EngineProtocolDialogWindow_Conversation);
    if (conversation == nullptr || textWindow == nullptr)
    {
        return nullptr;
    }
    if (EngineWindow* const label = conversation->FindChild(LabelName))
    {
        return label;
    }
    if (!create || labelFailed)
    {
        return nullptr;
    }
    EngineWindow* const label = EngineUserInterface::CreateWindowFromLayout(EngineClasses::Window, layoutFile);
    if (label == nullptr || !conversation->AddChild(label))
    {
        Log::Write("dialogs: the role label {} could not be made", PathText(layoutFile));
        labelFailed = true;
        return nullptr;
    }
    const EngineWindow::Rectangle text = textWindow->GetRectangle();
    const EngineWindow::Rectangle own = label->GetRectangle();
    label->SetPosition(text.x + (text.width - own.width) * 0.5f, text.y + text.height - own.height);
    conversation->MoveChildToFront(label);
    return label;
}

std::string DialogRoleView::GetText(const State& state, std::uint32_t textColor)
{
    const std::uint32_t hoverColor = EngineNpc::GetDialogReplyColor(true);
    if (state.role == Role::StoryTeller)
    {
        return EngineTexts::Format("ep_mp_DialogRoleStoryTeller",
                                   {Colored(EngineTexts::Get("ep_mp_DialogRoleStoryTellerName"), hoverColor, textColor)});
    }
    if (state.role == Role::Personal)
    {
        return EngineTexts::Format("ep_mp_DialogRolePersonal",
                                   {Colored(EngineTexts::Get("ep_mp_DialogRolePersonalName"), hoverColor, textColor)});
    }
    return EngineTexts::Format("ep_mp_DialogRoleListener",
                               {Colored(EngineTexts::Get("ep_mp_DialogRoleListenerName"), ListenerColor, textColor),
                                Colored(PlainName(state.storyTellerName), hoverColor, textColor)});
}
