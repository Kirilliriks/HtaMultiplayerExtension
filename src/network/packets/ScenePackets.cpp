// ScenePackets.cpp
//
// The bytes of the ScenePackets.h messages: each packet's Write, then its Read.

#include "network/packets/ScenePackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const SceneEventPacket& message)
    {
        writer.WriteUnsigned32(message.stream);
        writer.WriteUnsigned32(message.sequence);
        WriteSceneEvent(writer, message.sceneEvent);
    }

    bool Read(ByteReader& reader, SceneEventPacket& message)
    {
        if (!reader.ReadUnsigned32(message.stream) || !reader.ReadUnsigned32(message.sequence))
        {
            return false;
        }
        if (!ReadSceneEvent(reader, message.sceneEvent))
        {
            message.sceneEvent = SceneEvent();
            message.unreadable = std::format("{} at byte {}",
                                             reader.GetFailure().empty() ? "the data ended early or a value is out of range"
                                                                         : reader.GetFailure(),
                                             reader.GetPosition());
        }
        return true;
    }

    void Write(ByteWriter& writer, const GameTimePacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(static_cast<std::uint64_t>(message.gameTime)));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(static_cast<std::uint64_t>(message.gameTime) >> 32));
    }

    bool Read(ByteReader& reader, GameTimePacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadInteger64(reader, message.gameTime);
    }

    void Write(ByteWriter& writer, const WeatherPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.weather));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.dayTime + 1));  // -1 .. 3 as 0 .. 4
    }

    bool Read(ByteReader& reader, WeatherPacket& message)
    {
        std::uint8_t dayTime = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !ReadInteger32(reader, message.weather) ||
            !reader.ReadUnsigned8(dayTime) || dayTime > 4)
        {
            return false;
        }
        message.dayTime = static_cast<std::int32_t>(dayTime) - 1;
        return true;
    }

    void Write(ByteWriter& writer, const RadarSettingsPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(static_cast<std::uint8_t>((message.radar.showNavPoints ? 1 : 0) |
                                                        (message.radar.showVehicles ? 2 : 0) |
                                                        (message.radar.showTurrets ? 4 : 0) |
                                                        (message.radar.showDistances ? 8 : 0)));
        writer.WriteFloat(message.radar.scanRadius);
    }

    bool Read(ByteReader& reader, RadarSettingsPacket& message)
    {
        std::uint8_t shown = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(shown) || shown > 15 ||
            !reader.ReadFloat(message.radar.scanRadius))
        {
            return false;
        }
        message.radar.showNavPoints = (shown & 1) != 0;
        message.radar.showVehicles = (shown & 2) != 0;
        message.radar.showTurrets = (shown & 4) != 0;
        message.radar.showDistances = (shown & 8) != 0;
        return true;
    }

    void Write(ByteWriter& writer, const GameTimeRequestPacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(message.sequence);
    }

    bool Read(ByteReader& reader, GameTimeRequestPacket& message)
    {
        return reader.ReadUnsigned8(message.playerId) && reader.ReadUnsigned32(message.sequence);
    }

    void Write(ByteWriter& writer, const SceneProgressPacket& message)
    {
        writer.WriteUnsigned32(message.stream);
        writer.WriteUnsigned32(message.seenSceneEvents);
    }

    bool Read(ByteReader& reader, SceneProgressPacket& message)
    {
        return reader.ReadUnsigned32(message.stream) && reader.ReadUnsigned32(message.seenSceneEvents);
    }

    void Write(ByteWriter& writer, const PersonalTriggerPacket& message)
    {
        writer.WriteShortString(message.triggerName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.eventId));
    }

    bool Read(ByteReader& reader, PersonalTriggerPacket& message)
    {
        std::uint32_t eventId = 0;
        if (!reader.ReadShortString(message.triggerName) || message.triggerName.empty() || !reader.ReadUnsigned32(eventId))
        {
            return false;
        }
        message.eventId = static_cast<std::int32_t>(eventId);
        return true;
    }

    void Write(ByteWriter& writer, const PersonalCutsceneEndPacket& message)
    {
        writer.WriteUnsigned32(message.number);
        writer.WriteUnsigned8(message.skipped ? 1 : 0);
    }

    bool Read(ByteReader& reader, PersonalCutsceneEndPacket& message)
    {
        return reader.ReadUnsigned32(message.number) && ReadBoolean(reader, message.skipped);
    }

    void Write(ByteWriter& writer, const CinematicSkipPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.seenSceneEvents);
    }

    bool Read(ByteReader& reader, CinematicSkipPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && reader.ReadUnsigned32(message.seenSceneEvents);
    }

    void Write(ByteWriter& writer, const CinematicCopyEndedPacket& message)
    {
        writer.WriteUnsigned32(message.seenSceneEvents);
    }

    bool Read(ByteReader& reader, CinematicCopyEndedPacket& message)
    {
        return reader.ReadUnsigned32(message.seenSceneEvents);
    }

    void Write(ByteWriter& writer, const MessageBoxQuestionPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.messageBoxId));
        writer.WriteUnsigned8(message.messageBoxPause ? 1 : 0);
    }

    bool Read(ByteReader& reader, MessageBoxQuestionPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadInteger32(reader, message.messageBoxId) &&
               ReadBoolean(reader, message.messageBoxPause);
    }

    void Write(ByteWriter& writer, const MessageBoxAnswerPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.messageBoxAnswer));
    }

    bool Read(ByteReader& reader, MessageBoxAnswerPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadInteger32(reader, message.messageBoxAnswer);
    }

    void Write(ByteWriter& writer, const QuestChangePacket& message)
    {
        writer.WriteShortString(message.questName, MaximumQuestNameLength);
        writer.WriteUnsigned8(message.questAction);
    }

    bool Read(ByteReader& reader, QuestChangePacket& message)
    {
        return reader.ReadShortString(message.questName) && !message.questName.empty() &&
               reader.ReadUnsigned8(message.questAction);
    }
}
