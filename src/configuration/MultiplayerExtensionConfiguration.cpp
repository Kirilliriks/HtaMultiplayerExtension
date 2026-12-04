// MultiplayerExtensionConfiguration.cpp

#include "configuration/MultiplayerExtensionConfiguration.h"

#include "configuration/PathText.h"

#include <toml++/toml.hpp>

#include <format>
#include <initializer_list>
#include <utility>
#include <optional>
#include <string_view>
#include <system_error>

namespace
{
    // The file's settings: none (root empty) when it is missing, every key then takes its default
    // (the deploy and the package put the default file, src/game_files, into a game that has none).
    // False: it cannot be read (errorMessage).
    bool ParseFile(const std::filesystem::path& filePath, toml::table& root, std::string& errorMessage)
    {
        std::error_code accessError;
        if (!std::filesystem::exists(filePath, accessError))
        {
            if (accessError)
            {
                errorMessage = std::format("{}: {}", PathText(filePath), accessError.message());
                return false;
            }
            root = toml::table{};
            return true;
        }
        toml::parse_result parsed = toml::parse_file(filePath.u8string());
        if (!parsed)
        {
            const toml::parse_error& error = parsed.error();
            errorMessage = std::format("{} line {}: {}", PathText(filePath), error.source().begin.line, error.description());
            return false;
        }
        root = std::move(parsed.table());
        return true;
    }

    // A text setting: the value, nothing if the key is missing, or an error if it is not text.
    bool ReadText(const toml::table& table, std::string_view key, std::optional<std::string>& value,
                  std::string& errorMessage)
    {
        const toml::node* node = table.get(key);
        if (node == nullptr)
        {
            value.reset();
            return true;
        }
        const std::optional<std::string> text = node->value<std::string>();
        if (!text)
        {
            errorMessage = std::format("'{}' must be text in quotes", key);
            return false;
        }
        value = text;
        return true;
    }

    bool ReadFlag(const toml::table& table, std::string_view key, bool& value, std::string& errorMessage)
    {
        if (const toml::node* node = table.get(key))
        {
            const std::optional<bool> flag = node->value<bool>();
            if (!flag)
            {
                errorMessage = std::format("{} must be true or false", key);
                return false;
            }
            value = *flag;
        }
        return true;
    }

    bool ReadInteger(const toml::table& table, std::string_view key, std::int64_t minimum, std::int64_t maximum,
                     std::optional<std::int64_t>& value, std::string& errorMessage)
    {
        value.reset();
        if (const toml::node* node = table.get(key))
        {
            const std::optional<std::int64_t> number = node->value<std::int64_t>();
            if (!number || *number < minimum || *number > maximum)
            {
                errorMessage = std::format("{} must be a number {}..{}", key, minimum, maximum);
                return false;
            }
            value = number;
        }
        return true;
    }

    // A setting of a fixed list of words: the value of its word; a missing key keeps the value.
    template <class Value>
    bool ReadChoice(const toml::table& table, std::string_view key,
                    std::initializer_list<std::pair<std::string_view, Value>> choices, Value& value,
                    std::string& errorMessage)
    {
        std::optional<std::string> text;
        if (!ReadText(table, key, text, errorMessage))
        {
            return false;
        }
        if (!text)
        {
            return true;
        }
        std::string words;
        for (const auto& [word, choice] : choices)
        {
            if (*text == word)
            {
                value = choice;
                return true;
            }
            words += std::format("{}\"{}\"", words.empty() ? "" : " or ", word);
        }
        errorMessage = std::format("{} must be {}, not \"{}\"", key, words, *text);
        return false;
    }

    // location-travel, its voting mode and radius of a section; a missing key keeps the value.
    bool ReadLocationTravel(const toml::table& table, MultiplayerExtensionConfiguration& configuration, std::string& errorMessage)
    {
        using Configuration = MultiplayerExtensionConfiguration;
        std::optional<std::int64_t> radius;
        if (!ReadChoice<Configuration::LocationTravel>(table, "location-travel",
                                                       {{"Voting-Together-At-Gate", Configuration::LocationTravel::VotingTogetherAtGate},
                                                        {"Voting-Wherever", Configuration::LocationTravel::VotingWherever}},
                                                       configuration.locationTravel, errorMessage) ||
            !ReadChoice<Configuration::LocationTravelVoting>(table, "location-travel-voting-mode",
                                                             {{"voting_half", Configuration::LocationTravelVoting::VotingHalf},
                                                              {"voting_all", Configuration::LocationTravelVoting::VotingAll}},
                                                             configuration.locationTravelVoting, errorMessage) ||
            !ReadInteger(table, "location-travel-radius", 1, 10000, radius, errorMessage))
        {
            return false;
        }
        if (radius)
        {
            configuration.locationTravelRadius = static_cast<int>(*radius);
        }
        return true;
    }

