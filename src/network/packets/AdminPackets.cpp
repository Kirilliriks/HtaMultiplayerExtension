// AdminPackets.cpp
//
// The bytes of the AdminPackets.h messages: each packet's Write, then its Read.

#include "network/packets/AdminPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
    using namespace NetworkProtocol;

    void WritePlayerIdList(ByteWriter& writer, const std::vector<PlayerId>& playerIds)
    {
        const std::size_t count = std::min(playerIds.size(), MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(playerIds[index]);
        }
    }

    bool ReadPlayerIdList(ByteReader& reader, std::vector<PlayerId>& playerIds)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > MaximumCaravanMembers)
        {
            return false;
        }
        playerIds.resize(count);
        return std::ranges::all_of(playerIds, [&reader](PlayerId& playerId) { return reader.ReadUnsigned8(playerId); });
    }
}

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const AdminCommandPacket& message)
    {
        writer.WriteUnsigned32(message.adminCommand.number);
        writer.WriteUnsigned8(message.adminCommand.adminPlayerId);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.adminCommand.action));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.adminCommand.target.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.adminCommand.target.id));
        writer.WriteVector(message.adminCommand.position);
        writer.WriteFloat(message.adminCommand.amount);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.adminCommand.belong));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.adminCommand.behaviour));
        writer.WriteShortString(message.adminCommand.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        writer.WriteShortString(message.adminCommand.slotName, NetworkProtocol::MaximumSlotNameLength);
    }

    bool Read(ByteReader& reader, AdminCommandPacket& message)
    {
        std::uint8_t action;
        std::uint8_t targetKind;
        std::uint8_t behaviour;
        if (!(reader.ReadUnsigned32(message.adminCommand.number) &&
              reader.ReadUnsigned8(message.adminCommand.adminPlayerId) && reader.ReadUnsigned8(action) &&
              reader.ReadUnsigned8(targetKind) && ReadInteger32(reader, message.adminCommand.target.id) &&
              reader.ReadVector(message.adminCommand.position) && reader.ReadFloat(message.adminCommand.amount) &&
              ReadInteger32(reader, message.adminCommand.belong) && reader.ReadUnsigned8(behaviour) &&
              reader.ReadShortString(message.adminCommand.prototypeName) &&
              reader.ReadShortString(message.adminCommand.slotName)))
        {
            return false;
        }
        if (action < static_cast<std::uint8_t>(AdminAction::Teleport) ||
            action > static_cast<std::uint8_t>(AdminAction::Ban) || action == 7 || action == 8 ||
            targetKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
            behaviour > static_cast<std::uint8_t>(BotBehaviour::OriginalAI))
        {
            return false;
        }
        message.adminCommand.action = static_cast<AdminAction>(action);
        message.adminCommand.target.kind = static_cast<SharedVehicleReference::Kind>(targetKind);
        message.adminCommand.behaviour = static_cast<BotBehaviour>(behaviour);
        return true;
    }

    void Write(ByteWriter& writer, const HostRoleCommandPacket& message)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.hostRoleCommand));
        writer.WriteShortString(message.saveName, MaximumSaveNameLength);
        writer.WriteShortString(message.saveDescription, MaximumSaveDescriptionLength);
        writer.WriteUnsigned8(message.quickSave ? 1 : 0);
    }

    bool Read(ByteReader& reader, HostRoleCommandPacket& message)
    {
        std::uint8_t kind = 0;
        if (!reader.ReadUnsigned8(kind) || kind < static_cast<std::uint8_t>(HostRoleCommandKind::Save) ||
            kind > static_cast<std::uint8_t>(HostRoleCommandKind::StartAdventure) || !reader.ReadShortString(message.saveName) ||
            !reader.ReadShortString(message.saveDescription) || !ReadBoolean(reader, message.quickSave))
        {
            return false;
        }
        message.hostRoleCommand = static_cast<HostRoleCommandKind>(kind);
        return true;
    }

    void Write(ByteWriter& writer, const ServerStatsPacket& message)
    {
        writer.WriteFloat(message.ticksPerSecond);
        writer.WriteUnsigned8(message.serverViewExposed ? 1 : 0);
        const std::size_t count = std::min(message.playerPings.size(), NetworkProtocol::MaximumCaravanMembers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(message.playerPings[index].playerId);
            writer.WriteUnsigned32(message.playerPings[index].milliseconds);
        }
    }

    bool Read(ByteReader& reader, ServerStatsPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadFloat(message.ticksPerSecond) || !ReadBoolean(reader, message.serverViewExposed) ||
            !reader.ReadUnsigned8(count) || count > NetworkProtocol::MaximumCaravanMembers)
        {
            return false;
        }
        message.playerPings.resize(count);
        for (NetworkProtocol::PlayerPing& ping : message.playerPings)
        {
            if (!reader.ReadUnsigned8(ping.playerId) || !reader.ReadUnsigned32(ping.milliseconds))
            {
                return false;
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const AdminTruckStatesPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        WritePlayerIdList(writer, message.invinciblePlayerIds);
        WritePlayerIdList(writer, message.noCollisionPlayerIds);
    }

    bool Read(ByteReader& reader, AdminTruckStatesPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && ReadPlayerIdList(reader, message.invinciblePlayerIds) &&
               ReadPlayerIdList(reader, message.noCollisionPlayerIds);
    }
}
