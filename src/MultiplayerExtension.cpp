// MultiplayerExtension.cpp
//
// The multiplayer mod as an EngineProtocol extension (data\extensions\multiplayer-extension.dll).
// It reads its settings (data\extensions\multiplayer-extension\multiplayer-extension.toml) and
// runs the mode of its role and settings (GameMode): a player's game ClientMode, the dedicated server
// CoopMode (the story together) or OpenWorldMode (a free game on a server, not implemented yet).
// A game started as a dedicated server, hta.exe -mode=<name>, runs headless (nobody watches or
// plays it) and reads that mode's file, <name>-mode.toml next to the settings: "coop"
// (coop-mode.toml); "open-server" is not available yet. The command line carries only the name and
// what the game that starts the server chose for this start (-difficulty=<level>, -save=<folder>,
// -host-key=<key>: its player's, -profile=<hex of the name>: its profile).
//
// ~ shows an admin an ImGui window with the co-op state, the admin commands and the log
// (MultiplayerExtensionOverlay; Insert moves the mouse between it and the game). A dedicated
// server paces its frames (FramePacing).
// Debug builds (MULTIPLAYER_EXTENSION_DEBUG): the test aids are patched into the running game
// (DebugMultiplayerExtensionExePatcher; the executable stays the original), the cursor stays
// inside the game window while it is in front (GameWindowCursor; not in a dedicated server's game:
// its shown window is looked at and moved), every game's frames are paced and counted, and the
// ImGui window shows to every player, with the debug bots.
// Its texts are shown in the game's language (EngineTexts, text\<language>.xml).
// The chat's keys are on the extension's page in the game's Options (MultiplayerToolsTab).
// A player's game, alone or in a session, shows the item under the mouse beside the truck's item it would replace
// (ItemComparator).

#include "EngineProtocol.h"
#include "configuration/MultiplayerExtensionConfiguration.h"
#include "debug/MultiplayerExtensionOverlay.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "logging/Log.h"
#include "client/VoiceChat.h"
#include "client/modes/ClientMode.h"
#include "server/ServerConsole.h"
#include "server/modes/CoopMode.h"
#include "server/modes/OpenWorldMode.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include "optional/ItemComparator.h"
#include "tools/FramePacing.h"
#include "ui/MultiplayerToolsTab.h"

#ifdef MULTIPLAYER_EXTENSION_DEBUG
#include "debug/DebugMultiplayerExtensionExePatcher.h"
#include "tools/GameWindowCursor.h"
#endif

#include <windows.h>

#include <charconv>
#include <format>
#include <memory>
#include <string>
#include <string_view>

namespace
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    constexpr std::string_view ModuleVersion = "0.12.0-debug (" MULTIPLAYER_EXTENSION_NOTES_VERSION ")";
#else
    constexpr std::string_view ModuleVersion = "0.12.0 (" MULTIPLAYER_EXTENSION_NOTES_VERSION ")";
