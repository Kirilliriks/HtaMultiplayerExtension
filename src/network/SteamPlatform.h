// SteamPlatform.h - Steam for the co-op, when the game runs under Steam.
//
// The game itself uses no Steam API, so the extension brings Valve's redistributable steam_api.dll
// (data\extensions\multiplayer-extension\libs) and starts it as the game Steam launched (Steam names
// it: SteamAppId). Started, it gives:
//  - Steam's networking (P2P connections to a Steam ID over Steam's relays: no port forwarding;
//    GnsTransport uses it next to its own IP connections). The interfaces are asked for by the
//    versions GameNetworkingSockets' headers declare, whichever steam_api.dll is shipped;
//  - the friends' "Join game": the rich presence "connect" names how to reach this game (a host's
//    Steam ID, or the IP address of the server it plays on); a friend's join comes back as a join
//    request while the game runs, or on the command line when Steam starts the game for it.
// Without Steam (not running, no steam_api.dll, the game not started by Steam) nothing of it
// works, and the co-op goes over IP alone. Game thread only.

#pragma once

#include <cstdint>
#include <filesystem>
#include <functional>
#include <optional>
#include <string>

class ISteamNetworkingSockets;
class ISteamNetworkingUtils;

class SteamPlatform
{
public:
    using LogFunction = std::function<void(const std::string& message)>;
    // A friend's join: the address its rich presence named (NetworkAddress::Parse's text).
    using JoinFunction = std::function<void(const std::string& address)>;

    // Loads libraryFile and starts Steam; false (logged) when it cannot. Not shut down at the end:
    // the extension's unload runs under the loader lock, and Steam ends with the process.
    bool Start(const std::filesystem::path& libraryFile, LogFunction log);
    bool IsStarted() const { return sockets != nullptr; }

    // Often (a tenth of a second): Steam's callbacks, a friend's join request among them.
    void Update();

    ISteamNetworkingSockets* GetSockets() const { return sockets; }
    ISteamNetworkingUtils* GetUtils() const { return utils; }
    std::uint64_t GetSteamId() const { return steamId; }

    void SetJoinHandler(JoinFunction handler) { joinHandler = std::move(handler); }
    // What a friend's "Join game" connects to (NetworkAddress::ToString's text); "": nothing.
    void SetJoinAddress(const std::string& address);

    // The address a "Join game" started this game with (Steam passes the rich presence's
    // connect text on the command line), once; nothing without one.
    static std::optional<std::string> TakeCommandLineJoin();

private:
    // the rich presence "connect" text: the command line Steam starts a joining friend's game with
    static constexpr const char* ConnectArgument = "+mp_connect";

    static std::optional<std::string> ParseConnect(const std::string& text);

    LogFunction log;
    JoinFunction joinHandler;
    ISteamNetworkingSockets* sockets = nullptr;
    ISteamNetworkingUtils* utils = nullptr;
    void* friends = nullptr;  // ISteamFriends (its flat functions)
    std::uint64_t steamId = 0;
    std::int32_t pipe = 0;    // HSteamPipe of the manual callback dispatch

    // steam_api.dll's flat functions (S_CALLTYPE: __cdecl)
    struct CallbackMessage
    {
        std::int32_t user;
        std::int32_t callback;
        std::uint8_t* parameter;
        std::int32_t parameterSize;
    };
    void(__cdecl* runFrame)(std::int32_t pipe) = nullptr;
    bool(__cdecl* nextCallback)(std::int32_t pipe, CallbackMessage* message) = nullptr;
    void(__cdecl* freeCallback)(std::int32_t pipe) = nullptr;
    bool(__cdecl* setRichPresence)(void* friends, const char* key, const char* value) = nullptr;
};
