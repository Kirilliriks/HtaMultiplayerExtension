// MultiplayerExtensionConfiguration.h
//
// The settings file data\extensions\multiplayer-extension\multiplayer-extension.toml in the game
// folder (TOML, read with toml++). Every key is optional (a missing key takes its default). The
// default file, every key with its default value and its meaning, is src/game_files/
// multiplayer-extension.toml (coop-mode.toml the dedicated server's): the deploy and the package
// put it into a game that has none. The sections: [multiplayer-mode] mode, extra-skins, caravan-color; [coop] port,
// max-players, player-name, all-player-admins, cinematic-skip, cinematic-other-trucks, gate-blocking,
// town-gate-mode, voice-chat-mode, local-voice-distance, voice-speaker-icon, shared-nav-point, map-visibility-sharing; [test] puppet-drive, puppet-guns, world-vehicles and,
// in MULTIPLAYER_EXTENSION_DEBUG builds, frame-rate-limit and auto-connect ("" = none).
//
// A game plays alone until the player chooses in the main menu's "Multiplayer" server list: Host
// Cooperative (a new game or Load) makes it the host, listening on the port; Connect makes it a
// client of that server. The main menu's own New Game and Load Game play alone again.
//
// A game started as a dedicated server (hta.exe -mode=coop) also reads coop-mode.toml next to it
// (LoadCoopMode; a missing file or key takes the co-op's default): its [server] keys, every one listed with its
// default and meaning in src/game_files/coop-mode.toml.
// The command line names the mode and, set by the game that starts the server, a new game's
// difficulty (-difficulty=<level>); everything else is in that mode's file.

#pragma once

#include "network/NetworkAddress.h"
#include "network/packets/ChatPackets.h"
#include "network/packets/ConnectionPackets.h"

#include <cstdint>
#include <filesystem>
#include <optional>
#include <string>

struct MultiplayerExtensionConfiguration
{
    enum class Mode
    {
        Coop,
        Server,
    };

    static constexpr std::uint16_t DefaultPort = 27015;

    // the protocol's: the server sends it as it is
    using CinematicSkip = NetworkProtocol::CinematicSkipMode;

    enum class CinematicOtherTrucks
    {
        Hide,
        Keep,
    };

    enum class GateBlocking
    {
        Ghost,    // a truck entering, inside or leaving a town passes through every other vehicle
        Allowed,  // as the original game: a truck may stand in a town's gate
    };

    enum class ExploredMap
    {
        Off,       // each player's game keeps its own, as it explores it (lost when it joins a load)
        Caravan,   // what any member explores is shown on every member's map, kept in the host's save
        Personal,  // each player's own, kept by the host per player in the co-op save
    };

    enum class TownGateMode
    {
        Queued,         // one truck at a time through a town's gate, the others wait in line
        NoRestriction,  // any number at once; two the same way start PassageSpacingSeconds apart
    };

    // the protocol's (to the own caravan's members, to every player near the own truck, both): the server sends it
    using VoiceChatMode = NetworkProtocol::VoiceChatMode;

    enum class PuppetDriveMode
    {
        Engine,
        Velocity,
    };

