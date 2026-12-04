// OpenWorldMode.cpp

#include "server/modes/OpenWorldMode.h"

#include "logging/Log.h"

bool OpenWorldMode::Start([[maybe_unused]] const MultiplayerExtensionConfiguration& configuration,
                          [[maybe_unused]] const Context& context)
{
    Log::Write("multiplayer off: [multiplayer-mode] mode = \"server\" is not available yet");
    return false;
}

void OpenWorldMode::Stop()
{
}
