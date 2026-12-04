// ChatWindow.cpp

#include "ui/ChatWindow.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "objects/PlayerVehicleControl.h"
#include "ui/MultiplayerToolsTab.h"

#include <format>

namespace
{
    constexpr const char* LayoutFile = "chatwnd.xml";
    constexpr std::string_view TextName = "lblChatText";
    // what the line shows of a longer text: its end (lblChatText is one line, 568 pixels)
    constexpr std::size_t VisibleLength = 60;

    // DirectInput key codes; the open and send keys are the player's (MultiplayerToolsTab)
    constexpr int KeypadEnterKey = KeySetting::KeypadEnter;
    constexpr int EscapeKey = KeySetting::Escape;
    constexpr int BackspaceKey = KeySetting::Backspace;

    // the game's highlight ("Game saved: @fffed11b%1s") and its usual white
    constexpr std::string_view NameColour = "@fffed11b";
    constexpr std::string_view TextColour = "@ffffffff";

    bool IsTyped(int character)
    {
        // '@' would start a colour tag and '%' a format marker in the fading messages
        return character >= 0x20 && character != 0x7F && character != '@' && character != '%' && character != '|';
    }
}

bool ChatWindow::Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* newKeys,
                       SendAction newSend)
{
    keys = newKeys;
    send = std::move(newSend);
    SetLayout(dataDirectory, LayoutFile, "chat");
    if (!RegisterListener<&ChatWindow::OnKeyboardInput>())
    {
        Log::Write("no chat input: the keyboard event is not available");
        return false;
    }
    return true;
}

void ChatWindow::SetAvailable(bool newAvailable)
{
    available = newAvailable;
    if (!available && open)
    {
        Close();
    }
}

void ChatWindow::ShowLine(std::string_view name, std::string_view text)
{
    if (!LuaGame::AddFadingMessage(std::format("{}{}{}: {}", NameColour, name, TextColour, text)))
    {
        Log::Write("chat line not shown (no fading messages)");
    }
}

void ChatWindow::ShowNotice(std::string_view text)
{
    if (!LuaGame::AddFadingMessage(std::format("{}{}", NameColour, text)))
    {
        Log::Write("chat notice not shown (no fading messages)");
    }
}

std::string ChatWindow::ColourName(std::string_view name, std::uint32_t argb)
{
    return std::format("@{:08x}{}{}", argb, name, NameColour);
}

int ChatWindow::GetOpenKey() const
{
    return keys != nullptr ? keys->GetChatOpenKey() : KeySetting::T;
}

int ChatWindow::GetSendKey() const
{
    return keys != nullptr ? keys->GetChatSendKey() : KeySetting::Enter;
}

// The key bindings get every key, also the ones an edit box of the game types (a saved game's
// name): the chat's key is one only while no edit box takes the keys.
bool ChatWindow::IsTypingElsewhere()
{
    const EngineWindow* const window = EngineUserInterface::GetKeyboardWindow();
    return window != nullptr && window->IsKindOf(EngineClasses::EditWindow);
}

EventResult ChatWindow::OnKeyboardInput(const KeyboardInputEvent& event)
{
    const int openKey = GetOpenKey();
    if (!open)
    {
        if (event.pressed != 0 && available && openKey != KeySetting::None && event.keyCode == openKey &&
            !IsTypingElsewhere())
        {
            Open();
            return open ? EventResult::Block : EventResult::Continue;
        }
        return EventResult::Continue;
    }
    if (event.pressed == 0)
    {
        return EventResult::Continue;  // releases go on: nothing held stays on
    }
    if (event.keyCode == GetSendKey() || event.keyCode == KeypadEnterKey)
    {
        const std::string line = text;
        Close();
        if (!line.empty() && send)
        {
            send(line);
        }
    }
    else if (event.keyCode == EscapeKey)
    {
        Close();
    }
    else if (event.keyCode == BackspaceKey)
    {
        if (!text.empty())
        {
            text.pop_back();
            ShowText();
        }
    }
    else if (IsTyped(event.character) && text.size() < NetworkProtocol::MaximumChatLength)
    {
        text.push_back(static_cast<char>(event.character));
        ShowText();
    }
    return EventResult::Block;  // every press is the chat's while it is open
}

void ChatWindow::Open()
{
    if (GetWindow() == nullptr)
    {
        return;
    }
    text.clear();
    ShowText();
    EngineUserInterface::ShowWindow(windowId);
    if (!PlayerVehicleControl::SetKeyboardGameplayControlEnabled(false))
    {
        Log::Write("chat: the keys still drive while typing (keyboard gameplay input not switchable)");
    }
    open = true;
}

void ChatWindow::Close()
{
    open = false;
    text.clear();
    PlayerVehicleControl::SetKeyboardGameplayControlEnabled(true);
    if (HasWindow())
    {
        EngineUserInterface::HideWindow(windowId);
    }
}

void ChatWindow::ShowText()
{
    if (!HasWindow())
    {
        return;  // gone with the interface (a level's load) while the line was open
    }
    if (EngineWindow* const line = window->FindChild(TextName))
    {
        const std::string visible =
            text.size() > VisibleLength ? "..." + text.substr(text.size() - VisibleLength) : text;
        // "Say: %1s_"; the layout's caption is empty, the line is always set here before it shows
        line->SetText(EngineTexts::Format("ep_mp_ChatSay", {visible}));
    }
}
