// ShotPackets.h
//
// A client's guns' shots - its ray guns' (BulletLaunchers: machine guns, cannons) and its launchers'
// whose shell flies (rockets, plasma, mortars, mines) - and the host's answer to them (ShotsManager):
// the host fires each shot from the client's puppet as the client's game fired it, a ray's hits as the
// client saw its targets, and tells the client what the rays' targets' health is then.

#pragma once

#include "math/MathTypes.h"
#include "network/WorldVehicleSnapshot.h"
#include "network/packets/PacketBase.h"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace NetworkProtocol
{
    constexpr std::size_t MaximumShotsPerPacket = 128;
    constexpr std::size_t MaximumShotTargets = 32;

    // One shot of a client's truck's gun, as its game fired it.
    struct Shot
    {
        std::uint32_t number = 0;    // the client's count of its shots (rising)
        std::uint8_t weapon = 0;     // the gun's index in the truck's guns (EngineVehicle::GetGuns: gadgets and a
                                     // CompoundGun's members too)
        Vector3 muzzle;              // where the shot left
        Vector3 direction;           // the ray's direction, with the client's spread (the host's game adds none); the shell's
        std::uint32_t viewTime = 0;  // the host's clock (ms) of the world the client showed then
        SharedVehicleReference target;  // a rocket's target, which it steers toward (none: it flies straight)
    };

    // Shots (client -> host, reliable): its truck's guns' shots since the last
    struct ShotsPacket
    {
        static constexpr MessageType Type = MessageType::Shots;

        std::vector<Shot> shots;
    };

    struct ShotTargetHealth
    {
        SharedVehicleReference vehicle;
        float health = 0.0f;
    };

    // ShotResults (host -> client, reliable): its shots up to lastShot are counted; what the
    // vehicles they could hit have left (the host's clock serverTime, ms)
    struct ShotResultsPacket
    {
        static constexpr MessageType Type = MessageType::ShotResults;

        std::uint32_t lastShot = 0;
        std::uint32_t serverTime = 0;
        std::vector<ShotTargetHealth> targets;
    };

    // Each packet's bytes, written and read the same way (ShotPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const ShotsPacket& message);
    bool Read(ByteReader& reader, ShotsPacket& message);
    void Write(ByteWriter& writer, const ShotResultsPacket& message);
    bool Read(ByteReader& reader, ShotResultsPacket& message);
}
