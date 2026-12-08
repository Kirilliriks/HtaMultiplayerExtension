// ServerConsole.h - a dedicated server's console window, so whoever started the server sees that it runs and what it
// does: its log, every line as it is written, and in green the line that says its level is loaded and players can
// join. The server's game window is hidden (headless), so without it a server that hangs, loads or has crashed looks
// the same: like nothing. Closing the window closes the server as its host-role player's Close server does (its
// players told), then ends its process.

#pragma once

#include <functional>

class EngineProtocolScheduler;

class ServerConsole
{
public:
    ServerConsole() = delete;

    // Opens the console with the log written so far and every line from then on. False (logged) when Windows gives
    // none. Once, as the server starts.
    static bool Open();
    // Stops showing the log: the lines already queued are written (waited for up to a second), and the console closes
    // with the process.
    static void Close();

    // Logs that the level is loaded and players can join: the line the console shows in green.
    static void WriteReady();

    // What closing the window does before the process ends: close, posted to scheduler, runs on the game thread at the
    // start of its next frame. The process ends once it has returned, or ClosingMilliseconds after the window closed
    // (a game thread that hangs or loads a level runs no frame); without one, at once. nullptr and an empty close: none
    // (as the server's mode stops).
    static void SetCloseAction(EngineProtocolScheduler* scheduler, std::function<void()> close);
};
