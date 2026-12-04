// MultiplayerExtensionTests.cpp
//
// The co-op's test control, an EngineProtocol extension of its own
// (data\extensions\multiplayer-extension-tests.dll; only a Debug build deploys it, and build_zip.bat
// leaves it out of every zip, a Debug one too): a test drives a game from outside as a player would, and reads
// it. A TCP port on 127.0.0.1 (ControlServer) takes one command a line - keys and the mouse given as
// the player's, the shown windows and the game's state as text, the logs, a Lua chunk, a screenshot
// of the game's own frame - and runs it in the game's frames (TestRunner). tools\game_control.py
// sends one, or a script of them.
// Its settings, data\extensions\multiplayer-extension-tests\multiplayer-extension-tests.toml (the
// test_game.bat writes it); without the file it does nothing:
//     [control]
//     port = 27401         # this game's port (0: off)
//     server-port = 27411  # a dedicated server's started from this game folder (hta.exe -mode=...; 0: off)

#include "ControlServer.h"
#include "TestRunner.h"

#include "EngineProtocol.h"
#include "logging/Log.h"

#include <toml++/toml.hpp>
#include <windows.h>

#include <cstdint>
#include <format>
#include <optional>
#include <string>
#include <string_view>

namespace
{
    constexpr std::string_view SettingsFile = "multiplayer-extension-tests.toml";

    // the port of this game's kind: a dedicated server's (its command line has -mode=) or a player's;
    // nothing when off
    std::optional<std::uint16_t> ReadPort(std::string& errorMessage)
    {
        const std::filesystem::path file = EngineProtocol::GetDataDirectory() / SettingsFile;
        if (!std::filesystem::exists(file))
        {
            errorMessage = std::format("no {}", file.string());
            return std::nullopt;
        }
        toml::parse_result parsed = toml::parse_file(file.u8string());
        if (!parsed)
        {
            errorMessage = std::format("{}: {}", file.string(), parsed.error().description());
            return std::nullopt;
        }
        const bool server = std::string_view(GetCommandLineA()).find(" -mode=") != std::string_view::npos;
        const std::string_view key = server ? "server-port" : "port";
        const std::optional<std::int64_t> port = parsed.table()["control"][key].value<std::int64_t>();
        if (!port || *port < 0 || *port > 65535)
        {
            errorMessage = std::format("{}: [control] {} is no port 0 .. 65535", file.string(), key);
            return std::nullopt;
        }
        if (*port == 0)
        {
            errorMessage = std::format("[control] {} = 0", key);
            return std::nullopt;
        }
        return static_cast<std::uint16_t>(*port);
    }

    class MultiplayerExtensionTests : public EngineExtension
    {
    public:
        bool Start() override
        {
            std::string errorMessage;
            const std::optional<std::uint16_t> port = ReadPort(errorMessage);
            if (!port)
            {
                Log::Write("test control off: {}", errorMessage);
                return true;
            }
            if (!server.Start(*port, errorMessage) || !runner.Start(server))
            {
                Log::Write("test control off: {}", errorMessage.empty() ? "no frame events" : errorMessage);
                server.Stop();
                return true;
            }
            Log::Write("test control on 127.0.0.1:{} (tools\\game_control.py --port {})", *port, *port);
            return true;
        }

        void Stop() override { server.Stop(); }

    private:
        ControlServer server;
        TestRunner runner;
    };
}

ENGINE_PROTOCOL_EXTENSION(MultiplayerExtensionTests, "multiplayer-extension-tests", "0.1.0")
