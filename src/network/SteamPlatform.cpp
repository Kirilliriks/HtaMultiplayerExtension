// SteamPlatform.cpp

#include "network/SteamPlatform.h"
#include "tools/PathText.h"

#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

#include <winsock2.h>
#include <windows.h>

#include <cstring>
#include <format>

namespace
{
    // GameRichPresenceJoinRequested_t (k_iSteamFriendsCallbacks + 37): a friend's "Join game"
    constexpr std::int32_t JoinRequestedCallback = 337;
#pragma pack(push, 8)
    struct JoinRequested
    {
        std::uint64_t friendSteamId;
        char connect[256];
    };
#pragma pack(pop)

    template <typename Function>
    bool Find(HMODULE library, const char* name, Function& function)
    {
        function = reinterpret_cast<Function>(GetProcAddress(library, name));
        return function != nullptr;
    }
}

bool SteamPlatform::Start(const std::filesystem::path& libraryFile, LogFunction newLog)
{
    log = std::move(newLog);
    HMODULE library = LoadLibraryExW(libraryFile.c_str(), nullptr, LOAD_WITH_ALTERED_SEARCH_PATH);
    if (library == nullptr)
    {
        log(std::format("Steam: not available ({} not loaded, error {})", PathText(libraryFile), GetLastError()));
        return false;
    }
    int(__cdecl* initFlat)(char* errorMessage) = nullptr;
    bool(__cdecl* init)() = nullptr;
    void(__cdecl* manualDispatchInit)() = nullptr;
    std::int32_t(__cdecl* getUser)() = nullptr;
    std::int32_t(__cdecl* getPipe)() = nullptr;
    void*(__cdecl* findInterface)(std::int32_t user, const char* version) = nullptr;
    if (!(Find(library, "SteamAPI_InitFlat", initFlat) || Find(library, "SteamAPI_Init", init)) ||
        !Find(library, "SteamAPI_ManualDispatch_Init", manualDispatchInit) ||
        !Find(library, "SteamAPI_GetHSteamUser", getUser) || !Find(library, "SteamAPI_GetHSteamPipe", getPipe) ||
        !Find(library, "SteamInternal_FindOrCreateUserInterface", findInterface) ||
        !Find(library, "SteamAPI_ManualDispatch_RunFrame", runFrame) ||
        !Find(library, "SteamAPI_ManualDispatch_GetNextCallback", nextCallback) ||
        !Find(library, "SteamAPI_ManualDispatch_FreeLastCallback", freeCallback) ||
        !Find(library, "SteamAPI_ISteamFriends_SetRichPresence", setRichPresence))
    {
        log("Steam: not available (" + PathText(libraryFile) + " lacks a function: an older steam_api.dll)");
        return false;
    }
    char initError[1024]{};
    if (initFlat != nullptr ? initFlat(initError) != 0 : !init())
    {
        log(std::string("Steam: not available (not running, or the game was not started by Steam) ") + initError);
        return false;
    }
    manualDispatchInit();
    pipe = getPipe();
    const std::int32_t user = getUser();
    sockets = static_cast<ISteamNetworkingSockets*>(findInterface(user, STEAMNETWORKINGSOCKETS_INTERFACE_VERSION));
    utils = static_cast<ISteamNetworkingUtils*>(findInterface(user, STEAMNETWORKINGUTILS_INTERFACE_VERSION));
    // the version the shipped steam_api.dll's flat functions are built for (its SteamAPI_SteamFriends_v018)
    friends = findInterface(user, "SteamFriends018");
    if (sockets == nullptr || utils == nullptr)
    {
        sockets = nullptr;
        log("Steam: started, but without its networking " STEAMNETWORKINGSOCKETS_INTERFACE_VERSION);
        return false;
    }
    // P2P needs the relays' ping data and the player's certificate: both are fetched in the background
    utils->InitRelayNetworkAccess();
    sockets->InitAuthentication();
    SteamNetworkingIdentity identity;
    if (sockets->GetIdentity(&identity))
    {
        steamId = identity.GetSteamID64();
    }
    // two games reach each other only as the same Steam app
    char appId[32]{};
    GetEnvironmentVariableA("SteamAppId", appId, sizeof(appId));
    log(std::format("Steam: started, Steam ID {}, app '{}'{}", steamId, appId, friends != nullptr ? "" : " (no friends' Join game)"));
    return true;
}

void SteamPlatform::Update()
{
    if (!IsStarted())
    {
        return;
    }
    runFrame(pipe);
    CallbackMessage message{};
    while (nextCallback(pipe, &message))
    {
        if (message.callback == JoinRequestedCallback && message.parameterSize >= static_cast<std::int32_t>(sizeof(JoinRequested)))
        {
            JoinRequested request{};
            std::memcpy(&request, message.parameter, sizeof(request));
            request.connect[sizeof(request.connect) - 1] = '\0';
            const std::optional<std::string> address = ParseConnect(request.connect);
            log(std::format("Steam: a join through friend {}: '{}'", request.friendSteamId, request.connect));
            if (address && joinHandler)
            {
                joinHandler(*address);
            }
        }
        freeCallback(pipe);
    }
}

void SteamPlatform::SetJoinAddress(const std::string& address)
{
    if (friends == nullptr)
    {
        return;
    }
    const std::string connect = address.empty() ? std::string() : std::string(ConnectArgument) + " " + address;
    setRichPresence(friends, "connect", connect.empty() ? nullptr : connect.c_str());
}

std::optional<std::string> SteamPlatform::TakeCommandLineJoin()
{
    static bool taken = false;
    if (taken)
    {
        return std::nullopt;
    }
    taken = true;
    return ParseConnect(GetCommandLineA());
}

// "... +mp_connect <address> ...": the address (up to the next space)
std::optional<std::string> SteamPlatform::ParseConnect(const std::string& text)
{
    const std::size_t argument = text.find(ConnectArgument);
    if (argument == std::string::npos)
    {
        return std::nullopt;
    }
    const std::size_t start = text.find_first_not_of(' ', argument + std::strlen(ConnectArgument));
    if (start == std::string::npos)
    {
        return std::nullopt;
    }
    const std::size_t end = text.find_first_of(" \"", start);
    return text.substr(start, end == std::string::npos ? std::string::npos : end - start);
}
