// ObjectXmlCodec.h
//
// A game object serialized (EngineObject::SaveXml: the game's own XML of the object and every child
// it keeps) in a compact binary form for the network and the co-op save, and back: the text
// compressed with zstd. Nothing of the game's fields is known here; Decode gives back exactly the
// text Encode was given.

#pragma once

#include <cstdint>
#include <optional>
#include <span>
#include <string>
#include <string_view>
#include <vector>

namespace ObjectXmlCodec
{
    constexpr std::size_t MaximumTextSize = 1024 * 1024;  // a larger text is refused

    // The text's binary form; empty for an empty or too large text.
    std::vector<std::uint8_t> Encode(std::string_view text);
    // The text again; nothing for data Encode did not make (cut short, too large).
    std::optional<std::string> Decode(std::span<const std::uint8_t> data);
}
