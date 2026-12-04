// ObjectXmlCodec.cpp

#include "network/ObjectXmlCodec.h"

#include <zstd.h>

namespace
{
    constexpr int CompressionLevel = 9;  // a truck's text is a few kilobytes, encoded once a spawn or save
}

std::vector<std::uint8_t> ObjectXmlCodec::Encode(std::string_view text)
{
    if (text.empty() || text.size() > MaximumTextSize)
    {
        return {};
    }
    std::vector<std::uint8_t> data(ZSTD_compressBound(text.size()));
    const std::size_t size = ZSTD_compress(data.data(), data.size(), text.data(), text.size(), CompressionLevel);
    if (ZSTD_isError(size))
    {
        return {};
    }
    data.resize(size);
    return data;
}

std::optional<std::string> ObjectXmlCodec::Decode(std::span<const std::uint8_t> data)
{
    // the frame names its text's size (ZSTD_compress writes it): a size the frame does not name, or
    // one too large, is refused before anything is made
    const unsigned long long size = ZSTD_getFrameContentSize(data.data(), data.size());
    if (size == ZSTD_CONTENTSIZE_UNKNOWN || size == ZSTD_CONTENTSIZE_ERROR || size == 0 || size > MaximumTextSize)
    {
        return std::nullopt;
    }
    std::string text(static_cast<std::size_t>(size), '\0');
    const std::size_t decoded = ZSTD_decompress(text.data(), text.size(), data.data(), data.size());
    if (ZSTD_isError(decoded) || decoded != text.size())
    {
        return std::nullopt;
    }
    return text;
}
