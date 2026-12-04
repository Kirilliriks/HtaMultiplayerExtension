// AdminPackets.h
//
// The admins' commands, the host-role player's commands to the server, the server's stats.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "math/MathTypes.h"
#include "network/WorldVehicleSnapshot.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace NetworkProtocol
{
    // What the player with the host role has the host's game do (HostRoleCommand).
    enum class HostRoleCommandKind : std::uint8_t
    {
        Save = 1,         // the game saved as saveName (description, quick)
        Load = 2,         // the saved game saveName loaded
        NewGame = 3,      // a new game (the caravan was destroyed)
        CloseServer = 4,  // the server closed (the caravan was destroyed)
        StartAdventure = 5,  // the lobby ends: the held level runs, the waiting players get their trucks
    };
    constexpr std::size_t MaximumSaveNameLength = 32;
    constexpr std::size_t MaximumHostRoleKeyLength = 32;
    constexpr std::size_t MaximumSaveDescriptionLength = 200;
    // The most money the server counts for a player and an admin sets: below what 32 bits hold, and a number a
    // float holds exactly (SetMoney's amount is one).
    constexpr std::int32_t MaximumMoney = 2'000'000'000;

    // AdminCommand: what an admin does to a vehicle (a player's truck or a world vehicle, e.g. a
    // debug bot) or a player.
    enum class AdminAction : std::uint8_t
    {
        Teleport = 1,  // the target vehicle goes to position
        Repair = 2,    // the target vehicle gets its full health, its parts too
        SetMoney = 3,  // the target player (a Player target) has amount money
        // the host's debug bots (Debug builds; target: a bot, World)
        SpawnBot = 4,           // a new bot at position (no target)
        RemoveAllBots = 5,      // (no target)
        RemoveBot = 6,
        // 7 and 8 are unused: SetHealth and Teleport also serve a bot's health and teleport
        SetBotBehaviour = 9,    // it drives as behaviour
        SetHealth = 10,         // the target vehicle's health is amount (0: destroyed), not above its maximum
        SetFuel = 11,           // its fuel is amount, not above its maximum
        Refuel = 12,            // its fuel is its maximum
        RestockAmmo = 13,       // every gun's charge and pool are full
        SetSide = 14,           // its belong (side, relationship.xml) is belong
        // a dedicated server's window (Debug builds; no target): amount 1 shown (its frames, input,
        // the camera on a player's truck), 0 hidden again (headless)
        ServerView = 15,
        // a player's truck (target: the player's), done by the host with its puppet, the record of the
        // truck that the player's game follows
        ChangeTruck = 16,  // a new truck of prototypeName as the game makes one (its own parts, an empty trunk)
        SetPart = 17,      // prototypeName on slotName when the game lets it on (empty: the slot's part off)
        AddItems = 18,     // amount items of prototypeName into its trunk
        RemoveItems = 19,  // ... out of it
        // the host's infection zones (no target): each one's timer at its wait, so it sends its gang as soon as the
        // game lets it (a truck inside, its gang without vehicles, the hostile strength near the truck low)
        ResetInfectionZones = 20,
        // a player's truck (target: the player's) in every game while the session lasts and the player plays, kept
        // by the host (AdminTruckStates): amount 1 on, 0 off
        SetInvincible = 21,   // the host's game takes no damage of it, its AI neither sees it nor targets it
        SetNoCollision = 22,  // a ghost in every game: it passes through every other vehicle
        // the caravan and its players, the host's
        CaravanTeleport = 23,  // the caravan's other members next to the story teller's truck (no target)
        Kick = 24,             // the target player (a Player target) leaves the session; it may join again
        Ban = 25,              // ... and may not join again (the server's banned.toml)
    };

    // Every debug bot's team is named <DebugBotNamePrefix><number> and its vehicle after the team: a client tells
    // the server's bots among the world vehicles by the prefix.
    constexpr std::string_view DebugBotNamePrefix = "MultiplayerExtensionBot";

    // How a debug bot drives.
    enum class BotBehaviour : std::uint8_t
    {
        NoMove = 0,            // stands
        FollowNearPlayer = 1,  // drives to the nearest player's truck and stops next to it
        Circling = 2,          // drives in circles
        OriginalAI = 3,        // the game's own AI
    };

    // ServerStats: a playing client's ping to the host.
    struct PlayerPing
    {
        PlayerId playerId = UnassignedPlayerId;
        std::uint32_t milliseconds = 0;
        bool operator==(const PlayerPing&) const = default;
    };

    // AdminTruckStates (host -> client): the players whose trucks an admin made invincible (SetInvincible) and those
    // without collisions (SetNoCollision), at most MaximumCaravanMembers each. Sent when they change and to a client
    // that starts playing, numbered.
    struct AdminTruckStatesPacket
    {
        static constexpr MessageType Type = MessageType::AdminTruckStates;

        std::uint32_t sequence = 0;
        std::vector<PlayerId> invinciblePlayerIds;
        std::vector<PlayerId> noCollisionPlayerIds;

        bool operator==(const AdminTruckStatesPacket&) const = default;
    };

    struct AdminCommand
    {
        std::uint32_t number = 0;                     // per sender (the host: per client it sends to)
        PlayerId adminPlayerId = UnassignedPlayerId;  // who gave it
        AdminAction action = AdminAction::Repair;
        SharedVehicleReference target;                // the vehicle (SetMoney: the player's truck names the player)
        Vector3 position;                             // Teleport, SpawnBot
        float amount = 0.0f;                          // SetHealth: health; SetFuel: fuel; SetMoney: money
        std::int32_t belong = 0;                      // SetSide
        BotBehaviour behaviour = BotBehaviour::NoMove;  // SetBotBehaviour
        // ChangeTruck, SetPart, AddItems, RemoveItems: a prototype by its name (the builds number them apart)
        std::string prototypeName;
        std::string slotName;                         // SetPart

        // the player whose truck it names (UnassignedPlayerId: a world vehicle, or none)
        PlayerId GetTargetPlayerId() const
        {
            return target.kind == SharedVehicleReference::Kind::Player ? static_cast<PlayerId>(target.id)
                                                                       : UnassignedPlayerId;
        }

        // SetMoney's amount as money: 0 .. MaximumMoney (0 for an amount that is no number). A float beyond what
        // 32 bits hold has no defined value as an integer.
        std::int32_t GetMoney() const
        {
            return amount > 0.0f ? static_cast<std::int32_t>(std::min(amount, static_cast<float>(MaximumMoney))) : 0;
        }
    };

    // AdminCommand (both ways): an admin's command (AdminCommand: teleport a vehicle, repair it,
    // set its health, fuel, shells or team, set a player's money, the debug bots, a player's truck, its
    // parts and trunk): an admin client
    // sends it to the host, the host does it (it decides health, fuel and shells, and runs the
    // world vehicles) and / or sends it on to the clients it concerns (a truck's teleport and
    // money: its player's; a team: every game); numbered per sender
    struct AdminCommandPacket
    {
        static constexpr MessageType Type = MessageType::AdminCommand;

        AdminCommand adminCommand;
    };

    // HostRoleCommand (client -> host): (only the player with the host role) the game's save (its save
    // window's folder name, description and quick flag: the host's game saves it), the load of a
    // saved game (its folder name), a new game or the server closed (after the caravan was
    // destroyed), the caravan adventure's start (the lobby's end)
    struct HostRoleCommandPacket
    {
        static constexpr MessageType Type = MessageType::HostRoleCommand;

        HostRoleCommandKind hostRoleCommand = HostRoleCommandKind::Save;
        std::string saveName;                                 // Save / Load: the save's folder name
        std::string saveDescription;                          // Save: what the save list shows
        bool quickSave = false;                               // Save: the quick save
    };

    // ServerStats (host -> client): (only to an admin) the host's level ticks per second, every
    // second, unreliable
    struct ServerStatsPacket
    {
        static constexpr MessageType Type = MessageType::ServerStats;

        float ticksPerSecond = 0.0f;          // the host's level ticks per second
        bool serverViewExposed = false;       // this admin may show the server's window
        std::vector<PlayerPing> playerPings;  // each client's ping to the host
    };

    // Each packet's bytes, written and read the same way (AdminPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const AdminCommandPacket& message);
    bool Read(ByteReader& reader, AdminCommandPacket& message);
    void Write(ByteWriter& writer, const HostRoleCommandPacket& message);
    bool Read(ByteReader& reader, HostRoleCommandPacket& message);
    void Write(ByteWriter& writer, const ServerStatsPacket& message);
    bool Read(ByteReader& reader, ServerStatsPacket& message);
    void Write(ByteWriter& writer, const AdminTruckStatesPacket& message);
    bool Read(ByteReader& reader, AdminTruckStatesPacket& message);
}
