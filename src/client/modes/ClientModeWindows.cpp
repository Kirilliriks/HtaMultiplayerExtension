// ClientModeWindows.cpp - ClientMode's the windows of the session: lives, the lobby, the actions with a player, the wait for a truck (ClientMode.h)

#include "client/modes/ClientMode.h"

#include "EngineProtocol.h"
#include "client/ClientSession.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTown.h"
#include <algorithm>
#include <optional>
#include <string>
#include <vector>

// "Your truck got destroyed" while the player watches a teammate (the same window, captioned "Server
// view", on a dedicated server's shown window), "Your caravan got destroyed" once every truck is.
void ClientMode::ShowLives()
{
    const bool playing = levelPlayed && session.IsStarted() && clientSession.GetJoinStep() == ClientSession::JoinStep::Playing;
    const bool caravanDestroyed = playing && session.IsCaravanDestroyed();
    if (caravanDestroyed)
    {
        caravanDestroyedSeen = true;
    }
    std::string text = clientSession.IsRespawnRequested() ? EngineTexts::Get("ep_mp_WaitingForRespawnPlace")
                       : spectatedPlayerId >= 0
                           ? EngineTexts::Format("ep_mp_Watching", {session.GetPlayerName(static_cast<PlayerId>(spectatedPlayerId))})
                           : EngineTexts::Get("ep_mp_WaitingForTeammateTruck");
    MultiplayerMenu::SpectatorWindow spectator = MultiplayerMenu::SpectatorWindow::None;
    if (playing && !caravanDestroyed && session.IsLocalPlayerDestroyed())
    {
        spectator = MultiplayerMenu::SpectatorWindow::TruckDestroyed;
    }
    // a respawn starts inside the town the story teller is in (the host's UserJoinQueue), else next to it
    std::string respawnTown;
    if (spectator == MultiplayerMenu::SpectatorWindow::TruckDestroyed)
    {
        const std::string townName = sceneManager.GetTowns().GetPlayerTown(GetCaravan().GetStoryTeller());
        const EngineTown* const town = townName.empty() ? nullptr : EngineTown::FindByName(townName);
        respawnTown = town != nullptr ? town->GetShownName() : townName;
        if (respawnTown.empty())
        {
            respawnTown = townName;
        }
    }
    menu.SetSpectating(spectator, text, !clientSession.IsRespawnRequested(), respawnTown, spectatorFollowsView);
    MultiplayerMenu::CaravanWindow window = MultiplayerMenu::CaravanWindow::None;
    if (caravanDestroyed)
    {
        window = clientSession.IsLocalHostRole() && !caravanChoiceMade ? MultiplayerMenu::CaravanWindow::Host
                                                                 : MultiplayerMenu::CaravanWindow::ClientWaiting;
    }
    else if (IsCaravanClosedByHost())
    {
        window = MultiplayerMenu::CaravanWindow::ClientServerClosed;
    }
    menu.SetCaravanDestroyed(window);
}

// client: while the host holds its level (a dedicated server's lobby) the player waits in it, its
// game black under the lobby's window: the host-role player's with Start, the others' with Quit
// server; how many wait in it.
void ClientMode::ShowLobby()
{
    const bool inLobby = levelTicking && ownTruckWaiting && ownSpawnWait == SpawnWait::Lobby;
    if (!inLobby)
    {
        adventureStartSent = false;
    }
    MultiplayerMenu::LobbyWindow window = MultiplayerMenu::LobbyWindow::None;
    if (inLobby)
    {
        window = clientSession.IsLocalHostRole() && !adventureStartSent ? MultiplayerMenu::LobbyWindow::Host
                                                                 : MultiplayerMenu::LobbyWindow::Client;
    }
    if (window != lobbyWindowShown)
    {
        lobbyWindowShown = window;
        Log::Write("lobby: window {} (level ticking {}, waiting for a place {}, spawn wait {}, {} player(s))",
                   window == MultiplayerMenu::LobbyWindow::Host     ? "host"
                   : window == MultiplayerMenu::LobbyWindow::Client ? "client"
                                                                    : "none",
                   levelTicking, ownTruckWaiting, static_cast<int>(ownSpawnWait), lobbyPlayers.size());
    }
    std::vector<PlayerCard> players;
    if (inLobby)
    {
        for (const PlayerId playerId : lobbyPlayers)
        {
            players.push_back(GetPlayerCard(playerId));
        }
    }
    menu.SetLobby(window, players);
}