#endif

    // A dedicated server's frames a second: the game scales a collision's damage by the inverse of
    // the frame's time, and a server draws nothing, so unpaced it runs hundreds of frames a second
    // and every bump of its trucks hurts many times more than in a player's game at a screen's rate.
    constexpr int ServerFramesPerSecond = 60;

    // The value of " -<option>=<value>" in hta.exe's command line; empty without it. -mode=<name>: a
    // dedicated server of that mode; -difficulty=<level>: its new game's difficulty; -save=<folder>:
    // the saved game it loads instead; -host-key=<key>: the host role is the player's with it.
    std::string GetCommandLineOption(std::string_view option)
    {
        const std::string_view commandLine = GetCommandLineA();
        const std::string key = std::format(" -{}=", option);
        const std::size_t start = commandLine.find(key);
        if (start == std::string_view::npos)
        {
            return {};
        }
        const std::string_view value = commandLine.substr(start + key.size());
        return std::string(value.substr(0, value.find_first_of(" \t\"")));
    }

    class MultiplayerExtension : public EngineExtension
    {
    public:
        // a player's game and the dedicated server it starts share the game folder: each role logs into its own
        // folder, logs\client\mpe-ex_client_<date>_<time>.log and logs\server\mpe-ex_server_<date>_<time>.log
        static LogPlace GetLogPlace()
        {
            const std::string role = GetCommandLineOption("mode").empty() ? "client" : "server";
            return {role, "mpe-ex_" + role};
        }

        bool Start() override;
        void Stop() override;

    private:
        std::unique_ptr<GameMode> mode;  // null: multiplayer off
    };

    bool MultiplayerExtension::Start()
    {
        Log::Write("co-op module {}", ModuleVersion);
        const std::string serverModeName = GetCommandLineOption("mode");
        // a dedicated server shares its game folder with the game that started it: its crash files are numbered on
        // their own (hta.exe_server0000.dmp, ...), else both pick the same number and a crash of one replaces the other's.
        // Its window is hidden: its console shows that it runs and what it does.
        if (!serverModeName.empty())
        {
            EngineGame::SetCrashFilesSuffix("_server");
            ServerConsole::Open();
        }
        GameMode::Context context;
        context.moduleVersion = ModuleVersion;
        context.toolsTab = RegisterToolsTab(std::make_unique<MultiplayerToolsTab>(&VoiceChat::ListDevices));
        // hta.exe reserves 48 MB of stack for every thread: with the driver's, the sound's and the
        // network's threads that is most of its 2 GB, and a level's load runs out (it loads above
        // 1024x768 only so). Each thread made from now on reserves 1 MB, Windows' default.
        if (!EngineGame::ApplyTestPatch("thread-stack-reserve"))
        {
            Log::Write("threads keep the game's 48 MB stacks: a level may run out of address space");
        }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
        DebugMultiplayerExtensionExePatcher::Apply();
        if (serverModeName.empty())
        {
            // a player's game only: a dedicated server's shown window is looked at (and dragged)
            Register(std::make_unique<GameWindowCursor>());
        }
        context.overlay = Register(std::make_unique<MultiplayerExtensionOverlay>());
#else
        if (serverModeName.empty())  // a release server is never shown
        {
            context.overlay = Register(std::make_unique<MultiplayerExtensionOverlay>());
        }
#endif
        if (serverModeName.empty())  // nobody looks at a dedicated server's inventory
        {
            Register(std::make_unique<ItemComparator>(context.toolsTab));
        }
        MultiplayerExtensionConfiguration configuration;
        std::string errorMessage;
        if (!MultiplayerExtensionConfiguration::Load(EngineProtocol::GetDataDirectory() / "multiplayer-extension.toml",
                                                     configuration, errorMessage))
        {
            Log::Write("multiplayer off: {}", errorMessage);
            return true;
        }
        if (!serverModeName.empty())
        {
            // a mode it cannot run leaves the window shown: the game is not hidden for nothing
            if (serverModeName != "coop")
            {
                Log::Write("multiplayer off: -mode={} is not available (\"coop\")", serverModeName);
                return true;
            }
            if (!MultiplayerExtensionConfiguration::LoadCoopMode(EngineProtocol::GetDataDirectory() / "coop-mode.toml",
                                                                 configuration, errorMessage))
            {
                Log::Write("multiplayer off: {}", errorMessage);
                return true;
            }
            const std::string difficulty = GetCommandLineOption("difficulty");
            const auto [end, parsed] = std::from_chars(difficulty.data(), difficulty.data() + difficulty.size(),
                                                       configuration.serverDifficulty);
            if (!difficulty.empty() && (parsed != std::errc{} || end != difficulty.data() + difficulty.size()))
            {
                configuration.serverDifficulty = -1;
                Log::Write("-difficulty={} is no level index: the profile's own difficulty", difficulty);
            }
            // a folder name of the profile's saves, never a path out of them
            if (const std::string save = GetCommandLineOption("save"); !save.empty())
            {
                if (save.find_first_of("/\\:") != std::string::npos || save == "." || save == "..")
                {
                    Log::Write("-save={} is no folder name of the profile's saves: coop-mode.toml's save", save);
                }
                else
                {
                    configuration.serverSave = save;
                }
            }
            configuration.hostRoleKey = GetCommandLineOption("host-key");
            if (const std::string profile = GetCommandLineOption("profile"); !profile.empty())
            {
                // hex of the name's bytes
                std::string name;
                for (std::size_t at = 0; at + 1 < profile.size(); at += 2)
                {
                    unsigned value = 0;
                    if (std::from_chars(profile.data() + at, profile.data() + at + 2, value, 16).ec != std::errc{})
                    {
                        name.clear();
                        break;
                    }
                    name += static_cast<char>(value);
                }
                if (name.empty() || profile.size() % 2 != 0)
                {
                    Log::Write("-profile={} is no profile name: data\\config.cfg's profile", profile);
                }
                else
                {
                    configuration.serverProfile = name;
                }
            }
            if (!EngineGame::SetHeadless(true))
            {
                Log::Write("a dedicated server (-mode={}), but not headless: its window stays", serverModeName);
            }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
            // the test clients run at High priority (tools/test_windows.py): the server they all wait on
            // as high, else they starve it (its frames are paced: frame-rate-limit)
            if (!SetPriorityClass(GetCurrentProcess(), HIGH_PRIORITY_CLASS))
            {
                Log::Write("a dedicated server, but not at high priority (error {})", GetLastError());
            }
#endif
        }
        // the mod's texts (text\en.xml, text\ru.xml) into the game's string table, in the game's
        // language; only ids travel between games, so each shows them in its own language
        EngineTexts::Add();
        WrappedVehicle::SetExtraSkins(configuration.extraSkins);
        if (configuration.mode == MultiplayerExtensionConfiguration::Mode::Server)
        {
            mode = std::make_unique<OpenWorldMode>();
        }
        else
        {
            if (configuration.dedicatedServer)
            {
                mode = std::make_unique<CoopMode>();
            }
            else
            {
                mode = std::make_unique<ClientMode>();
            }
            Log::Write("multiplayer on: {}", configuration.Describe());
        }
        if (!mode->Start(configuration, context))
        {
            mode.reset();
            return true;
        }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
        Register(std::make_unique<FramePacing>(configuration.frameRateLimit > 0 || serverModeName.empty()
                                                   ? configuration.frameRateLimit
                                                   : ServerFramesPerSecond));
#else
        if (!serverModeName.empty())
        {
            Register(std::make_unique<FramePacing>(ServerFramesPerSecond));
        }
#endif
        return true;
    }

    void MultiplayerExtension::Stop()
    {
        if (mode)
        {
            mode->Stop();
        }
        ServerConsole::Close();
    }
}

ENGINE_PROTOCOL_EXTENSION(MultiplayerExtension, "multiplayer-extension", "0.12.0")
