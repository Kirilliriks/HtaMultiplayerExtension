// ConnectionPackets.cpp
//
// The bytes of the ConnectionPackets.h messages: each packet's Write, then its Read.

#include "network/packets/ConnectionPackets.h"

#include "network/ByteStream.h"
#include "network/packets/AdminPackets.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const HelloPacket& message)
    {
        writer.WriteShortString(message.playerName, MaximumPlayerNameLength);
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteUnsigned32(message.levelNumber);
        writer.WriteUnsigned8(message.ready ? 1 : 0);
        writer.WriteUnsigned8(message.respawn ? 1 : 0);
        writer.WriteShortString(message.hostRoleKey, MaximumHostRoleKeyLength);
        writer.WriteShortString(message.characterModel, MaximumObjectNameLength);
        writer.WriteUnsigned8(message.characterSkin);
        writer.WriteUnsigned16(message.characterCfg);
    }

    bool Read(ByteReader& reader, HelloPacket& message)
    {
        return reader.ReadShortString(message.playerName) && reader.ReadShortString(message.levelName) &&
               reader.ReadUnsigned32(message.levelNumber) && ReadBoolean(reader, message.ready) &&
               ReadBoolean(reader, message.respawn) && reader.ReadShortString(message.hostRoleKey) &&
               reader.ReadShortString(message.characterModel) && reader.ReadUnsigned8(message.characterSkin) &&
               reader.ReadUnsigned16(message.characterCfg);
    }

    void Write(ByteWriter& writer, const WelcomePacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteUnsigned32(message.levelNumber);
        writer.WriteUnsigned8(message.admin ? 1 : 0);
        writer.WriteUnsigned8(message.hostRole ? 1 : 0);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.cinematicSkip));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.voiceChatMode));
        writer.WriteFloat(message.localVoiceDistance);
        writer.WriteUnsigned8(message.syncInspector ? 1 : 0);
    }

    bool Read(ByteReader& reader, WelcomePacket& message)
    {
        std::uint8_t cinematicSkip = 0;
        std::uint8_t voiceChatMode = 0;
        if (!reader.ReadUnsigned8(message.playerId) || !reader.ReadShortString(message.levelName) ||
            !reader.ReadUnsigned32(message.levelNumber) || !ReadBoolean(reader, message.admin) ||
            !ReadBoolean(reader, message.hostRole) || !reader.ReadUnsigned8(cinematicSkip) || cinematicSkip > static_cast<std::uint8_t>(CinematicSkipMode::VotingAll) ||
            !reader.ReadUnsigned8(voiceChatMode) || voiceChatMode > static_cast<std::uint8_t>(VoiceChatMode::CaravanAndLocal) ||
            !reader.ReadFloat(message.localVoiceDistance) || !(message.localVoiceDistance >= 0.0f) ||
            !ReadBoolean(reader, message.syncInspector))
        {
            return false;
        }
        message.cinematicSkip = static_cast<CinematicSkipMode>(cinematicSkip);
        message.voiceChatMode = static_cast<VoiceChatMode>(voiceChatMode);
        return true;
    }

    void Write(ByteWriter& writer, const LeavePacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
    }

    bool Read(ByteReader& reader, LeavePacket& message)
    {
        return reader.ReadUnsigned8(message.playerId);
    }

    void Write(ByteWriter& writer, const LevelChangePacket& message)
    {
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteUnsigned32(message.levelNumber);
    }

    bool Read(ByteReader& reader, LevelChangePacket& message)
    {
        return reader.ReadShortString(message.levelName) && reader.ReadUnsigned32(message.levelNumber);
    }

    void Write(ByteWriter& writer, const JoinPacket& message)
    {
        writer.WriteShortString(message.levelName, MaximumLevelNameLength);
        writer.WriteUnsigned32(message.levelNumber);
        writer.WriteUnsigned8(message.levelHeld ? 1 : 0);
    }

    bool Read(ByteReader& reader, JoinPacket& message)
    {
        return reader.ReadShortString(message.levelName) && reader.ReadUnsigned32(message.levelNumber) &&
               ReadBoolean(reader, message.levelHeld);
    }

    void Write(ByteWriter& writer, const JoinRefusedPacket& message)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.reason));
    }

    void Write(ByteWriter& writer, const PrototypeNamesPacket& message)
    {
        writer.WriteUnsigned32(message.firstId);
        writer.WriteUnsigned8(message.complete ? 1 : 0);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.names.size()));
        for (const std::string& name : message.names)
        {
            writer.WriteShortString(name, MaximumPrototypeNameLength);
        }
    }

    bool Read(ByteReader& reader, PrototypeNamesPacket& message)
    {
        std::uint8_t complete = 0;
        std::uint32_t count = 0;
        if (!reader.ReadUnsigned32(message.firstId) || !reader.ReadUnsigned8(complete) || !reader.ReadUnsigned32(count) ||
            count > MaximumReliablePartSize)
        {
            return false;
        }
        message.complete = complete != 0;
        message.names.resize(count);
        for (std::string& name : message.names)
        {
            if (!reader.ReadShortString(name))
            {
                return false;
            }
        }
        return true;
    }

    bool Read(ByteReader& reader, JoinRefusedPacket& message)
    {
        std::uint8_t reason = 0;
        if (!reader.ReadUnsigned8(reason) || reason > static_cast<std::uint8_t>(JoinRefusal::Banned))
        {
            return false;
        }
        message.reason = static_cast<JoinRefusal>(reason);
        return true;
    }
}
