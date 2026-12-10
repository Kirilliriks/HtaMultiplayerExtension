// VehicleFields.cpp

#include "network/VehicleFields.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <format>
#include <span>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    void WriteAmmunition(ByteWriter& writer, const std::vector<WeaponAmmunition>& weaponsAmmunition)
    {
        const std::size_t weaponCount = std::min(weaponsAmmunition.size(), NetworkProtocol::MaximumWeapons);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(weaponCount));
        for (std::size_t index = 0; index < weaponCount; ++index)
        {
            writer.WriteUnsigned32(static_cast<std::uint32_t>(weaponsAmmunition[index].shellsInCharge));
            writer.WriteUnsigned32(static_cast<std::uint32_t>(weaponsAmmunition[index].shellsInPool));
            writer.WriteUnsigned8(weaponsAmmunition[index].recharging ? 1 : 0);
            if (weaponsAmmunition[index].recharging)
            {
                writer.WriteFloat(weaponsAmmunition[index].rechargedSeconds);
            }
        }
    }

    bool ReadAmmunition(ByteReader& reader, std::vector<WeaponAmmunition>& weaponsAmmunition)
    {
        std::uint8_t weaponCount = 0;
        if (!reader.ReadUnsigned8(weaponCount))
        {
            return false;
        }
        if (weaponCount > NetworkProtocol::MaximumWeapons)
        {
            reader.Fail(std::format("{} weapons' ammunition, at most {}", weaponCount, NetworkProtocol::MaximumWeapons));
            return false;
        }
        weaponsAmmunition.resize(weaponCount);
        for (WeaponAmmunition& ammunition : weaponsAmmunition)
        {
            std::uint8_t recharging = 0;
            if (!ReadInteger32(reader, ammunition.shellsInCharge) || !ReadInteger32(reader, ammunition.shellsInPool) ||
                !reader.ReadUnsigned8(recharging))
            {
                return false;
            }
            ammunition.recharging = recharging != 0;
            if (ammunition.recharging && !reader.ReadFloat(ammunition.rechargedSeconds))
            {
                return false;
            }
        }
        return true;
    }

    void WriteVehicle(ByteWriter& writer, const VehicleSnapshot& vehicle)
    {
        writer.WriteVector(vehicle.position);
        writer.WriteQuaternion(vehicle.rotation);
        writer.WriteVector(vehicle.linearVelocity);
        writer.WriteVector(vehicle.angularVelocity);
        writer.WriteFloat(vehicle.health);
        writer.WriteFloat(vehicle.fuel);
        writer.WriteFloat(vehicle.throttle);
        writer.WriteFloat(vehicle.steer);
        writer.WriteFloat(vehicle.brake);
        writer.WriteVector(vehicle.aimPoint);
        writer.WriteUnsigned8(vehicle.hasAimPoint ? 1 : 0);
        writer.WriteUnsigned16(vehicle.firingWeapons);
        writer.WriteUnsigned8(vehicle.headlights ? 1 : 0);
        writer.WriteUnsigned8(vehicle.horn ? 1 : 0);
        writer.WriteShortString(vehicle.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        WriteAmmunition(writer, vehicle.weaponsAmmunition);
    }

    bool ReadVehicle(ByteReader& reader, VehicleSnapshot& vehicle)
    {
        if (!(reader.ReadVector(vehicle.position) && reader.ReadQuaternion(vehicle.rotation) && reader.ReadVector(vehicle.linearVelocity) &&
              reader.ReadVector(vehicle.angularVelocity) && reader.ReadFloat(vehicle.health) &&
              reader.ReadFloat(vehicle.fuel) && reader.ReadFloat(vehicle.throttle) &&
              reader.ReadFloat(vehicle.steer) && reader.ReadFloat(vehicle.brake) &&
              reader.ReadVector(vehicle.aimPoint) && ReadBoolean(reader, vehicle.hasAimPoint) &&
              reader.ReadUnsigned16(vehicle.firingWeapons) && ReadBoolean(reader, vehicle.headlights) &&
              ReadBoolean(reader, vehicle.horn) && reader.ReadShortString(vehicle.prototypeName)))
        {
            return false;
        }
        // the puppet is driven by them: within the game's own ranges
        vehicle.throttle = std::clamp(vehicle.throttle, -1.0f, 1.0f);
        vehicle.steer = std::clamp(vehicle.steer, -1.0f, 1.0f);
        vehicle.brake = std::clamp(vehicle.brake, 0.0f, 1.0f);
        return ReadAmmunition(reader, vehicle.weaponsAmmunition);
    }

    void WriteCamera(ByteWriter& writer, const CameraAngles& camera)
    {
        writer.WriteUnsigned8(camera.known ? 1 : 0);
        writer.WriteFloat(camera.yaw);
        writer.WriteFloat(camera.pitch);
    }

    bool ReadCamera(ByteReader& reader, CameraAngles& camera)
    {
        return ReadBoolean(reader, camera.known) && reader.ReadFloat(camera.yaw) && reader.ReadFloat(camera.pitch);
    }

    void WriteWorldVehicle(ByteWriter& writer, const WorldVehicleSnapshot& worldVehicle)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(worldVehicle.objectId));
        writer.WriteShortString(worldVehicle.objectName, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(worldVehicle.belong));
        writer.WriteShortString(worldVehicle.team.name, NetworkProtocol::MaximumObjectNameLength);
        writer.WriteShortString(worldVehicle.team.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
        writer.WriteUnsigned32(static_cast<std::uint32_t>(worldVehicle.team.objectId));
        writer.WriteUnsigned8(static_cast<std::uint8_t>(worldVehicle.lastDamageSource.kind));
        writer.WriteUnsigned32(static_cast<std::uint32_t>(worldVehicle.lastDamageSource.id));
        writer.WriteUnsigned8(LimitDeathKind(worldVehicle.deathKind));
        WriteVehicle(writer, worldVehicle.vehicle);
    }

    bool ReadWorldVehicle(ByteReader& reader, WorldVehicleSnapshot& worldVehicle)
    {
        std::uint8_t damageSourceKind = 0;
        if (!ReadInteger32(reader, worldVehicle.objectId) || !reader.ReadShortString(worldVehicle.objectName) ||
            !ReadInteger32(reader, worldVehicle.belong) || !reader.ReadShortString(worldVehicle.team.name) ||
            !reader.ReadShortString(worldVehicle.team.prototypeName) || !ReadInteger32(reader, worldVehicle.team.objectId) ||
            !reader.ReadUnsigned8(damageSourceKind) ||
            !ReadInteger32(reader, worldVehicle.lastDamageSource.id) || !reader.ReadUnsigned8(worldVehicle.deathKind))
        {
            return false;
        }
        if (damageSourceKind > static_cast<std::uint8_t>(SharedVehicleReference::Kind::World))
        {
            reader.Fail(std::format("damage source kind {}", damageSourceKind));
            return false;
        }
        if (worldVehicle.deathKind > NetworkProtocol::MaximumDeathKind)
        {
            reader.Fail(std::format("death kind {}, at most {}", worldVehicle.deathKind, NetworkProtocol::MaximumDeathKind));
            return false;
        }
        worldVehicle.lastDamageSource.kind = static_cast<SharedVehicleReference::Kind>(damageSourceKind);
        return ReadVehicle(reader, worldVehicle.vehicle);
    }

    void WriteAppearance(ByteWriter& writer, const VehicleAppearance& appearance)
    {
        writer.WriteUnsigned32(static_cast<std::uint32_t>(appearance.skin));
        const std::size_t count = std::min<std::size_t>(appearance.parts.size(), NetworkProtocol::MaximumAppearanceParts);
        writer.WriteUnsigned8(static_cast<std::uint8_t>(count));
        for (std::size_t index = 0; index < count; ++index)
        {
            const VehicleAppearance::Part& part = appearance.parts[index];
            writer.WriteShortString(part.slotName, NetworkProtocol::MaximumObjectNameLength);
            writer.WriteShortString(part.prototypeName, NetworkProtocol::MaximumPrototypeNameLength);
            writer.WriteBlob(part.serialized, NetworkProtocol::MaximumSerializedPartBytes);
        }
    }

    bool ReadAppearance(ByteReader& reader, VehicleAppearance& appearance)
    {
        std::uint8_t count = 0;
        if (!ReadInteger32(reader, appearance.skin) || !reader.ReadUnsigned8(count) ||
            count > NetworkProtocol::MaximumAppearanceParts)
        {
            return false;
        }
        appearance.parts.resize(count);
        for (VehicleAppearance::Part& part : appearance.parts)
        {
            if (!reader.ReadShortString(part.slotName) || !reader.ReadShortString(part.prototypeName) ||
                !reader.ReadBlob(part.serialized, NetworkProtocol::MaximumSerializedPartBytes))
            {
                return false;
            }
        }
        return true;
    }
}
