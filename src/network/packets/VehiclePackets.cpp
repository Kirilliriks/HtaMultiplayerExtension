// VehiclePackets.cpp
//
// The bytes of the VehiclePackets.h messages: each packet's Write, then its Read.

#include "network/packets/VehiclePackets.h"

#include "network/ByteStream.h"
#include "network/VehicleFields.h"

#include <algorithm>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace
{
    using namespace NetworkProtocol;

    // GunReloadRequest / GunReloadResult: every weapon has its bit in weapons
    static_assert(NetworkProtocol::MaximumWeapons < 32);
}

namespace NetworkProtocol
{
    void Write(ByteWriter& writer, const StatePacket& message)
    {
        const VehicleSnapshot& vehicle = message.vehicle;
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(message.sequence);
        WriteVehicle(writer, vehicle);
        writer.WriteFloat(std::max(message.healing, 0.0f));
        WriteCamera(writer, message.camera);
        writer.WriteUnsigned32(message.stateTime);
    }

    bool Read(ByteReader& reader, StatePacket& message)
    {
        // healing counts the health the truck gained: never below 0
        return reader.ReadUnsigned8(message.playerId) && reader.ReadUnsigned32(message.sequence) &&
               ReadVehicle(reader, message.vehicle) && reader.ReadFloat(message.healing) && message.healing >= 0.0f &&
               ReadCamera(reader, message.camera) && reader.ReadUnsigned32(message.stateTime);
    }

    void Write(ByteWriter& writer, const AppearancePacket& message)
    {
        writer.WriteUnsigned8(static_cast<std::uint8_t>(message.appearanceSubject));
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.objectId));
        WriteAppearance(writer, message.appearance);
    }

    bool Read(ByteReader& reader, AppearancePacket& message)
    {
        std::uint8_t subject = 0;
        if (!reader.ReadUnsigned8(subject) || subject > 1 || !reader.ReadUnsigned8(message.playerId) ||
            !ReadInteger32(reader, message.objectId) || !ReadAppearance(reader, message.appearance))
        {
            return false;
        }
        message.appearanceSubject = static_cast<AppearanceSubject>(subject);
        return true;
    }

    void Write(ByteWriter& writer, const PlayerHealthPacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(message.sequence);
        writer.WriteFloat(message.health);
        writer.WriteFloat(message.healing);
        writer.WriteFloat(message.fuel);
        WriteAmmunition(writer, message.weaponsAmmunition);
        writer.WriteUnsigned32(message.lastShot);
    }

    bool Read(ByteReader& reader, PlayerHealthPacket& message)
    {
        return reader.ReadUnsigned8(message.playerId) && reader.ReadUnsigned32(message.sequence) &&
               reader.ReadFloat(message.health) && reader.ReadFloat(message.healing) &&
               reader.ReadFloat(message.fuel) && ReadAmmunition(reader, message.weaponsAmmunition) &&
               reader.ReadUnsigned32(message.lastShot);
    }

    void Write(ByteWriter& writer, const SpawnPacket& message)
    {
        writer.WriteUnsigned8(message.playerId);
        writer.WriteUnsigned32(message.levelNumber);
        writer.WriteVector(message.position);
        writer.WriteQuaternion(message.rotation);
        WriteCamera(writer, message.camera);
        writer.WriteUnsigned32(message.life);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(message.money));
        writer.WriteShortString(message.townName, MaximumObjectNameLength);
        writer.WriteBlob(message.objectData, MaximumObjectDataBytes);
    }

    bool Read(ByteReader& reader, SpawnPacket& message)
    {
        return reader.ReadUnsigned8(message.playerId) && reader.ReadUnsigned32(message.levelNumber) &&
               reader.ReadVector(message.position) &&
               reader.ReadQuaternion(message.rotation) &&
               ReadCamera(reader, message.camera) && reader.ReadUnsigned32(message.life) &&
               ReadInteger32(reader, message.money) && reader.ReadShortString(message.townName) &&
               reader.ReadBlob(message.objectData, NetworkProtocol::MaximumObjectDataBytes);
    }

    void Write(ByteWriter& writer, const PlayerLivesPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned8(message.caravanDestroyed ? 1 : 0);
        const std::size_t count = std::min(message.destroyedPlayers.size(), MaximumDestroyedPlayers);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const DestroyedPlayer& destroyed = message.destroyedPlayers[index];
            writer.WriteUnsigned8(destroyed.playerId);
            writer.WriteUnsigned32(destroyed.life);
            writer.WriteUnsigned8(static_cast<std::uint8_t>(destroyed.damageSource.kind));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(destroyed.damageSource.id));
            writer.WriteUnsigned8(LimitDeathKind(destroyed.deathKind));
        }
    }

    bool Read(ByteReader& reader, PlayerLivesPacket& message)
    {
        std::uint8_t count = 0;
        if (!reader.ReadUnsigned32(message.sequence) || !ReadBoolean(reader, message.caravanDestroyed) ||
            !reader.ReadUnsigned8(count) || count > MaximumDestroyedPlayers)
        {
            return false;
        }
        message.destroyedPlayers.resize(count);
        for (DestroyedPlayer& destroyed : message.destroyedPlayers)
        {
            std::uint8_t damageSourceKind = 0;
            if (!reader.ReadUnsigned8(destroyed.playerId) || !reader.ReadUnsigned32(destroyed.life) ||
                !reader.ReadUnsigned8(damageSourceKind) ||
                damageSourceKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World) ||
                !ReadInteger32(reader, destroyed.damageSource.id) || !reader.ReadUnsigned8(destroyed.deathKind) ||
                destroyed.deathKind > MaximumDeathKind)
            {
                return false;
            }
            destroyed.damageSource.kind = static_cast<SharedVehicleReference::Kind>(damageSourceKind);
        }
        return true;
    }

    void Write(ByteWriter& writer, const GunReloadRequestPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.weapons);
    }

    bool Read(ByteReader& reader, GunReloadRequestPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && reader.ReadUnsigned32(message.weapons) &&
               message.weapons >> MaximumWeapons == 0 &&
               message.weapons != 0;
    }

    void Write(ByteWriter& writer, const GunReloadResultPacket& message)
    {
        writer.WriteUnsigned32(message.sequence);
        writer.WriteUnsigned32(message.weapons);
    }

    bool Read(ByteReader& reader, GunReloadResultPacket& message)
    {
        return reader.ReadUnsigned32(message.sequence) && reader.ReadUnsigned32(message.weapons) &&
               message.weapons >> MaximumWeapons == 0;
    }
}
