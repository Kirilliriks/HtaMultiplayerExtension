// TomlGameText.h - a text of the game in one of the mod's TOML files.
//
// The game's texts (a player's name, a server's name as its player typed it) are windows-1251 and a TOML file's
// strings are UTF-8. toml++ does not write bytes that are no UTF-8 as they are (it escapes them one by one and leaves
// the last one out), so such a text does not read back. A text of ASCII characters alone is written as it is, under
// its key; any other as its bytes in base64, under the key with "64" after it ("name64"), and reads back byte for byte.

#pragma once

#include <toml++/toml.hpp>

#include <algorithm>
#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace TomlGameText
{
    constexpr std::string_view Base64Digits = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

    inline std::string ToBase64(std::span<const std::uint8_t> bytes)
    {
        std::string text;
        for (std::size_t index = 0; index < bytes.size(); index += 3)
        {
            const std::size_t count = std::min<std::size_t>(3, bytes.size() - index);
            std::uint32_t group = 0;
            for (std::size_t offset = 0; offset < 3; ++offset)
            {
                group = (group << 8) | (offset < count ? bytes[index + offset] : 0u);
            }
            for (std::size_t digit = 0; digit < 4; ++digit)
            {
                text += digit <= count ? Base64Digits[(group >> (18 - 6 * digit)) & 0x3F] : '=';
            }
        }
        return text;
    }

    // nothing for text that is no base64
    inline std::optional<std::vector<std::uint8_t>> FromBase64(std::string_view text)
    {
        if (text.size() % 4 != 0)
        {
            return std::nullopt;
        }
        std::vector<std::uint8_t> bytes;
        for (std::size_t index = 0; index < text.size(); index += 4)
        {
            std::uint32_t group = 0;
            std::size_t padding = 0;
            for (std::size_t digit = 0; digit < 4; ++digit)
            {
                const char character = text[index + digit];
                const std::size_t value = character == '=' ? 0 : Base64Digits.find(character);
                if (value == std::string_view::npos || (character == '=' ? index + 4 != text.size() || digit < 2 : padding > 0))
                {
                    return std::nullopt;
                }
                padding += character == '=' ? 1 : 0;
                group = (group << 6) | static_cast<std::uint32_t>(value);
            }
            for (std::size_t byte = 0; byte < 3 - padding; ++byte)
            {
                bytes.push_back(static_cast<std::uint8_t>(group >> (16 - 8 * byte)));
            }
        }
        return bytes;
    }

    // The text into the table: under key when it is ASCII, else its bytes in base64 under key + "64".
    inline void Write(toml::table& table, std::string_view key, std::string_view text)
    {
        if (std::ranges::all_of(text, [](char character) { return static_cast<unsigned char>(character) < 0x80; }))
        {
            table.insert_or_assign(key, text);
            return;
        }
        const auto* const bytes = reinterpret_cast<const std::uint8_t*>(text.data());
        table.insert_or_assign(std::string(key) + "64", ToBase64(std::span(bytes, text.size())));
    }

    // The text Write put into the table; empty when it has none, or its base64 cannot be read.
    inline std::string Read(const toml::table& table, std::string_view key)
    {
        if (const std::optional<std::string> encoded = table[std::string(key) + "64"].value<std::string>())
        {
            const std::optional<std::vector<std::uint8_t>> bytes = FromBase64(*encoded);
            return bytes ? std::string(bytes->begin(), bytes->end()) : std::string();
        }
        return table[key].value_or(std::string());
    }
}