void ClientMode::StartPlayerActions()
{
    playerActions.Start(
        EngineProtocol::GetDataDirectory(), scheduler, scriptTriggers,
        [this](PlayerId playerId) -> std::optional<PlayerCard>
        {
            const std::vector<PlayerId> playerIds = session.GetPlayerIds();
            if (!session.IsStarted() || std::ranges::find(playerIds, playerId) == playerIds.end())
            {
                return std::nullopt;
            }
            return GetPlayerCard(playerId);
        },
        [this](PlayerId playerId, int amount)
        {
            int money = 0;
            if (LuaGame::GetPlayerMoney(money) && money < amount)
            {
                LuaGame::AddFadingMessage(EngineTexts::Format("ep_mp_MoneyTransferNotEnough", {std::to_string(amount)}));
                return false;
            }
            const bool asked = clientSession.RequestMoneyTransfer(playerId, amount);
            Log::Write("money: {} to player {} {}", amount, playerId, asked ? "asked of the host" : "not asked (no session)");
            return asked;
        },
        [this] { return session.IsStarted() && GetCaravan().Exists() && GetCaravan().GetLeader() == session.GetLocalPlayerId(); },
        [this](PlayerId playerId)
        {
            if (!session.IsStarted())
            {
                return false;
            }
            clientSession.RequestLeaderChange(playerId);  // (the caravan's new state and the host's chat line answer it)
            return true;
        });
    // the money itself comes as rewards (RewardsManager shows the game's own line of it): the receiver's private
    // line names the giver (the server's), the giver hears of a refusal
    clientSession.SetMoneyTransferResultHandler(
        [this](const NetworkProtocol::MoneyTransferResultPacket& result)
        {
            if (!result.done && result.fromPlayerId == session.GetLocalPlayerId())
            {
                LuaGame::AddFadingMessage(
                    EngineTexts::Format("ep_mp_MoneyTransferRefused", {session.GetPlayerName(result.toPlayerId)}));
            }
        });
}

// client: in the host's level without its truck yet it watches the story teller (UpdateSpectating),
// its own level truck hidden and out of its control, and the notice says why it waits (the host's
// SpawnWaits); the place's truck replaces that one (TakePlace).
void ClientMode::ShowSpawnWait()
{
    const bool waiting = levelPlayed && session.IsStarted() &&
                         clientSession.GetJoinStep() == ClientSession::JoinStep::WaitingForPlace;
    if (waiting != ownTruckWaiting)
    {
        ownTruckWaiting = waiting;
        clientPlayerControls.SetOwnTruckWaiting(waiting);
        if (EngineVehicle* const own = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId()); own != nullptr && waiting)
        {
            own->SetHidden(true);
        }
        Log::Write("{}", waiting ? "in the host's level: waiting for a place next to the story teller"
                                 : "the place's truck arrived");
    }
    if (!waiting || ownSpawnWait == SpawnWait::Lobby)  // (the lobby's window says why)
    {
        spawnWaitPopup.SetShown(false);
        return;
    }
    const std::string teller = session.GetPlayerName(GetCaravan().GetStoryTeller());
    const char* const textId = ownSpawnWait == SpawnWait::Cinematic ? "ep_mp_SpawnWaitCinematic"
                               : ownSpawnWait == SpawnWait::InTown  ? "ep_mp_SpawnWaitInTown"
                               : ownSpawnWait == SpawnWait::NoTruck ? "ep_mp_SpawnWaitNoTruck"
                               : ownSpawnWait == SpawnWait::NoPlace ? "ep_mp_SpawnWaitNoPlace"
                                                                    : "ep_mp_SpawnWaitWatching";
    spawnWaitPopup.SetShown(true, EngineTexts::Format(textId, {teller}));
}

void ClientMode::OnSyncInspectorSet()
{
    if (syncInspector)
    {
        syncInspector->SetCriticalHandler([this] { ShowCriticalDesync(); });
    }
    else
    {
        scheduler.Cancel(criticalDesyncHideTask);
        criticalDesyncPopup.SetShown(false);
    }
}

// The player is told to send the logs: a critical desync (an invisible vehicle hits) is what the developers need
// the logs of. Shown until CriticalDesyncSeconds after the last one.
void ClientMode::ShowCriticalDesync()
{
    constexpr double CriticalDesyncSeconds = 30.0;
    criticalDesyncPopup.SetShown(true);
    scheduler.Cancel(criticalDesyncHideTask);
    criticalDesyncHideTask = scheduler.RunAfter(CriticalDesyncSeconds, [this] { criticalDesyncPopup.SetShown(false); });
}

// client: the host left the game after every truck was destroyed (it closed the server).
bool ClientMode::IsCaravanClosedByHost() const
{
    return session.IsStarted() && caravanDestroyedSeen && clientSession.HasLostServer() &&
           clientSession.HasServerClosedConnection();
}

// Back to the town's window after a cutscene. The town's window is a page of the panel a talk's window
// is a page of, so opening it would close a talk the cutscene led to: it waits for that talk's end, and for
// a next cutscene's.
void ClientMode::ReturnToTownWhenFree()
{
    if (!townReturnPending || cinematicsManager.IsPlaying() || dialogsManager.IsTalkOpenHere())
    {
        return;
    }
    townReturnPending = false;
    clientSceneManager.GetClientTowns().ReturnAfterCutscene();
}
