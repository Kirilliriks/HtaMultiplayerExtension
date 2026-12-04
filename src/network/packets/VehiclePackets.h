// VehiclePackets.h
//
// The players' trucks: Spawn, State, PlayerHealth, Appearance, PlayerLives and the guns'
// reloads.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/CameraAngles.h"
#include "network/VehicleAppearance.h"
#include "network/VehicleSnapshot.h"
#include "network/WorldVehicleSnapshot.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    enum class AppearanceSubject : std::uint8_t
    {
        Player = 0,  // playerId
        World = 1,   // objectId (the host's)
    };

    // PlayerLives: a player whose truck is destroyed.
    struct DestroyedPlayer
    {
        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t life = 0;                // which of the player's trucks (Spawn's life)
        SharedVehicleReference damageSource;   // what destroyed it, as the clients know it
        std::uint8_t deathKind = 1;            // EngineVehicle::DeathKind of the host's puppet

        bool operator==(const DestroyedPlayer&) const = default;
    };

    // Spawn (host -> client): where the client's truck goes and which truck it is: the truck
    // serialized (its parts, guns, trunk, health, fuel, shells), placed next to the story teller or
    // where the player's truck was when they left or the game was saved (CoopSave), with the camera
    // the player had then, the truck's life (the how-manieth truck of that player) and the player's
    // money as the host keeps it (-1: not known). The client keeps it until its truck is there;
    // also for a respawn
    struct SpawnPacket
    {
        static constexpr MessageType Type = MessageType::Spawn;

        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t levelNumber = 0;           // the host's level load it is for
        Vector3 position;
        Quaternion rotation;
        CameraAngles camera;                     // the camera the player had there (co-op save)
        std::uint32_t life = 0;                  // which of the player's trucks it is (the host counts them)
        std::string townName;                    // inside this town from the start (empty: outside)
        std::int32_t money = -1;                 // the player's money as the host keeps it (-1: not known)
        // the truck serialized (ObjectXmlCodec of EngineObject::SaveXml's text); a client refuses a
        // Spawn without it
        std::vector<std::uint8_t> objectData;
    };

    // State (both ways): (unreliable) one player's truck; clients send their own, the host sends
    // its own and relays every client's to all other clients. A client's also counts the health its
    // truck gained in its game (repairs), for the host to add, and has its camera (the aim)
    struct StatePacket
    {
        static constexpr MessageType Type = MessageType::State;

        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t sequence = 0;
        VehicleSnapshot vehicle;
        float healing = 0.0f;                    // all the health the truck gained in its game since it was spawned (repairs)
        CameraAngles camera;                     // a client's: its camera (the aim)
        std::uint32_t stateTime = 0;             // the sender's clock when it read them (ms)
    };

    // PlayerHealth (host -> client): that client's truck's health, fuel and shells: the host
    // decides them (its puppet there takes the hits, burns the fuel, fires the shells); sent when
    // they change, numbered; the client follows it
    struct PlayerHealthPacket
    {
        static constexpr MessageType Type = MessageType::PlayerHealth;

        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t sequence = 0;
        float health = 0.0f;
        float healing = 0.0f;                             // how much of the client's healing the host has added to the truck's health
        float fuel = 0.0f;
        std::vector<WeaponAmmunition> weaponsAmmunition;
        std::uint32_t lastShot = 0;  // the latest of the client's shots (Shot::number) the shells have
    };

    // Appearance (host -> client): a player's truck or a world vehicle: skin and part in every slot
    // (guns, cabin, ...); sent when it changes and to a client whose truck spawns
    struct AppearancePacket
    {
        static constexpr MessageType Type = MessageType::Appearance;

        AppearanceSubject appearanceSubject = AppearanceSubject::Player;
        PlayerId playerId = UnassignedPlayerId;                           // Player
        std::int32_t objectId = -1;                                       // World: the host's object id
        VehicleAppearance appearance;
    };

    // PlayerLives (host -> client): the players whose truck is destroyed (the host decides it: its
    // puppet died, or the client's truck died in its own game), each with that truck's life, what
    // destroyed it and how its death ends it (the host's puppet's death kind), and whether all of
    // them are (the caravan is destroyed); sent when it changes and to a client that starts
    // playing, numbered
    struct PlayerLivesPacket
    {
        static constexpr MessageType Type = MessageType::PlayerLives;

        std::uint32_t sequence = 0;
        bool caravanDestroyed = false;                  // every player's truck is destroyed
        std::vector<DestroyedPlayer> destroyedPlayers;
    };

    // GunReloadRequest (client -> host): the guns of the client's truck its player reloaded
    // (weapons: bit i is weapon i, WrappedVehicle::GetWeapons' order): they recharge in its game at
    // once; the host reloads the same guns of the client's puppet (the host decides). Numbered, one
    // at a time in order, each after the one before's answer
    struct GunReloadRequestPacket
    {
        static constexpr MessageType Type = MessageType::GunReloadRequest;

        std::uint32_t sequence = 0;
        std::uint32_t weapons = 0;   // the guns reloaded (bit i: weapon i, below MaximumWeapons)
    };

    // GunReloadResult (host -> client): the guns of that request the puppet could not reload
    // (weapons: a full charge, no shells left in its pool, no such gun): the client stops their
    // recharging
    struct GunReloadResultPacket
    {
        static constexpr MessageType Type = MessageType::GunReloadResult;

        std::uint32_t sequence = 0;
        std::uint32_t weapons = 0;   // the guns refused (bit i: weapon i)
    };

    // Each packet's bytes, written and read the same way (VehiclePackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const StatePacket& message);
    bool Read(ByteReader& reader, StatePacket& message);
    void Write(ByteWriter& writer, const AppearancePacket& message);
    bool Read(ByteReader& reader, AppearancePacket& message);
    void Write(ByteWriter& writer, const PlayerHealthPacket& message);
    bool Read(ByteReader& reader, PlayerHealthPacket& message);
    void Write(ByteWriter& writer, const SpawnPacket& message);
    bool Read(ByteReader& reader, SpawnPacket& message);
    void Write(ByteWriter& writer, const PlayerLivesPacket& message);
    bool Read(ByteReader& reader, PlayerLivesPacket& message);
    void Write(ByteWriter& writer, const GunReloadRequestPacket& message);
    bool Read(ByteReader& reader, GunReloadRequestPacket& message);
    void Write(ByteWriter& writer, const GunReloadResultPacket& message);
    bool Read(ByteReader& reader, GunReloadResultPacket& message);
}
