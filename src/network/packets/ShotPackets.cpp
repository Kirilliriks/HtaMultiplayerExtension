// ShotPackets.cpp
//
// The bytes of the ShotPackets.h messages: each packet's Write, then its Read.

#include "network/packets/ShotPackets.h"

#include "network/ByteStream.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const ShotsPacket& message)
    {
        const std::size_t count = std::min(message.shots.size(), MaximumShotsPerPacket);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const Shot& shot = message.shots[index];
            writer.WriteUnsigned32(shot.number);
            writer.WriteUnsigned8(shot.weapon);
            writer.WriteVector(shot.muzzle);
            writer.WriteVector(shot.direction);
            writer.WriteUnsigned32(shot.viewTime);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(shot.target.kind));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(shot.target.id));
        }
    }

    bool Read(ByteReader& reader, ShotsPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned8(count) || count > MaximumShotsPerPacket)
        {
            return false;
        }
        message.shots.resize(count);
        for (Shot& shot : message.shots)
        {
            std::uint8_t targetKind = 0;
            std::uint32_t targetId = 0;
            if (!reader.ReadUnsigned32(shot.number) || !reader.ReadUnsigned8(shot.weapon) || !reader.ReadVector(shot.muzzle) ||
                !reader.ReadVector(shot.direction) || !reader.ReadUnsigned32(shot.viewTime) ||
                !reader.ReadUnsigned8(targetKind) || targetKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !reader.ReadUnsigned32(targetId))
            {
                return false;
            }
            shot.target.kind = static_cast<SharedVehicleReference::Kind>(targetKind);
            shot.target.id = static_cast<std::int32_t>(targetId);
        }
        return true;
    }

    void Write(ByteWriter& writer, const ShotResultsPacket& message)
    {
        writer.WriteUnsigned32(message.lastShot);
        writer.WriteUnsigned32(message.serverTime);
        const std::size_t count = std::min(message.targets.size(), MaximumShotTargets);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteUnsigned8(static_cast<std::uint8_t>(message.targets[index].vehicle.kind));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(message.targets[index].vehicle.id));
            writer.WriteFloat(message.targets[index].health);
        }
    }

    bool Read(ByteReader& reader, ShotResultsPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.lastShot) || !reader.ReadUnsigned32(message.serverTime) ||
            !reader.ReadUnsigned8(count) || count > MaximumShotTargets)
        {
            return false;
        }
        message.targets.resize(count);
        for (ShotTargetHealth& target : message.targets)
        {
            std::uint8_t kind = 0;
            std::uint32_t id = 0;
            if (!reader.ReadUnsigned8(kind) || kind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !reader.ReadUnsigned32(id) || !reader.ReadFloat(target.health))
            {
                return false;
            }
            target.vehicle.kind = static_cast<SharedVehicleReference::Kind>(kind);
            target.vehicle.id = static_cast<std::int32_t>(id);
        }
        return true;
    }
}
