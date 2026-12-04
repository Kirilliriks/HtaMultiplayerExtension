// VehicleFields.h
//
// The fields of a vehicle that several messages carry (State, Spawn, PlayerHealth, Appearance, WorldVehicles,
// WorldVehicleSpawn): its snapshot, ammunition, camera, the world vehicle around a snapshot and the appearance.

#pragma once

#include "network/ByteStream.h"
#include "network/CameraAngles.h"
#include "network/VehicleAppearance.h"
#include "network/VehicleSnapshot.h"
#include "network/WorldVehicleSnapshot.h"

#include <algorithm>
#include <cstdint>
#include <vector>

namespace NetworkProtocol
{
    // A death kind as a message carries it (WorldVehicles, WorldVehicleDestroyed, PlayerLives): the engine's field is
    // an int32 that only a hit sets, and a value beyond MaximumDeathKind (no damage type the game names?) goes as
    // MaximumDeathKind, the game's unknown damage type, which the readers take.
    inline std::uint8_t LimitDeathKind(std::uint8_t deathKind) { return std::min(deathKind, MaximumDeathKind); }

    void WriteAmmunition(ByteWriter& writer, const std::vector<WeaponAmmunition>& weaponsAmmunition);
    bool ReadAmmunition(ByteReader& reader, std::vector<WeaponAmmunition>& weaponsAmmunition);
    void WriteVehicle(ByteWriter& writer, const VehicleSnapshot& vehicle);
    bool ReadVehicle(ByteReader& reader, VehicleSnapshot& vehicle);
    void WriteCamera(ByteWriter& writer, const CameraAngles& camera);
    bool ReadCamera(ByteReader& reader, CameraAngles& camera);
    void WriteWorldVehicle(ByteWriter& writer, const WorldVehicleSnapshot& worldVehicle);
    bool ReadWorldVehicle(ByteReader& reader, WorldVehicleSnapshot& worldVehicle);
    void WriteAppearance(ByteWriter& writer, const VehicleAppearance& appearance);
    bool ReadAppearance(ByteReader& reader, VehicleAppearance& appearance);
}
