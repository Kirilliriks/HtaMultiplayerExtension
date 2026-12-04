// ChatPackets.h
//
// The chat and the voice chat.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // The voice chat the host allows (its voice-chat-mode): the channels its players may talk on.
    enum class VoiceChatMode : std::uint8_t
    {
        Disabled = 0,
        CaravanOnly = 1,      // to the members of the own caravan, wherever they are
        LocalOnly = 2,        // to every player whose truck is within the local voice distance
        CaravanAndLocal = 3,  // both, each with its own key
    };

    // The channels of a VoiceFrame, as bits (both: the caravan and the players near the speaker).
    namespace VoiceChannels
    {
        constexpr std::uint8_t Caravan = 1;
        constexpr std::uint8_t Local = 2;
        constexpr std::uint8_t All = Caravan | Local;
    }

    // The channels the mode allows (VoiceChannels bits).
    constexpr std::uint8_t GetAllowedVoiceChannels(VoiceChatMode mode)
    {
        return static_cast<std::uint8_t>(mode) & VoiceChannels::All;
    }

    // ChatMessage (both ways): a chat line (text): client -> host a line its player wrote; host ->
    // client a line of another player (playerId: who wrote it). Numbered from 1 in a stream (the
    // client's: new when it starts; the host's: the client's scene stream); a receiver takes only
    // the next number
    struct ChatMessagePacket
    {
        static constexpr MessageType Type = MessageType::ChatMessage;

        std::uint32_t stream = 0;
        std::uint32_t sequence = 0;
        PlayerId playerId = UnassignedPlayerId;  // who wrote it
        std::string chatText;
    };

    // VoiceFrame (both ways): (unreliable) 20 ms of a player's voice, Opus-coded (at most
    // MaximumVoiceFrameBytes), and the channels it talks on (bits of VoiceChannels: its caravan,
    // the players near it): client -> host what its player says while a talk key is held; host ->
    // client another player's (playerId), sent only to the players that hear it - the members of
    // its caravan, the playing clients whose trucks are within the local voice distance of its
    // truck. Numbered per speaker (sequence), a receiver plays them in order
    struct VoiceFramePacket
    {
        static constexpr MessageType Type = MessageType::VoiceFrame;

        PlayerId playerId = UnassignedPlayerId;  // who speaks
        std::uint32_t sequence = 0;
        std::uint8_t voiceChannels = 0;          // VoiceChannels bits
        std::vector<std::uint8_t> voiceData;     // the Opus packet
    };

    // Each packet's bytes, written and read the same way (ChatPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const ChatMessagePacket& message);
    bool Read(ByteReader& reader, ChatMessagePacket& message);
    void Write(ByteWriter& writer, const VoiceFramePacket& message);
    bool Read(ByteReader& reader, VoiceFramePacket& message);
}
