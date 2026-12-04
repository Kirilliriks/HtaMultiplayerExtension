// ChatWindow.h
//
// The co-op chat's input line in the game's look (ui\chatwnd.xml: a small frame at the bottom
// left). It is not a modal window: the game goes on, the mouse still turns the camera and fires.
// T opens it while the chat is available (SetAvailable: a level with other players); the keys
// then type into it and do nothing else. T and Enter are the defaults of the keys on the
// Multiplayer Extension's page in the game's Options (MultiplayerToolsTab). Each key's character is the one the game's own edit boxes
// get (KeyboardInputEvent: the player's keyboard layout, the game's ANSI code page), and the
// keyboard's gameplay input is off (PlayerVehicleControl) until the line closes. Enter sends the
// line (the send action) and closes it, keypad Enter too; Esc closes it any time. Only those close
// it: T (the open key) types its letter like any other ("t", the Russian "е"). Backspace takes the
// last character back.
// The lines everyone wrote show as the game's fading messages (ShowLine: "Name: text", the name in
// the game's highlight colour).

#pragma once

#include "listeners/EngineListener.h"
#include "ui/LayoutWindow.h"

#include <cstdint>
#include <filesystem>
#include <functional>
#include <string>
#include <string_view>

class EngineWindow;
class MultiplayerToolsTab;

class ChatWindow : public EngineListener, private LayoutWindow
{
public:
    using SendAction = std::function<void(const std::string& text)>;

    // Registers the keyboard event; false when this game build has none (logged), there is no
    // chat input then. dataDirectory: the extension's folder (ui\); keys: the player's chat keys
    // (null: T and Enter).
    bool Start(const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* keys, SendAction send);

    // Every tick: whether the chat can be used now; when not, an open line closes (unsent).
    void SetAvailable(bool available);

    bool IsOpen() const { return open; }

    // A chat line in the game's fading messages. name and text without '@' and '%'.
    static void ShowLine(std::string_view name, std::string_view text);
    // A line of the game's own (a player joined, left, its truck was destroyed), in the names' colour.
    static void ShowNotice(std::string_view text);
    // A name inside a notice's text in that colour (ARGB), the notice's own colour after it.
    static std::string ColourName(std::string_view name, std::uint32_t argb);

private:
    EventResult OnKeyboardInput(const KeyboardInputEvent& event);
    // The player types into an edit box of the game: its keys are no chat keys.
    static bool IsTypingElsewhere();

    void Open();
    void Close();
    void ShowText();

    int GetOpenKey() const;
    int GetSendKey() const;

    const MultiplayerToolsTab* keys = nullptr;
    SendAction send;
    bool available = false;
    bool open = false;
    std::string text;  // typed so far
};
