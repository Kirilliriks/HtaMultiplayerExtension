// WorldPackets.h
//
// The host's world vehicles and the moves of its chests and debris.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/PhysicsMove.h"
#include "network/StaticAutoGunState.h"
#include "network/VehicleAppearance.h"
#include "network/WorldVehicleSnapshot.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // WorldVehicles (host -> client): (unreliable) the state of world vehicles (all vehicles that
    // are not players' trucks) with their name, side and team; the host owns them, the clients only
    // show them. Several messages per tick.
    struct WorldVehiclesPacket
    {
        static constexpr MessageType Type = MessageType::WorldVehicles;

        std::uint32_t sequence = 0;
        std::uint32_t stateTime = 0;                      // the host's clock when it read them (ms)
        std::vector<WorldVehicleSnapshot> worldVehicles;
    };

    // WorldVehicleSpawn (host -> client): a world vehicle is in the host's world (it appeared there; to a client that
    // comes into the level, every one the host has): its state as WorldVehicles gives it and its appearance; the client
    // makes its copy only from this (reliable, as a player's truck's Spawn), the WorldVehicles states then move it, an
    // Appearance changes its look
    struct WorldVehicleSpawnPacket
    {
        static constexpr MessageType Type = MessageType::WorldVehicleSpawn;

        WorldVehicleSnapshot vehicle;
        VehicleAppearance appearance;
    };

    // WorldVehicleRemoved (host -> client): a world vehicle is gone in the host's game
    struct WorldVehicleRemovedPacket
    {
        static constexpr MessageType Type = MessageType::WorldVehicleRemoved;

        std::int32_t objectId = -1;  // the host's
    };

    // WorldVehicleDestroyed (host -> client): a world vehicle died in the host's game, what
    // destroyed it and how its death ends it (reliable: its snapshots may be lost)
    struct WorldVehicleDestroyedPacket
    {
        static constexpr MessageType Type = MessageType::WorldVehicleDestroyed;

        std::int32_t objectId = -1;           // the host's
        SharedVehicleReference damageSource;  // what destroyed it
        std::uint8_t deathKind = 0;           // EngineVehicle::DeathKind
    };

    // StaticAutoGunAims (host -> client): (unreliable) the aims of the host's turrets that aimed in
    // one update of its game (each also fires), at most MaximumStaticAutoGunAims a message; numbered
    // (sequence: the update's, the same in all its messages), never sent again
    struct StaticAutoGunAimsPacket
    {
        static constexpr MessageType Type = MessageType::StaticAutoGunAims;

        std::uint32_t sequence = 0;
        std::vector<StaticAutoGunAim> aims;
    };

    // PhysicsMoves (host -> client): (unreliable) the moves of the host's loot chests and vehicles'
    // debris (PhysicsMove: their body's place and velocities) in one update of its game: sent after
    // every update in which one moved and once more when it came to rest (at once, only on
    // a real change); numbered (sequence), never sent again - the rest is also a SceneEvent (chest
    // change, debris rest)
    struct PhysicsMovesPacket
    {
        static constexpr MessageType Type = MessageType::PhysicsMoves;

        std::uint32_t sequence = 0;
        std::uint32_t stateTime = 0;  // the host's time of that update (ms), as WorldVehicles' stateTime
        std::vector<PhysicsMove> physicsMoves;
    };

    // Each packet's bytes, written and read the same way (WorldPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const WorldVehiclesPacket& message);
    bool Read(ByteReader& reader, WorldVehiclesPacket& message);
    void Write(ByteWriter& writer, const WorldVehicleRemovedPacket& message);
    bool Read(ByteReader& reader, WorldVehicleRemovedPacket& message);
    void Write(ByteWriter& writer, const PhysicsMovesPacket& message);
    bool Read(ByteReader& reader, PhysicsMovesPacket& message);
    void Write(ByteWriter& writer, const WorldVehicleSpawnPacket& message);
    bool Read(ByteReader& reader, WorldVehicleSpawnPacket& message);
    void Write(ByteWriter& writer, const WorldVehicleDestroyedPacket& message);
    bool Read(ByteReader& reader, WorldVehicleDestroyedPacket& message);
    void Write(ByteWriter& writer, const StaticAutoGunAimsPacket& message);
    bool Read(ByteReader& reader, StaticAutoGunAimsPacket& message);
}
