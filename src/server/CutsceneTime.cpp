// CutsceneTime.cpp

#include "server/CutsceneTime.h"

#include <algorithm>
#include <cstring>

namespace
{
    constexpr std::size_t PageHeaderSize = 27;  // "OggS", version, flags, granule (8), serial, sequence, checksum, segments

    std::uint64_t ReadLittleEndian(std::span<const std::uint8_t> bytes, std::size_t offset, std::size_t size)
    {
        std::uint64_t value = 0;
        for (std::size_t index = 0; index < size; ++index)
        {
            value |= static_cast<std::uint64_t>(bytes[offset + index]) << (8 * index);
        }
        return value;
    }

    bool IsPage(std::span<const std::uint8_t> file, std::size_t offset)
    {
        return offset + PageHeaderSize <= file.size() && std::memcmp(file.data() + offset, "OggS", 4) == 0;
    }
}

double CutsceneTime::GetSeconds(const std::vector<CutsceneItemTime>& items, const std::vector<CutsceneLineTime>& lines,
                                double waitWhenStopSeconds)
{
    double seconds = 0.0;
    for (const CutsceneItemTime& item : items)
    {
        const double play = std::max(0.0, static_cast<double>(item.time) - item.fadeInTime - item.fadeOutTime);
        seconds += 2.0 * item.fadeInTime + play + 2.0 * item.fadeOutTime;
        seconds += item.waitWhenStop ? waitWhenStopSeconds : 0.0;
    }
    for (const CutsceneLineTime& line : lines)
    {
        seconds += line.delay + std::max(line.time, line.voiceSeconds);
    }
    return seconds;
}

std::optional<double> CutsceneTime::GetOggVorbisSeconds(std::span<const std::uint8_t> file)
{
    // the first page holds the identification header alone: "\x01vorbis", version (4), channels (1), sample rate (4)
    if (!IsPage(file, 0))
    {
        return std::nullopt;
    }
    const std::size_t segments = file[26];
    const std::size_t packet = PageHeaderSize + segments;
    if (packet + 16 > file.size() || file[packet] != 1 || std::memcmp(file.data() + packet + 1, "vorbis", 6) != 0)
    {
        return std::nullopt;
    }
    const auto sampleRate = static_cast<std::uint32_t>(ReadLittleEndian(file, packet + 12, 4));
    // the last page's granule position: the samples up to its end
    for (std::size_t offset = file.size() - PageHeaderSize + 1; offset-- > 0;)
    {
        if (IsPage(file, offset))
        {
            const std::uint64_t samples = ReadLittleEndian(file, offset + 6, 8);
            if (sampleRate == 0 || samples == ~std::uint64_t{0})
            {
                return std::nullopt;
            }
            return static_cast<double>(samples) / sampleRate;
        }
    }
    return std::nullopt;
}
