// KeyNames.h
//
// The keys a test names, as DirectInput key codes (DIK_*, what the game's input plugin reads): by
// name ("ESCAPE", "RETURN", "F10", "A", "UP", ...; any case, also "0x1C"), and the key (with Shift
// or without, a US keyboard's layout) that types a character.

#pragma once

#include <optional>
#include <string_view>

namespace KeyNames
{
    struct TypedKey
    {
        int keyCode = 0;
        bool shift = false;
    };

    // The key of a name; nothing for an unknown one.
    std::optional<int> Find(std::string_view name);
    // The key that types character; nothing for one no key of a US layout types.
    std::optional<TypedKey> FindTyped(char character);
}