    // sync-inspector: off unless the key says so
    bool ReadSyncInspector(const toml::table& table, bool& enabled, std::string& errorMessage)
    {
        enabled = false;
        return ReadChoice<bool>(table, "sync-inspector", {{"Disabled", false}, {"Enabled", true}}, enabled, errorMessage);
    }

    bool ReadExploredMap(const toml::table& table, MultiplayerExtensionConfiguration::ExploredMap& value,
                         std::string& errorMessage)
    {
        using ExploredMap = MultiplayerExtensionConfiguration::ExploredMap;
        return ReadChoice<ExploredMap>(table, "map-visibility-sharing",
                                       {{"caravan", ExploredMap::Caravan}, {"personal", ExploredMap::Personal}, {"off", ExploredMap::Off}},
                                       value, errorMessage);
    }

    // voice-chat-mode and local-voice-distance of a section; a missing key keeps the value.
    bool ReadVoiceChat(const toml::table& table, MultiplayerExtensionConfiguration& configuration,
                       std::string& errorMessage)
    {
        using VoiceChatMode = MultiplayerExtensionConfiguration::VoiceChatMode;
        std::optional<std::int64_t> distance;
        if (!ReadChoice<VoiceChatMode>(table, "voice-chat-mode",
                                       {{"disabled", VoiceChatMode::Disabled},
                                        {"caravan_only", VoiceChatMode::CaravanOnly},
                                        {"local_only", VoiceChatMode::LocalOnly},
                                        {"caravan_and_local", VoiceChatMode::CaravanAndLocal}},
                                       configuration.voiceChatMode, errorMessage) ||
            !ReadInteger(table, "local-voice-distance", 1, 10000, distance, errorMessage))
        {
            return false;
        }
        configuration.localVoiceDistance = static_cast<int>(distance.value_or(configuration.localVoiceDistance));
        return true;
    }

    // A section, or an empty table when the file has none.
    const toml::table& Section(const toml::table& root, std::string_view name)
    {
        static const toml::table Empty;
        const toml::table* section = root[name].as_table();
        return section != nullptr ? *section : Empty;
    }
}

