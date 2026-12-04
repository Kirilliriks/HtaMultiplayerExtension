// KeyNames.cpp

#include "KeyNames.h"

#include <algorithm>
#include <cctype>
#include <charconv>
#include <string>
#include <utility>

namespace
{
    // DirectInput's key codes (dinput.h DIK_*) by the names a test uses
    constexpr std::pair<std::string_view, int> Keys[] = {
        {"ESCAPE", 0x01}, {"ESC", 0x01}, {"1", 0x02}, {"2", 0x03}, {"3", 0x04}, {"4", 0x05}, {"5", 0x06},
        {"6", 0x07}, {"7", 0x08}, {"8", 0x09}, {"9", 0x0A}, {"0", 0x0B}, {"MINUS", 0x0C}, {"EQUALS", 0x0D},
        {"BACKSPACE", 0x0E}, {"TAB", 0x0F}, {"Q", 0x10}, {"W", 0x11}, {"E", 0x12}, {"R", 0x13}, {"T", 0x14},
        {"Y", 0x15}, {"U", 0x16}, {"I", 0x17}, {"O", 0x18}, {"P", 0x19}, {"LBRACKET", 0x1A}, {"RBRACKET", 0x1B},
        {"RETURN", 0x1C}, {"ENTER", 0x1C}, {"LCONTROL", 0x1D}, {"A", 0x1E}, {"S", 0x1F}, {"D", 0x20},
        {"F", 0x21}, {"G", 0x22}, {"H", 0x23}, {"J", 0x24}, {"K", 0x25}, {"L", 0x26}, {"SEMICOLON", 0x27},
        {"APOSTROPHE", 0x28}, {"GRAVE", 0x29}, {"LSHIFT", 0x2A}, {"BACKSLASH", 0x2B}, {"Z", 0x2C},
        {"X", 0x2D}, {"C", 0x2E}, {"V", 0x2F}, {"B", 0x30}, {"N", 0x31}, {"M", 0x32}, {"COMMA", 0x33},
        {"PERIOD", 0x34}, {"SLASH", 0x35}, {"RSHIFT", 0x36}, {"LALT", 0x38}, {"SPACE", 0x39},
        {"CAPSLOCK", 0x3A}, {"F1", 0x3B}, {"F2", 0x3C}, {"F3", 0x3D}, {"F4", 0x3E}, {"F5", 0x3F},
        {"F6", 0x40}, {"F7", 0x41}, {"F8", 0x42}, {"F9", 0x43}, {"F10", 0x44}, {"F11", 0x57}, {"F12", 0x58},
        {"NUMPADENTER", 0x9C}, {"RCONTROL", 0x9D}, {"RALT", 0xB8}, {"HOME", 0xC7}, {"UP", 0xC8},
        {"PAGEUP", 0xC9}, {"LEFT", 0xCB}, {"RIGHT", 0xCD}, {"END", 0xCF}, {"DOWN", 0xD0}, {"PAGEDOWN", 0xD1},
        {"INSERT", 0xD2}, {"DELETE", 0xD3}, {"NUMPAD0", 0x52}, {"NUMPAD1", 0x4F}, {"NUMPAD2", 0x50},
        {"NUMPAD3", 0x51}, {"NUMPAD5", 0x4C}, {"NUMPAD8", 0x48}};

    // a US layout's characters with Shift and the character of the same key without it
    constexpr std::string_view Shifted = "!@#$%^&*()_+{}:\"~|<>?";
    constexpr std::string_view Unshifted = "1234567890-=[];'`\\,./";
}

std::optional<int> KeyNames::Find(std::string_view name)
{
    if (name.size() > 2 && name[0] == '0' && (name[1] == 'x' || name[1] == 'X'))
    {
        int code = 0;
        const auto [end, error] = std::from_chars(name.data() + 2, name.data() + name.size(), code, 16);
        return error == std::errc{} && end == name.data() + name.size() && code > 0 && code <= 0xFF
                   ? std::optional<int>(code)
                   : std::nullopt;
    }
    std::string upper(name);
    std::ranges::transform(upper, upper.begin(), [](unsigned char character) { return static_cast<char>(std::toupper(character)); });
    const auto found = std::ranges::find(Keys, std::string_view(upper), &std::pair<std::string_view, int>::first);
    return found != std::ranges::end(Keys) ? std::optional<int>(found->second) : std::nullopt;
}

std::optional<KeyNames::TypedKey> KeyNames::FindTyped(char character)
{
    bool shift = false;
    if (const std::size_t index = Shifted.find(character); index != std::string_view::npos)
    {
        character = Unshifted[index];
        shift = true;
    }
    else if (std::isupper(static_cast<unsigned char>(character)) != 0)
    {
        shift = true;
    }
    std::optional<int> code;
    switch (character)
    {
    case ' ': code = Find("SPACE"); break;
    case '-': code = Find("MINUS"); break;
    case '=': code = Find("EQUALS"); break;
    case '[': code = Find("LBRACKET"); break;
    case ']': code = Find("RBRACKET"); break;
    case ';': code = Find("SEMICOLON"); break;
    case '\'': code = Find("APOSTROPHE"); break;
    case '`': code = Find("GRAVE"); break;
    case '\\': code = Find("BACKSLASH"); break;
    case ',': code = Find("COMMA"); break;
    case '.': code = Find("PERIOD"); break;
    case '/': code = Find("SLASH"); break;
    default:
        if (std::isalnum(static_cast<unsigned char>(character)) != 0)
        {
            code = Find(std::string_view(&character, 1));
        }
        break;
    }
    return code ? std::optional<TypedKey>(TypedKey{*code, shift}) : std::nullopt;
}
