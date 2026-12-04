// DebugMultiplayerExtensionExePatcher.cpp - MULTIPLAYER_EXTENSION_DEBUG builds only.

#include "debug/DebugMultiplayerExtensionExePatcher.h"

#ifdef MULTIPLAYER_EXTENSION_DEBUG

#include "logging/Log.h"
#include "objects/EngineGame.h"

#include <array>

void DebugMultiplayerExtensionExePatcher::Apply()
{
    constexpr std::array TestPatches{"pump-never-wait", "run-draw-inactive", "run-update-inactive"};
    int applied = 0;
    for (const char* name : TestPatches)
    {
        applied += EngineGame::ApplyTestPatch(name) ? 1 : 0;
    }
    const bool secondGame = EngineGame::ReleaseSingleInstanceMutex();
    Log::Write("test copy: {} of {} exe patches applied in memory{}", applied, TestPatches.size(),
               secondGame ? ", a second game can start" : "");
}

#endif
