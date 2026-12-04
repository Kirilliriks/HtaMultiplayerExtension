// ClientCinematicsManager.cpp

#include "client/ClientCinematicsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"

void ClientCinematicsManager::OnPersonalCutsceneEnded(std::uint32_t number, bool skipped)
{
    if (!clientSession.SendPersonalCutsceneEnd(number, skipped))
    {
        Log::Write("cinematic: the personal cutscene's end cannot go to the host");
    }
}

void ClientCinematicsManager::OnCopyEnded()
{
    const bool told = clientSession.ReportCinematicCopyEnded();
    Log::Write("cinematic: this game's copy played all of it: it waits for the host's end{}",
               told ? "" : " (the host cannot be told)");
    LimitEndHold();
}

void ClientCinematicsManager::EndPersonalAsServer(std::uint32_t number)
{
    if (!IsPersonalCutscenePlaying() || GetPersonalCutsceneNumber() != number)
    {
        return;  // it ended here already (its end on its way to the host)
    }
    Log::Write("cinematic: the host ended this player's personal cutscene {}: it ends here too", number);
    EngineGame::SkipCinematic();
}

EventResult ClientCinematicsManager::OnSharedCinematic(EngineProtocolCinematicStage stage)
{
    switch (stage)
    {
    case EngineProtocolCinematicStage_Started:
        // A game's help window (a modal, the input its own) pauses a game played alone, so no cutscene starts under
        // it there; the server's cutscene does: the help closes, as the help key closes it.
        if (EngineUserInterface::CloseHelpWindow())
        {
            Log::Write("cinematic: the help window shown here is closed: the host's cutscene starts");
        }
        // a skip waiting for this copy (UpdateWaitingSkip) is the server's word already
        if (skipWaitTicks == 0)
        {
            EngineGame::SetCinematicEndHeld(true);
        }
        return EventResult::Continue;
    case EngineProtocolCinematicStage_SkipAsked:
        if (session.GetServerCinematicSkipMode() == NetworkProtocol::CinematicSkipMode::HostRoleOnly &&
            !clientSession.IsLocalHostRole())
        {
            LuaGame::AddFadingMessage(EngineTexts::Get("ep_mp_SkipHostOnly"));
        }
        else if (!clientSession.RequestCinematicSkip())
        {
            Log::Write("cinematic: the skip press cannot go to the host");
        }
        return EventResult::Block;  // the server decides
    default:
        return EventResult::Continue;
    }
}

// Between two camera paths of a cutscene, or before this game's copy has started, there is nothing to
// skip for a moment: the skip waits for it, so this game does not play on alone.
void ClientCinematicsManager::SkipAsServer()
{
    ReleaseEnd();
    if (EngineGame::SkipCinematic())
    {
        Log::Write("cinematic: the host skipped the cutscene; skipped here too");
        skipWaitTicks = 0;
    }
    else
    {
        skipWaitTicks = SkipWaitTicks;
    }
}

void ClientCinematicsManager::UpdateWaitingSkip()
{
    if (skipWaitTicks > 0 && --skipWaitTicks >= 0 && EngineGame::SkipCinematic())
    {
        Log::Write("cinematic: the host's skip waited for this game's cutscene; skipped here too");
        skipWaitTicks = 0;
    }
}

void ClientCinematicsManager::HideAsServer(const std::vector<std::uint8_t>& hiddenPlayerIds)
{
    if (!hiddenPlayerIds.empty())
    {
        skipWaitTicks = 0;  // the server's next cutscene: the skip was for the one before it
    }
    Log::Write("cinematic: the host hid {} truck(s) in its cutscene", hiddenPlayerIds.size());
    SetHiddenTrucks(std::vector<PlayerId>(hiddenPlayerIds.begin(), hiddenPlayerIds.end()));
}