    Mode mode = Mode::Coop;
    // extra-skins (every mode): the workshops' skins above those every build's skin window offers
    // (0 .. 7; the Community Remaster's 16) may be bought (WrappedVehicle::CanBuySkin)
    bool extraSkins = true;
    // prototype-redirection (every mode, this game): when the host's build numbers its prototypes
    // otherwise, the prototype ids in the messages are translated by name (PrototypeRedirectionMap)
    bool prototypeRedirection = true;
    // caravan-color (every mode, this game): the other members' trucks on the HUD (radar, level map,
    // the target's contour and name) in this colour, 0xFFRRGGBB; 0: as the game draws them
    std::uint32_t caravanColor = 0xFF40E0D0;
    std::uint16_t port = DefaultPort;
    int maximumPlayers = 4;
    std::string playerName = "Player";
    bool allPlayersAdmins = false;     // all-player-admins (host): every player is an admin
    CinematicSkip cinematicSkip = CinematicSkip::VotingHalf;  // cinematic-skip (host): who skips a shared cutscene
    // cinematic-other-trucks (host): the trucks of the players not in a shared cutscene
    CinematicOtherTrucks cinematicOtherTrucks = CinematicOtherTrucks::Hide;
    // gate-blocking (host): a player's truck standing in the way of one driving through a town's gate
    GateBlocking gateBlocking = GateBlocking::Ghost;
    TownGateMode townGateMode = TownGateMode::Queued;  // town-gate-mode (host): the passages through a gate
    VoiceChatMode voiceChatMode = VoiceChatMode::CaravanAndLocal;  // voice-chat-mode (host)
    int localVoiceDistance = 100;      // local-voice-distance (host): metres a local voice reaches
    bool voiceSpeakerIcon = true;      // voice-speaker-icon: a speaker above a talking player's truck
    // shared-nav-point (host; [server] of coop-mode.toml): a player's own nav point on the level map
    // is its caravan's (NavPointsManager); off in a free game ("server")
    bool sharedNavPoint = true;
    // map-visibility-sharing (host; [server] of coop-mode.toml): the level map's explored squares (its fog of
    // war) - the caravan's, each player's own (ExploredMapManager), or not kept; each player's own in
    // a free game ("server")
    ExploredMap exploredMap = ExploredMap::Caravan;
    PuppetDriveMode puppetDriveMode = PuppetDriveMode::Velocity;
    bool puppetGunsEnabled = true;
    bool worldVehiclesEnabled = true;  // world-vehicles: the host's world vehicles shown on the clients
    bool detailedLogs = false;         // detailed-logs: extra diagnosis lines in the log, Release builds too
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    int frameRateLimit = 0;            // frame-rate-limit: frames per second at most, 0 = no limit
    std::optional<NetworkAddress> autoConnect;  // auto-connect: the host to connect to at start
#endif
    // A dedicated server (hta.exe -mode=coop): it hosts at once and starts its game by itself.
    bool dedicatedServer = false;
    std::string serverSave;  // [server] save: the current profile's saved game to load, empty: a new game
    int serverDifficulty = -1;  // -difficulty=<level>: a new game's level index, -1: the profile's own
    std::string hostRoleKey;    // -host-key=<key>: only the player with it gets the host role (empty: nobody)
    std::string serverProfile;  // -profile=<hex of the name>: the profile the server plays in (empty: config.cfg's)
    bool syncInspector = false;  // [server] sync-inspector: "Enabled" makes the SyncInspector
    // [server] location-travel: how more than one player moves to another location: all within
    // location-travel-radius (metres from the exit's edge) and then a vote, or a vote wherever they are;
    // location-travel-voting-mode: how many must agree. The same in an open world server (mode "server").
    enum class LocationTravel
    {
        VotingTogetherAtGate,
        VotingWherever,
    };
    enum class LocationTravelVoting
    {
        VotingHalf,
        VotingAll,
    };
    LocationTravel locationTravel = LocationTravel::VotingTogetherAtGate;
    int locationTravelRadius = 100;
    LocationTravelVoting locationTravelVoting = LocationTravelVoting::VotingAll;
    bool serverViewExposed = false;  // [server] server-view-expose: the host-role player may show its window
    // [server] afk-minutes: a player is AFK after this long without a key or the mouse; afk-protection:
    // an AFK player's truck is a ghost and immortal; afk-kick-minutes: an AFK player is removed from the
    // server after this much more (0: never). The co-op's defaults; an open world server's (mode
    // "server"): no protection, removed after 15 minutes.
    int afkMinutes = 15;
    bool afkProtection = true;
    int afkKickMinutes = 0;
    // [server] the co-op server's autosaves (GameMode::Autosave), each switched on or off: autosave-timed, after
    // autosave-minutes since its last save; autosave-location-exit, before the caravan leaves a location;
    // autosave-player-leave, when a player quits (the host-role player too, before the server closes);
    // autosave-player-lost, the emergency one, when a player's connection is lost (a network's failure, a crash);
    // max-autosaves of each kind kept, the oldest deleted
    bool autosaveTimed = true;
    int autosaveMinutes = 30;
    bool autosaveLocationExit = true;
    bool autosavePlayerLeave = true;
    bool autosavePlayerLost = true;
    int maxAutosaves = 5;
    // [server] debris-removal: when the host removes a killed vehicle's wreck and the pieces that flew from it (a
    // client removes its copies only then): WhenNotVisible - once the game's own time for them is up and no
    // player's truck is within debris-keep-distance metres (what a player could see); Timed - once the game's own time is up (a dedicated
    // server draws nothing, so the game's "not while it is on the screen" never holds one). The co-op's default is the
    // first; an open world server's (mode "server") the second, where many players in one place would keep them
    // for ever.
    enum class DebrisRemoval
    {
        WhenNotVisible,
        Timed,
    };
    DebrisRemoval debrisRemoval = DebrisRemoval::WhenNotVisible;
    int debrisKeepDistance = 200;

    // Reads the file (a missing file: every key its default); on failure returns false, configuration
    // unchanged, and describes the problem in errorMessage.
    static bool Load(const std::filesystem::path& filePath, MultiplayerExtensionConfiguration& configuration,
                     std::string& errorMessage);
    // A dedicated server's coop-mode.toml, the same way: a co-op dedicated server, its [server] keys (the co-op's
    // defaults where the file has none) in place of what multiplayer-extension.toml set.
    static bool LoadCoopMode(const std::filesystem::path& filePath, MultiplayerExtensionConfiguration& configuration,
                             std::string& errorMessage);

    std::string Describe() const;
};
