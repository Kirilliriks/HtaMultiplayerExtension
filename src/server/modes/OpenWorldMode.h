// OpenWorldMode.h
//
// [multiplayer-mode] mode = "server": a free game on a server (an open world, no main story).
// Not implemented yet: it does not run, the game plays alone.

#pragma once

#include "server/modes/ServerMode.h"

class OpenWorldMode final : public ServerMode
{
public:
    bool Start(const MultiplayerExtensionConfiguration& configuration, const Context& context) override;
    void Stop() override;

private:
    // (its Start does not run the co-op's: none of the co-op's steps reach these)
    void StartRole([[maybe_unused]] const Context& context) override {}
    void StopRole() override {}
    void OnLevelLoadedRole([[maybe_unused]] bool leftLevel) override {}
    bool RefreshSession() override { return false; }
    void TickAfterSession([[maybe_unused]] bool hasLocalVehicle, [[maybe_unused]] double now) override {}
    void StartNetworkRole() override {}
    void PlayAlone() override {}
};
