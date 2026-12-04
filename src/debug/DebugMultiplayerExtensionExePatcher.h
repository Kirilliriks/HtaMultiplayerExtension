// DebugMultiplayerExtensionExePatcher.h - MULTIPLAYER_EXTENSION_DEBUG builds only.
//
// The test aids of the two local test games, written into the running game so the executable
// stays the original: full speed while the window is not in front (both games side by side) and a
// second game on this PC (the single-instance mutex is released). The 1 MB thread stacks are
// every build's (MultiplayerExtension.cpp). The byte changes are the
// engine data's [test-patches]; the game's own pause is not among them (co-op switches it off
// with EngineGame::SetPauseAllowed).

#pragma once

#ifdef MULTIPLAYER_EXTENSION_DEBUG

class DebugMultiplayerExtensionExePatcher
{
public:
    DebugMultiplayerExtensionExePatcher() = delete;

    // Once, at the extension's start (before the game's run loop). Each failure is logged by
    // EngineProtocol; the rest is still applied.
    static void Apply();
};

#endif
