// ClientCinematicsManager.h
//
// A client's shared cutscenes (CinematicsManager): its skip key asks the server (which decides), its copy's end
// waits for the server's word, and the server's skip and hidden trucks come as its scene events (SceneManager
// SetCinematicSkipHandler, SetCinematicTrucksHandler).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/CinematicsManager.h"

#include <cstdint>

class ClientCinematicsManager final : public CinematicsManager
{
public:
    explicit ClientCinematicsManager(ClientSession& session) : CinematicsManager(session), clientSession(session) {}

    // The players' trucks the server hid in its shared cutscene (none: every one shown).
    void HideAsServer(const std::vector<std::uint8_t>& hiddenPlayerIds);
    // The server skipped the shared cutscene (its scene event): this game skips its copy.
    void SkipAsServer();
    // Every level tick: a skip that found nothing to skip tries again for a few seconds.
    void UpdateWaitingSkip();
    // The host ended this player's personal cutscene of that number (its longest time passed before this game told
    // its end): this game ends its copy.
    void EndPersonalAsServer(std::uint32_t number);

private:
    EventResult OnSharedCinematic(EngineProtocolCinematicStage stage) override;
    // its end goes to the host, which runs what waits for it (ServerPersonalTriggers)
    void OnPersonalCutsceneEnded(std::uint32_t number, bool skipped) override;
    // the host hears of it; the copy waits for the host's end
    void OnCopyEnded() override;

    static constexpr int SkipWaitTicks = 300;  // about 5 s of level ticks
    ClientSession& clientSession;
    int skipWaitTicks = 0;
};
