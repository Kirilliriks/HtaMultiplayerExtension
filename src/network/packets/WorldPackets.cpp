// WorldPackets.cpp
//
// The bytes of the WorldPackets.h messages: each packet's Write, then its Read.

#include "network/packets/WorldPackets.h"

#include "network/ByteStream.h"
#include "network/VehicleFields.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
    using namespace NetworkProtocol;

    void WritePhysicsMove(ByteWriter& writer, const PhysicsMove& move)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(move.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(move.serverObjectId));
        writer.WriteVector(move.position);
        writer.WriteQuaternion(move.rotation);
        writer.WriteVector(move.linearVelocity);
        writer.WriteVector(move.angularVelocity);
        writer.WriteUnsigned8(move.moving ? 1 : 0);
    }
}

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const WorldVehiclesPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.stateTime);
        const std::size_t count = std::min<std::size_t>(message.worldVehicles.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WriteWorldVehicle(writer, message.worldVehicles[index]);
        }
    }

    bool Read(ByteReader& reader, WorldVehiclesPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned32(message.stateTime) ||
            !reader.ReadUnsigned8(count))
        {
            return false;
        }
        message.worldVehicles.resize(count);
        for (std::size_t index = 0; index < message.worldVehicles.size(); ++index)
        {
            if (!ReadWorldVehicle(reader, message.worldVehicles[index]))
            {
                reader.Fail(std::format("world vehicle {} of {} (object {}){}{}", index + 1, count,
                                        message.worldVehicles[index].objectId, reader.GetFailure().empty() ? "" : ": ",
                                        reader.GetFailure()));
                return false;
            }
        }
        return true;
    }

    void Write(ByteWriter& writer, const WorldVehicleRemovedPacket& message)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.objectId));
    }

    bool Read(ByteReader& reader, WorldVehicleRemovedPacket& message)
    {
        return ReadInteger32(reader, message.objectId);
    }

    void Write(ByteWriter& writer, const PhysicsMovesPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.stateTime);
        const std::size_t count = std::min<std::size_t>(message.physicsMoves.size(), 0xFF);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            WritePhysicsMove(writer, message.physicsMoves[index]);
        }
    }

    bool Read(ByteReader& reader, PhysicsMovesPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned32(message.stateTime) ||
            !reader.ReadUnsigned8(count))
        {
            return false;
        }
        message.physicsMoves.resize(count);
        for (PhysicsMove& move : message.physicsMoves)
        {
            std::uint8_t kind = 0;
            if (!reader.ReadUnsigned8(kind) || kind > static_cast<std::uint8_t>(PhysicsMove::Kind::BossArm) ||
                !ReadInteger32(reader, move.serverObjectId) || !reader.ReadVector(move.position) ||
                !reader.ReadQuaternion(move.rotation) ||
                !reader.ReadVector(move.linearVelocity) || !reader.ReadVector(move.angularVelocity) ||
                !ReadBoolean(reader, move.moving))
            {
                return false;
            }
            move.kind = static_cast<PhysicsMove::Kind>(kind);
        }
        return true;
    }

    void Write(ByteWriter& writer, const WorldVehicleSpawnPacket& message)
    {
        WriteWorldVehicle(writer, message.vehicle);
        WriteAppearance(writer, message.appearance);
    }

    bool Read(ByteReader& reader, WorldVehicleSpawnPacket& message)
    {
        if (!ReadWorldVehicle(reader, message.vehicle))
        {
            reader.Fail(std::format("the world vehicle (object {}){}{}", message.vehicle.objectId,
                                    reader.GetFailure().empty() ? "" : ": ", reader.GetFailure()));
            return false;
        }
        return ReadAppearance(reader, message.appearance);
    }

    void Write(ByteWriter& writer, const WorldVehicleDestroyedPacket& message)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.objectId));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.damageSource.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.damageSource.id));
        writer.WriteUnsigned8(LimitDeathKind(message.deathKind));
    }

    bool Read(ByteReader& reader, WorldVehicleDestroyedPacket& message)
    {
        std::uint8_t sourceKind = 0;
        if (!ReadInteger32(reader, message.objectId) || !reader.ReadUnsigned8(sourceKind) ||
            !ReadInteger32(reader, message.damageSource.id) || !reader.ReadUnsigned8(message.deathKind))
        {
            return false;
        }
        if (sourceKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
            message.deathKind > NetworkProtocol::MaximumDeathKind)
        {
            reader.Fail(std::format("world vehicle {}: damage source kind {}, death kind {} (at most {})", message.objectId,
                                    sourceKind, message.deathKind, NetworkProtocol::MaximumDeathKind));
            return false;
        }
        message.damageSource.kind = static_cast<SharedVehicleReference::Kind>(sourceKind);
        return true;
    }

    void Write(ByteWriter& writer, const StaticAutoGunAimsPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        const std::size_t count = std::min(message.aims.size(), MaximumStaticAutoGunAims);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            writer.WriteShortString(message.aims[index].key, MaximumStaticAutoGunKeyLength);
            writer.WriteVector(message.aims[index].point);
        }
    }

    bool Read(ByteReader& reader, StaticAutoGunAimsPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !reader.ReadUnsigned8(count) || count > MaximumStaticAutoGunAims)
        {
            return false;
        }
        message.aims.resize(count);
        for (StaticAutoGunAim& aim : message.aims)
        {
            if (!reader.ReadShortString(aim.key) || aim.key.empty() || aim.key.size() > MaximumStaticAutoGunKeyLength ||
                !reader.ReadVector(aim.point))
            {
                return false;
            }
        }
        return true;
    }
}
