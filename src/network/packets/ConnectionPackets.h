// ConnectionPackets.h
//
// Connecting to the host and loading its level: a client's Hello, the host's Welcome,
// LevelChange and Join, and a player's Leave.
// Each packet is one message: its fields are all that message carries (NetworkProtocol.h: the
// framing, Encode / Decode).

#pragma once

#include "network/packets/PacketBase.h"
#include "network/packets/ChatPackets.h"

#include <cstdint>
#include <string>
#include <vector>

namespace NetworkProtocol
{
    // Who may skip a cutscene that a story walker's members watch together (the host's [coop]
    // cinematic-skip): only the host's player, or the members by a vote (VoteThreshold Half / All).
    enum class CinematicSkipMode : std::uint8_t
    {
        HostRoleOnly = 0,
        VotingHalf = 1,
        VotingAll = 2,
    };

    // Hello (client -> host): the client's state: its player name, the level it has loaded, whether
    // it is ready there and whether it wants a new truck (respawn: its truck was destroyed); sent
    // first on a connection and when one of them changes. The first message on a new connection
    // makes the host register that client.
    // Why the host does not take a client (JoinRefused).
    enum class JoinRefusal : std::uint8_t
    {
        NicknameTaken = 0,  // another player plays with its nickname
        Kicked = 1,         // an admin or the caravan's vote removed it (it may join again)
        Banned = 2,         // the server's banned.toml has its name or Steam ID
        Full = 3,           // the server has max-players players already, the host-role player among them
    };

    // JoinRefused (host -> client): the host does not take this client, for reason. The connection closes right
    // after it.
    struct JoinRefusedPacket
    {
        static constexpr MessageType Type = MessageType::JoinRefused;

        JoinRefusal reason = JoinRefusal::NicknameTaken;
    };

    // PrototypeNames (host -> client): the names of the host's prototypes in id order, in parts, right
    // after the Welcome: every prototype id on the network is the host's, and the client's list may
    // differ (PrototypeRedirectionMap).
    struct PrototypeNamesPacket
    {
        static constexpr MessageType Type = MessageType::PrototypeNames;

        std::uint32_t firstId = 0;  // the id of the first name
        bool complete = false;      // the last part
        std::vector<std::string> names;
    };

    struct HelloPacket
    {
        static constexpr MessageType Type = MessageType::Hello;

        std::string playerName;
        std::string levelName;          // the level it has loaded
        std::uint32_t levelNumber = 0;  // that level's load (LevelChange's levelNumber)
        bool ready = false;             // its level is loaded, it waits for Spawn
        bool respawn = false;           // its truck was destroyed, it wants a new one
        std::string hostRoleKey;        // the key its server was started with (Host Cooperative)
        std::string characterModel;     // its profile's character: a model id (empty: none)
        std::uint8_t characterSkin = 0;  // ... its texture set
        std::uint16_t characterCfg = 0;  // ... and its body parts
    };

    // Welcome (host -> client): (once, when the host registers it) the player id the host assigned
    // to this client, the host's level (name and number: the how-manieth level the host loaded),
    // whether this player is an admin (the host's all-player-admins, or its host role), whether it
    // has the host role (the first player to connect: it leads and starts the game; when it leaves,
    // the server closes), who may skip a shared cutscene (the host's cinematic-skip) and the voice
    // chat (the host's voice-chat-mode: the channels its players may talk on, and
    // local-voice-distance)
    struct WelcomePacket
    {
        static constexpr MessageType Type = MessageType::Welcome;

        PlayerId playerId = UnassignedPlayerId;                         // the id the host assigned to this client
        std::string levelName;
        std::uint32_t levelNumber = 0;
        bool admin = false;                                             // this player may give admin commands
        bool hostRole = false;                                          // this player has the host role
        CinematicSkipMode cinematicSkip = CinematicSkipMode::HostRoleOnly;  // who may skip a shared cutscene
        VoiceChatMode voiceChatMode = VoiceChatMode::Disabled;          // the host's voice chat
        float localVoiceDistance = 0.0f;                                // metres a local voice reaches
        bool syncInspector = false;                                     // the server's sync-inspector is Enabled
    };

    // Leave (both ways): a player left (client quitting, or its connection ended)
    struct LeavePacket
    {
        static constexpr MessageType Type = MessageType::Leave;

        PlayerId playerId = UnassignedPlayerId;
    };

    // LevelChange (host -> client): the level the host plays (empty: none, the main menu). Sent
    // when the host loads one; the client waits for Join before loading it
    struct LevelChangePacket
    {
        static constexpr MessageType Type = MessageType::LevelChange;

        std::string levelName;          // empty: none, the main menu
        std::uint32_t levelNumber = 0;  // counts the host's level loads (a reload of the same level is a new one)
    };

    // Join (host -> client): the client may join now: it loads the host's level (name and number)
    // fresh. Sent when the host can take the player in (UserJoinQueue)
    struct JoinPacket
    {
        static constexpr MessageType Type = MessageType::Join;

        std::string levelName;
        std::uint32_t levelNumber = 0;
        // the host holds this level (a dedicated server's lobby): the client waits in its lobby from
        // the level's first frame, before the host's SpawnWaits say so
        bool levelHeld = false;
    };

    // Each packet's bytes, written and read the same way (ConnectionPackets.cpp; Encode and Decode use them).
    void Write(ByteWriter& writer, const HelloPacket& message);
    bool Read(ByteReader& reader, HelloPacket& message);
    void Write(ByteWriter& writer, const WelcomePacket& message);
    bool Read(ByteReader& reader, WelcomePacket& message);
    void Write(ByteWriter& writer, const LeavePacket& message);
    bool Read(ByteReader& reader, LeavePacket& message);
    void Write(ByteWriter& writer, const LevelChangePacket& message);
    bool Read(ByteReader& reader, LevelChangePacket& message);
    void Write(ByteWriter& writer, const JoinPacket& message);
    bool Read(ByteReader& reader, JoinPacket& message);
    void Write(ByteWriter& writer, const JoinRefusedPacket& message);
    void Write(ByteWriter& writer, const PrototypeNamesPacket& message);
    bool Read(ByteReader& reader, PrototypeNamesPacket& message);
    bool Read(ByteReader& reader, JoinRefusedPacket& message);
}
