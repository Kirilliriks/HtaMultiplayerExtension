// ChatPackets.cpp
//
// The bytes of the ChatPackets.h messages: each packet's Write, then its Read.

#include "network/packets/ChatPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const ChatMessagePacket& message)
    {
        writer.WriteUnsigned32(message.stream);
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.playerId);
        writer.WriteShortString(message.chatText, MaximumChatLength);
    }

    bool Read(ByteReader& reader, ChatMessagePacket& message)
    {
        return reader.ReadUnsigned32(message.stream) && reader.ReadUnsigned32(message.sequence) &&
               reader.ReadUnsigned8(message.playerId) &&
               reader.ReadShortString(message.chatText) && message.chatText.size() <= MaximumChatLength;
    }

    void Write(ByteWriter& writer, const VoiceFramePacket& message)
    {
        const std::size_t size = std::min(message.voiceData.size(), MaximumVoiceFrameBytes);
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.voiceChannels);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(size));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(size >> 8));
        writer.WriteBytes(std::span(message.voiceData).first(size));
    }

    bool Read(ByteReader& reader, VoiceFramePacket& message)
    {
        std::uint8_t sizeLow = 0;
        std::uint8_t sizeHigh = 0;
        if (!reader.ReadUnsigned8(message.playerId) || !reader.ReadUnsigned32(message.sequence) ||
            !reader.ReadUnsigned8(message.voiceChannels) || message.voiceChannels == 0 ||
            (message.voiceChannels & ~VoiceChannels::All) != 0 || !reader.ReadUnsigned8(sizeLow) ||
            !reader.ReadUnsigned8(sizeHigh))
        {
            return false;
        }
        const std::size_t size = sizeLow | (static_cast<std::size_t>(sizeHigh) << 8);
        return size > 0 && size <= MaximumVoiceFrameBytes && reader.ReadBytes(size, message.voiceData);
    }
}