bool MultiplayerExtensionConfiguration::Load(const std::filesystem::path& filePath, MultiplayerExtensionConfiguration& configuration,
                             std::string& errorMessage)
{
    const std::string fileName = PathText(filePath);
    toml::table root;
    if (!ParseFile(filePath, root, errorMessage))
    {
        return false;
    }

    MultiplayerExtensionConfiguration loaded;
    std::string settingError;
    const auto fail = [&]() {
        errorMessage = fileName + ": " + settingError;
        return false;
    };

    const toml::table& modeSection = Section(root, "multiplayer-mode");
    if (!ReadChoice<Mode>(modeSection, "mode", {{"coop", Mode::Coop}, {"server", Mode::Server}}, loaded.mode, settingError))
    {
        return fail();
    }
    if (loaded.mode == Mode::Server)
    {
        loaded.afkProtection = false;  // an open world's AFK players are on their own ...
        loaded.sharedNavPoint = false;  // ... and so are its players' nav points
        loaded.exploredMap = ExploredMap::Personal;  // ... and their maps
        loaded.afkKickMinutes = 15;    // ... and leave after a while
        loaded.debrisRemoval = DebrisRemoval::Timed;  // many players in one place would keep the debris
    }
    if (!ReadFlag(modeSection, "extra-skins", loaded.extraSkins, settingError))
    {
        return fail();
    }
    if (!ReadFlag(modeSection, "prototype-redirection", loaded.prototypeRedirection, settingError))
    {
        return fail();
    }
    std::optional<std::string> caravanColor;
    if (!ReadText(modeSection, "caravan-color", caravanColor, settingError))
    {
        return fail();
    }
    if (caravanColor)
    {
        const bool hex = caravanColor->size() == 6 && caravanColor->find_first_not_of("0123456789abcdefABCDEF") == std::string::npos;
        if (!caravanColor->empty() && !hex)
        {
            settingError = std::format("[multiplayer-mode] caravan-color must be \"RRGGBB\" (hex) or \"\", not \"{}\"",
                                       *caravanColor);
            return fail();
        }
        loaded.caravanColor = hex ? 0xFF000000u | static_cast<std::uint32_t>(std::stoul(*caravanColor, nullptr, 16)) : 0;
    }

    const toml::table& coop = Section(root, "coop");
    std::optional<std::int64_t> number;
    if (!ReadInteger(coop, "port", 1, 65535, number, settingError))
    {
        return fail();
    }
    loaded.port = static_cast<std::uint16_t>(number.value_or(DefaultPort));
    std::optional<std::string> playerName;
    if (!ReadText(coop, "player-name", playerName, settingError))
    {
        return fail();
    }
    if (!ReadFlag(coop, "all-player-admins", loaded.allPlayersAdmins, settingError))
    {
        return fail();
    }
    if (!ReadChoice<CinematicSkip>(coop, "cinematic-skip",
                                   {{"host_only", CinematicSkip::HostRoleOnly},
                                    {"voting_half", CinematicSkip::VotingHalf},
                                    {"voting_all", CinematicSkip::VotingAll}},
                                   loaded.cinematicSkip, settingError) ||
        !ReadChoice<CinematicOtherTrucks>(coop, "cinematic-other-trucks",
                                          {{"hide", CinematicOtherTrucks::Hide}, {"keep", CinematicOtherTrucks::Keep}},
                                          loaded.cinematicOtherTrucks, settingError) ||
        !ReadChoice<GateBlocking>(coop, "gate-blocking", {{"ghost", GateBlocking::Ghost}, {"allowed", GateBlocking::Allowed}},
                                  loaded.gateBlocking, settingError) ||
        !ReadChoice<TownGateMode>(coop, "town-gate-mode",
                                  {{"queued", TownGateMode::Queued}, {"no-restriction", TownGateMode::NoRestriction}},
                                  loaded.townGateMode, settingError))
    {
        return fail();
    }
    // (the host's settings - players, voice, the nav point, the map - are the dedicated server's: LoadCoopMode)
    if (!ReadFlag(coop, "voice-speaker-icon", loaded.voiceSpeakerIcon, settingError))
    {
        return fail();
    }
    if (playerName && !playerName->empty())
    {
        constexpr std::size_t MaximumNameLength = 31;
        loaded.playerName = playerName->substr(0, MaximumNameLength);
    }

    const toml::table& test = Section(root, "test");
    if (!ReadChoice<PuppetDriveMode>(test, "puppet-drive",
                                     {{"velocity", PuppetDriveMode::Velocity}, {"engine", PuppetDriveMode::Engine}},
                                     loaded.puppetDriveMode, settingError))
    {
        return fail();
    }
    if (!ReadFlag(test, "puppet-guns", loaded.puppetGunsEnabled, settingError) ||
        !ReadFlag(test, "world-vehicles", loaded.worldVehiclesEnabled, settingError) ||
        !ReadFlag(test, "detailed-logs", loaded.detailedLogs, settingError))
    {
        return fail();
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    loaded.detailedLogs = true;  // a test deploy is always a Debug build: its logs are for comparing games
    if (!ReadInteger(test, "frame-rate-limit", 0, 1000, number, settingError))
    {
        return fail();
    }
    loaded.frameRateLimit = static_cast<int>(number.value_or(0));
    std::optional<std::string> autoConnect;
    if (!ReadText(test, "auto-connect", autoConnect, settingError))
    {
        return fail();
    }
    if (autoConnect && !autoConnect->empty())
    {
        loaded.autoConnect = NetworkAddress::Parse(*autoConnect, DefaultPort);
        if (!loaded.autoConnect)
        {
            settingError = std::format("auto-connect must be an IPv4 address like \"127.0.0.1:27015\", not \"{}\"",
                                       *autoConnect);
            return fail();
        }
    }
#endif
    // Unknown keys are ignored so the file can hold notes for later settings.

    configuration = loaded;
    return true;
}

bool MultiplayerExtensionConfiguration::LoadCoopMode(const std::filesystem::path& filePath,
                                                     MultiplayerExtensionConfiguration& configuration,
                                                     std::string& errorMessage)
{
    toml::table root;
    if (!ParseFile(filePath, root, errorMessage))
    {
        return false;
    }
    const toml::table& section = Section(root, "server");
    std::optional<std::int64_t> port;
    std::optional<std::int64_t> maximumPlayers;
    std::optional<std::string> save;
    std::optional<std::int64_t> afkMinutes;
    std::optional<std::int64_t> afkKickMinutes;
    std::optional<std::int64_t> autosaveMinutes;
    std::optional<std::int64_t> maxAutosaves;
    std::optional<std::int64_t> debrisKeepDistance;
    std::string settingError;
    // the server's own: the co-op's defaults where coop-mode.toml has none, not multiplayer-extension.toml's values
    // (nor the open world's defaults its mode = "server" takes)
    MultiplayerExtensionConfiguration server;
    if (!ReadInteger(section, "port", 1, 65535, port, settingError) ||
        !ReadInteger(section, "max-players", 2, 16, maximumPlayers, settingError) ||
        !ReadText(section, "save", save, settingError) || !ReadVoiceChat(section, server, settingError) ||
        !ReadFlag(section, "server-view-expose", server.serverViewExposed, settingError) ||
        !ReadInteger(section, "afk-minutes", 1, 1440, afkMinutes, settingError) ||
        !ReadFlag(section, "afk-protection", server.afkProtection, settingError) ||
        !ReadInteger(section, "afk-kick-minutes", 0, 1440, afkKickMinutes, settingError) ||
        !ReadFlag(section, "autosave-timed", server.autosaveTimed, settingError) ||
        !ReadInteger(section, "autosave-minutes", 1, 1440, autosaveMinutes, settingError) ||
        !ReadFlag(section, "autosave-location-exit", server.autosaveLocationExit, settingError) ||
        !ReadFlag(section, "autosave-player-leave", server.autosavePlayerLeave, settingError) ||
        !ReadFlag(section, "autosave-player-lost", server.autosavePlayerLost, settingError) ||
        !ReadInteger(section, "max-autosaves", 1, 1000, maxAutosaves, settingError) ||
        !ReadChoice<DebrisRemoval>(section, "debris-removal",
                                   {{"when-not-visible", DebrisRemoval::WhenNotVisible}, {"timed", DebrisRemoval::Timed}},
                                   server.debrisRemoval, settingError) ||
        !ReadInteger(section, "debris-keep-distance", 1, 10000, debrisKeepDistance, settingError) ||
        !ReadFlag(section, "shared-nav-point", server.sharedNavPoint, settingError) ||
        !ReadExploredMap(section, server.exploredMap, settingError) ||
        !ReadSyncInspector(section, server.syncInspector, settingError) ||
        !ReadLocationTravel(section, server, settingError))
    {
        errorMessage = PathText(filePath) + ": " + settingError;
        return false;
    }
    // a folder name of the profile's saves, never a path out of them
    if (save && (save->find_first_of("/\\:") != std::string::npos || *save == "." || *save == ".."))
    {
        errorMessage = std::format("{}: save must be a folder name of the profile's saves, not \"{}\"", PathText(filePath), *save);
        return false;
    }
    configuration.mode = Mode::Coop;
    configuration.dedicatedServer = true;
    configuration.port = static_cast<std::uint16_t>(port.value_or(DefaultPort));
    configuration.maximumPlayers = static_cast<int>(maximumPlayers.value_or(server.maximumPlayers));
    configuration.serverSave = save.value_or("");
    configuration.voiceChatMode = server.voiceChatMode;
    configuration.localVoiceDistance = server.localVoiceDistance;
    configuration.serverViewExposed = server.serverViewExposed;
    configuration.afkMinutes = static_cast<int>(afkMinutes.value_or(server.afkMinutes));
    configuration.afkProtection = server.afkProtection;
    configuration.afkKickMinutes = static_cast<int>(afkKickMinutes.value_or(server.afkKickMinutes));
    configuration.autosaveTimed = server.autosaveTimed;
    configuration.autosaveMinutes = static_cast<int>(autosaveMinutes.value_or(server.autosaveMinutes));
    configuration.autosaveLocationExit = server.autosaveLocationExit;
    configuration.autosavePlayerLeave = server.autosavePlayerLeave;
    configuration.autosavePlayerLost = server.autosavePlayerLost;
    configuration.maxAutosaves = static_cast<int>(maxAutosaves.value_or(server.maxAutosaves));
    configuration.debrisRemoval = server.debrisRemoval;
    configuration.debrisKeepDistance = static_cast<int>(debrisKeepDistance.value_or(server.debrisKeepDistance));
    configuration.sharedNavPoint = server.sharedNavPoint;
    configuration.exploredMap = server.exploredMap;
    configuration.syncInspector = server.syncInspector;
    configuration.locationTravel = server.locationTravel;
    configuration.locationTravelRadius = server.locationTravelRadius;
    configuration.locationTravelVoting = server.locationTravelVoting;
    return true;
}

std::string MultiplayerExtensionConfiguration::Describe() const
{
    std::string text = std::format("{}, port {}, at most {} players, player name '{}'",
                                   mode == Mode::Coop ? "co-op" : "server", port, maximumPlayers, playerName);
    // only a hosting game uses it; a client is told by the host ("this player is an admin")
    text += allPlayersAdmins ? ", when hosting every player an admin" : ", when hosting only the host an admin";
    switch (cinematicSkip)
    {
    case CinematicSkip::HostRoleOnly:
        text += ", when hosting only the host skips cutscenes";
        break;
    case CinematicSkip::VotingHalf:
        text += ", when hosting a cutscene skipped when more than half agree";
        break;
    case CinematicSkip::VotingAll:
        text += ", when hosting a cutscene skipped when all agree";
        break;
    }
    text += cinematicOtherTrucks == CinematicOtherTrucks::Hide ? ", when hosting the other trucks hidden in cutscenes"
                                                               : ", when hosting the other trucks kept in cutscenes";
    text += gateBlocking == GateBlocking::Ghost ? ", when hosting the trucks at a town's gate ghosts"
                                                : ", when hosting the trucks at a town's gate solid";
    text += std::format(", when hosting a player AFK after {} min{}{}", afkMinutes,
                        afkProtection ? " (its truck protected)" : "",
                        afkKickMinutes > 0 ? std::format(", removed after {} min more", afkKickMinutes) : std::string());
    text += townGateMode == TownGateMode::Queued ? ", when hosting one truck at a time through a town's gate"
                                                 : ", when hosting any number of trucks at once through a town's gate";
    switch (voiceChatMode)
    {
    case VoiceChatMode::Disabled:
        text += ", when hosting no voice chat";
        break;
    case VoiceChatMode::CaravanOnly:
        text += ", when hosting voice chat in the caravan";
        break;
    case VoiceChatMode::LocalOnly:
        text += std::format(", when hosting voice chat within {} m", localVoiceDistance);
        break;
    case VoiceChatMode::CaravanAndLocal:
        text += std::format(", when hosting voice chat in the caravan and within {} m", localVoiceDistance);
        break;
    }
    text += voiceSpeakerIcon ? ", speaker icons shown" : ", speaker icons NOT shown";
    text += sharedNavPoint ? ", when hosting the nav point the caravan's" : ", when hosting each player's own nav point";
    text += exploredMap == ExploredMap::Caravan    ? ", when hosting the explored map the caravan's"
            : exploredMap == ExploredMap::Personal ? ", when hosting each player's own explored map kept"
                                                   : ", when hosting the explored map not kept";
    text += extraSkins ? ", the workshops' skins above 7 bought where both games offer them" : ", no workshop skin above 7 bought";
    text += caravanColor != 0 ? std::format(", the caravan's trucks in {:06X} on the HUD", caravanColor & 0xFFFFFF)
                              : ", the caravan's trucks in the game's colours";
    if (dedicatedServer)
    {
        text += serverSave.empty() ? std::format(", a dedicated server starting a new game (difficulty {})", serverDifficulty)
                                   : ", a dedicated server loading the saved game '" + serverSave + "'";
    }
    text += puppetDriveMode == PuppetDriveMode::Engine ? ", puppets driven by engine" : ", puppets driven by velocity";
    text += puppetGunsEnabled ? ", puppet guns aimed" : ", puppet guns NOT aimed";
    text += worldVehiclesEnabled ? ", world vehicles synchronized" : ", world vehicles NOT synchronized";
    if (detailedLogs)
    {
        text += ", detailed logs";
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    text += frameRateLimit > 0 ? ", at most " + std::to_string(frameRateLimit) + " frames per second"
                               : ", no frame rate limit";
    if (autoConnect)
    {
        text += ", connecting to " + autoConnect->ToString() + " at start";
    }
#endif
    return text;
}
