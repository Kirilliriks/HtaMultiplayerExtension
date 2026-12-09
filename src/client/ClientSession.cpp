// ClientSession.cpp

#include "client/ClientSession.h"

#include "network/Overloaded.h"

#include "network/ObjectXmlCodec.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <utility>
#include <vector>

using NetworkProtocol::Message;
using NetworkProtocol::MessageType;

namespace
{
    bool IsSameLevel(std::string_view left, std::string_view right)
    {
        return std::ranges::equal(left, right, [](char a, char b)
                                  { return std::tolower(static_cast<unsigned char>(a)) == std::tolower(static_cast<unsigned char>(b)); });
    }
}

void ClientSession::Start(const NetworkAddress& newServerAddress, NetworkTransport& newTransport, LogFunction newLog)
{
    Stop();
    serverAddress = newServerAddress;
    // the server's world and its sequences, as a lost server's (respawn, lives and scene streams too: a new server
    // counts its own from the start); nothing of a server before is shown any more
    ForgetServerWorld();
    connection = {};
    prototypeRedirection.Clear();
    townRequests.Clear();
    gunReloads.Clear();
    dialogRequests.Clear();
    voteCasts.Clear();
    inventoryChanges.Clear();
    townDeals.Clear();
    // the chat stream of a restarted client differs from the one before (never 0: the server's "none yet")
    connection.localChatStream = static_cast<std::uint32_t>(std::chrono::system_clock::now().time_since_epoch().count()) | 1;
    Begin(newTransport, std::move(newLog), NetworkProtocol::UnassignedPlayerId);
    if (!transport->Connect(serverAddress))
    {
        log("cannot open a connection to " + serverAddress.ToString());
    }
    SendHello();  // the first message: the server registers this client
}

void ClientSession::UpdateRole(double now, const VehicleSnapshot* localVehicle)
{
    SendLocalVehicle(localVehicle);
    ReportSceneProgress(now);
}

void ClientSession::SendLeave()
{
    if (localPlayerId != NetworkProtocol::UnassignedPlayerId)
    {
        NetworkProtocol::LeavePacket leave;
        leave.playerId = localPlayerId;
        SendTo(serverAddress, leave);
    }
}

void ClientSession::OnLocalPlayerChanged()
{
    SendHello();  // the server shows it to the others
}

void ClientSession::OnFirstState(RemotePlayer& player)
{
    if (const auto early = serverWorld.earlyAppearances.find(player.playerId); early != serverWorld.earlyAppearances.end())
    {
        player.appearance = early->second;
        player.appearanceVersion = 1;
        serverWorld.earlyAppearances.erase(early);
    }
}

void ClientSession::SendTo(const NetworkAddress& destination, const Message& message, Delivery delivery)
{
    if (prototypeRedirection.IsActive())
    {
        if (const std::optional<Message> redirected = prototypeRedirection.ToServer(message))
        {
            Session::SendTo(destination, *redirected, delivery);
            return;
        }
    }
    Session::SendTo(destination, message, delivery);
}

// The server closed it, or it went silent: the server is gone.
void ClientSession::OnConnectionClosed(const NetworkTransport::Closed& closed)
{
    if (closed.peer != serverAddress)
    {
        return;
    }
    if (closed.failure == NetworkTransport::Failure::NoAnswer && !connection.serverReachable && keepConnecting &&
        keepConnecting())
    {
        log("the host does not answer yet (its server is still starting): connecting to " + serverAddress.ToString() + " again");
        if (!transport->Connect(serverAddress))
        {
            log("cannot open a connection to " + serverAddress.ToString());
        }
        SendHello();
        return;
    }
    LoseServer(closed.byPeer, closed.failure);
}

bool ClientSession::SendAdminCommand(NetworkProtocol::AdminCommand command)
{
    if (!IsLocalAdmin() || localPlayerId == NetworkProtocol::UnassignedPlayerId)
    {
        return false;
    }
    command.adminPlayerId = localPlayerId;
    QueueAdminCommand(connection.serverAdminCommands, serverAddress, command);
    return true;
}

std::optional<double> ClientSession::GetPing(PlayerId playerId) const
{
    if (!started)
    {
        return std::nullopt;
    }
    if (playerId == NetworkProtocol::ServerPlayerId || playerId == localPlayerId)
    {
        return transport->GetPing(serverAddress);  // the own ping is the one to the server
    }
    const auto ping = connection.serverPlayerPings.find(playerId);  // an admin's: the server's ServerStats
    return ping != connection.serverPlayerPings.end() ? std::optional<double>(ping->second) : std::nullopt;
}

std::vector<PlayerId> ClientSession::GetPlayerIds() const
{
    std::set<PlayerId> playerIds;
    if (!started)
    {
        return {};
    }
    if (localPlayerId != NetworkProtocol::UnassignedPlayerId)
    {
        playerIds.insert(localPlayerId);
    }
    for (const auto& [playerId, player] : remotePlayers)
    {
        playerIds.insert(playerId);
    }
    for (const NetworkProtocol::DestroyedPlayer& destroyed : destroyedPlayers)
    {
        playerIds.insert(destroyed.playerId);
    }
    for (const auto& [playerId, name] : serverWorld.playerNames)
    {
        playerIds.insert(playerId);
    }
    return {playerIds.begin(), playerIds.end()};
}

std::string ClientSession::GetPlayerName(PlayerId playerId) const
{
    if (playerId == localPlayerId)
    {
        return localPlayerName;
    }
    const auto name = serverWorld.playerNames.find(playerId);
    return name != serverWorld.playerNames.end() ? name->second : std::string();
}

Session::PlayerCharacter ClientSession::GetPlayerCharacter(PlayerId playerId) const
{
    if (playerId == localPlayerId)
    {
        return localCharacter;
    }
    const auto character = serverWorld.playerCharacters.find(playerId);
    return character != serverWorld.playerCharacters.end() ? character->second : PlayerCharacter();
}

std::optional<std::string> ClientSession::TakeLevelToLoad()
{
    if (!started || connection.levelLoadPending || connection.serverLevelNumber == 0 || connection.serverLevelName.empty() ||
        connection.admittedLevelNumber != connection.serverLevelNumber || connection.localLevelNumber == connection.serverLevelNumber)
    {
        return std::nullopt;
    }
    connection.levelLoadPending = true;
    connection.takenLevelNumber = connection.serverLevelNumber;
    log("loading the host's level '" + connection.serverLevelName + "'");
    return connection.serverLevelName;
}

void ClientSession::SetLocalLevel(const std::string& localLevelName)
{
    const bool serverLevel = connection.levelLoadPending && connection.takenLevelNumber == connection.serverLevelNumber && IsSameLevel(localLevelName, connection.serverLevelName);
    connection.levelLoadPending = false;
    connection.localLevelNumber = serverLevel ? connection.serverLevelNumber : 0;
    connection.localReady = false;
    connection.spawned = false;
    connection.receivedSpawn.reset();
    ForgetServerWorld();
    serverWorld.worldVehicles.clear();  // gone with the level before
    serverWorld.removedWorldVehicleIds.clear();
    connection.removedWorldVehicles.clear();
    connection.receivedPhysicsMoves.clear();
    ReportStateChanged();
}

void ClientSession::SetLocalReady()
{
    if (!started || connection.localReady || connection.localLevelNumber == 0 || connection.localLevelNumber != connection.serverLevelNumber)
    {
        return;
    }
    connection.localReady = true;
    log("ready in the host's level: waiting for a place");
    SendHello();
}

std::optional<SpawnOrder> ClientSession::GetSpawn()
{
    if (connection.receivedSpawn)
    {
        connection.takenSpawnLife = connection.receivedSpawn->life;
    }
    return connection.receivedSpawn;
}

void ClientSession::SetSpawned()
{
    // the first truck, one after the own was destroyed, or one replacing it (an admin's truck change)
    if (!connection.spawned || serverWorld.respawnRequested || connection.receivedSpawn)
    {
        const char* const what = !connection.spawned           ? "spawned in the host's level"
                                 : serverWorld.respawnRequested ? "respawned in the host's level"
                                                    : "a new truck from the host (an admin's truck change)";
        connection.spawned = true;
        connection.receivedSpawn.reset();
        serverWorld.respawnRequested = false;
        connection.localLife = connection.takenSpawnLife;  // the truck destroyed before is not this one
        serverWorld.healthReport.reset();
        connection.ownAppearance.reset();  // the new truck is the Spawn's
        log(what);
        for (const std::int32_t money : std::exchange(connection.receivedRewards, {}))
        {
            if (rewardHandler)
            {
                rewardHandler(money);
            }
        }
        ReportStateChanged();
    }
}

bool ClientSession::IsLocalPlayerDestroyed() const
{
    return std::ranges::any_of(destroyedPlayers, [this](const NetworkProtocol::DestroyedPlayer& destroyed)
                               { return destroyed.playerId == localPlayerId && destroyed.life == connection.localLife; });
}

void ClientSession::RequestRespawn()
{
    if (!started || serverWorld.respawnRequested || caravanDestroyed || !IsLocalPlayerDestroyed())
    {
        return;
    }
    serverWorld.respawnRequested = true;
    ReportStateChanged();
    log("asking the host for a new truck");
    SendHello();
}

void ClientSession::RequestLeaderChange(PlayerId newLeaderId)
{
    if (!started)
    {
        return;
    }
    NetworkProtocol::CaravanLeaderPacket message;
    message.sequence = ++connection.leaderRequestSequence;
    message.playerId = newLeaderId;
    SendTo(serverAddress, std::move(message));
    log("asking the host to give the caravan's leadership to player " + std::to_string(newLeaderId));
}

// ---- towns -------------------------------------------------------------------------------

bool ClientSession::RequestTown(NetworkProtocol::TownRequest request)
{
    return started && townRequests.Push(std::move(request));
}

std::vector<TownAnswer> ClientSession::TakeTownAnswers()
{
    std::vector<TownAnswer> taken;
    taken.swap(connection.townAnswers);
    return taken;
}

// ---- guns -------------------------------------------------------------------------------

bool ClientSession::RequestGunReload(std::uint32_t weapons)
{
    return started && weapons != 0 && gunReloads.Push(weapons);
}

// ---- dialogs ----------------------------------------------------------------------------

bool ClientSession::RequestDialog(NetworkProtocol::Dialog request)
{
    if (!started)
    {
        return false;
    }
    // only the newest place of the mouse matters: one waiting behind the request on its way is replaced
    const NetworkProtocol::Dialog* const unsent = dialogRequests.GetUnsent();
    if (request.action == NetworkProtocol::DialogAction::Hover && unsent != nullptr &&
        unsent->action == NetworkProtocol::DialogAction::Hover)
    {
        return dialogRequests.ReplaceUnsent(std::move(request));
    }
    return dialogRequests.Push(std::move(request));
}

bool ClientSession::CastVote(std::uint32_t voteId, VoteChoice choice)
{
    return started && voteCasts.Push({voteId, choice});
}

bool ClientSession::SendQuestChange(const std::string& questName, std::uint8_t action)
{
    if (!started || !connection.serverReachable || !connection.spawned)
    {
        return false;
    }
    NetworkProtocol::QuestChangePacket message;
    message.questName = questName.substr(0, NetworkProtocol::MaximumQuestNameLength);
    message.questAction = action;
    SendTo(serverAddress, message);
    return true;
}

bool ClientSession::SendNavPoint(const NetworkProtocol::NavPointPacket& navPoint)
{
    if (!started || !connection.serverReachable || !connection.spawned)
    {
        return false;
    }
    SendTo(serverAddress, navPoint);
    return true;
}

bool ClientSession::SendMapCells(const NetworkProtocol::MapCellsPacket& mapCells)
{
    if (!started || !connection.serverReachable || !connection.spawned)
    {
        return false;
    }
    SendTo(serverAddress, mapCells);
    return true;
}

bool ClientSession::SendTownPrices(const NetworkProtocol::TownPricesPacket& townPrices)
{
    if (!started || !connection.serverReachable || !connection.spawned)
    {
        return false;
    }
    SendTo(serverAddress, townPrices);
    return true;
}

bool ClientSession::SendShots(const NetworkProtocol::ShotsPacket& shots)
{
    if (!started || !connection.serverReachable || !connection.spawned)
    {
        return false;
    }
    SendTo(serverAddress, shots);
    return true;
}

bool ClientSession::SendHostRoleCommand(const HostRoleCommand& command)
{
    if (!IsLocalHostRole() || !connection.serverReachable)
    {
        return false;
    }
    NetworkProtocol::HostRoleCommandPacket message;
    message.hostRoleCommand = command.kind;
    message.saveName = command.saveName.substr(0, NetworkProtocol::MaximumSaveNameLength);
    message.saveDescription = command.saveDescription.substr(0, NetworkProtocol::MaximumSaveDescriptionLength);
    message.quickSave = command.quickSave;
    SendTo(serverAddress, message);
    return true;
}

bool ClientSession::RequestCinematicSkip()
{
    if (!started)
    {
        return false;
    }
    NetworkProtocol::CinematicSkipPacket message;
    message.sequence = ++connection.cinematicSkipSequence;
    message.seenSceneEvents = serverWorld.nextSceneSequence - 1;
    SendTo(serverAddress, message);
    return true;
}

bool ClientSession::ReportCinematicCopyEnded()
{
    if (!started)
    {
        return false;
    }
    SendTo(serverAddress, NetworkProtocol::CinematicCopyEndedPacket{serverWorld.nextSceneSequence - 1});
    return true;
}

bool ClientSession::RequestPersonalTrigger(const std::string& triggerName, std::int32_t eventId)
{
    if (!started)
    {
        return false;
    }
    NetworkProtocol::PersonalTriggerPacket message;
    message.triggerName = triggerName;
    message.eventId = eventId;
    SendTo(serverAddress, message);
    return true;
}

bool ClientSession::SendPersonalCutsceneEnd(std::uint32_t number, bool skipped)
{
    if (!started)
    {
        return false;
    }
    SendTo(serverAddress, NetworkProtocol::PersonalCutsceneEndPacket{number, skipped});
    return true;
}

bool ClientSession::RequestMoneyTransfer(PlayerId toPlayerId, std::int32_t amount)
{
    if (!started || amount <= 0 || toPlayerId == localPlayerId)
    {
        return false;
    }
    NetworkProtocol::MoneyTransferPacket message;
    message.toPlayerId = toPlayerId;
    message.amount = amount;
    SendTo(serverAddress, message);
    return true;
}

bool ClientSession::RequestGetUnstuck()
{
    if (!started)
    {
        return false;
    }
    SendTo(serverAddress, NetworkProtocol::GetUnstuckRequestPacket{});
    return true;
}

// The newest goes to the votes handler at once (a big jump backwards: the host started counting
// again); its castSequence answers the choices sent.
void ClientSession::StoreServerVotes(const NetworkProtocol::VoteStatePacket& message)
{
    const bool newer = IsNewerSequence(message.sequence, serverWorld.votesSequence);
    if (newer)
    {
        serverWorld.votesSequence = message.sequence;
    }
    voteCasts.AnswerUpTo(message.castSequence);
    if (newer && serverVotesHandler)
    {
        serverVotesHandler(message.votes);
    }
}

bool ClientSession::SendChat(std::string_view text)
{
    const std::string sanitized = SanitizeChatText(text);
    if (!started || sanitized.empty())
    {
        return false;
    }
    NetworkProtocol::ChatMessagePacket message;
    message.stream = connection.localChatStream;
    message.sequence = connection.nextLocalChatSequence++;
    message.playerId = localPlayerId;
    message.chatText = sanitized;
    SendTo(serverAddress, std::move(message));
    if (chatHandler && !sanitized.starts_with('/'))  // a command: the server answers it, nobody sees the line
    {
        chatHandler({localPlayerId, sanitized});
    }
    return true;
}

bool ClientSession::SendVoiceFrame(std::uint8_t channels, std::span<const std::uint8_t> packet)
{
    channels &= NetworkProtocol::GetAllowedVoiceChannels(connection.serverVoiceChatMode);
    if (!started || !IsConnected() || channels == 0 || packet.empty() ||
        packet.size() > NetworkProtocol::MaximumVoiceFrameBytes)
    {
        return false;
    }
    NetworkProtocol::VoiceFramePacket message;
    message.playerId = localPlayerId;
    message.sequence = connection.nextVoiceSequence++;
    message.voiceChannels = channels;
    message.voiceData.assign(packet.begin(), packet.end());
    SendTo(serverAddress, message, Delivery::Unreliable);
    return true;
}

// client: the host's line (the next of its stream) is taken.
void ClientSession::HandleChat(const NetworkProtocol::ChatMessagePacket& message)
{
    if (message.stream != connection.serverChatStream)
    {
        connection.serverChatStream = message.stream;  // the host numbers its lines to this player from 1 again
        connection.serverChatSequence = 0;
    }
    if (message.sequence == connection.serverChatSequence + 1)
    {
        connection.serverChatSequence = message.sequence;
        const std::string text = SanitizeChatText(message.chatText);
        if (!text.empty())
        {
            if (chatHandler)
            {
                chatHandler({message.playerId, text});
            }
        }
    }
}

// client: the host's newest list; the destroyed players' trucks are not driven.
void ClientSession::StoreLives(const NetworkProtocol::PlayerLivesPacket& message)
{
    // the newest only (a big jump backwards: the host started counting again)
    if (IsNewerSequence(message.sequence, serverWorld.livesSequence))
    {
        serverWorld.livesSequence = message.sequence;
        destroyedPlayers = message.destroyedPlayers;
        caravanDestroyed = message.caravanDestroyed;
        for (const NetworkProtocol::DestroyedPlayer& destroyed : destroyedPlayers)
        {
            if (destroyed.playerId != localPlayerId && remotePlayers.erase(destroyed.playerId) > 0)
            {
                log("player " + std::to_string(destroyed.playerId) + "'s truck is destroyed");
            }
        }
        if (caravanDestroyed && serverWorld.respawnRequested)
        {
            serverWorld.respawnRequested = false;
            log("the caravan is destroyed: no new truck");
        }
        ReportStateChanged();
    }
}

void ClientSession::AnswerMessageBox(std::uint32_t question, std::int32_t answer)
{
    if (!started)
    {
        return;
    }
    NetworkProtocol::MessageBoxAnswerPacket message;
    message.sequence = question;
    message.messageBoxAnswer = answer;
    SendTo(serverAddress, message);
}

void ClientSession::AcknowledgeOwnInventory(std::vector<NetworkProtocol::ObjectPair> objects)
{
    if (!connection.ownInventory)
    {
        return;
    }
    connection.ownInventory.reset();
    connection.appliedOwnInventorySequence = connection.ownInventorySequence;
    NetworkProtocol::OwnInventoryAppliedPacket applied;
    applied.sequence = connection.appliedOwnInventorySequence;
    applied.objects = std::move(objects);
    SendTo(serverAddress, applied);
}

bool ClientSession::RequestInventoryChange(NetworkProtocol::InventoryChange change)
{
    return started && inventoryChanges.Push(std::move(change));
}

std::vector<NetworkProtocol::InventoryChangeResult> ClientSession::TakeInventoryChangeResults()
{
    return std::exchange(connection.inventoryChangeResults, {});
}

bool ClientSession::RequestTownDeal(NetworkProtocol::TownDeal deal)
{
    return started && townDeals.Push(std::move(deal));
}

// The constructor: each request queue's message (a town deal's exchange window steps have messages of their own).
ClientSession::ClientSession()
    : requestLink{[this](const NetworkProtocol::Message& message) { SendTo(serverAddress, message); },
                  [this](const std::string& line) { log(line); }},
      townRequests(MaximumPendingTownRequests, requestLink,
                   [](std::uint32_t sequence, const NetworkProtocol::TownRequest& request) -> NetworkProtocol::Message
                   { return NetworkProtocol::TownRequestPacket{sequence, request}; }),
      gunReloads(MaximumPendingGunReloads, requestLink,
                 [](std::uint32_t sequence, const std::uint32_t& weapons) -> NetworkProtocol::Message
                 { return NetworkProtocol::GunReloadRequestPacket{sequence, weapons}; }),
      dialogRequests(MaximumPendingDialogRequests, requestLink,
                     [](std::uint32_t sequence, const NetworkProtocol::Dialog& dialog) -> NetworkProtocol::Message
                     { return NetworkProtocol::DialogPacket{sequence, dialog}; }),
      voteCasts(MaximumPendingVoteCasts, requestLink,
                [](std::uint32_t sequence, const VoteCast& voteCast) -> NetworkProtocol::Message
                { return NetworkProtocol::VoteCastPacket{sequence, voteCast}; }),
      inventoryChanges(MaximumPendingInventoryChanges, requestLink,
                       [](std::uint32_t sequence, const NetworkProtocol::InventoryChange& change) -> NetworkProtocol::Message
                       { return NetworkProtocol::InventoryChangePacket{sequence, change}; }),
      townDeals(MaximumPendingTownDeals, requestLink, &ClientSession::MakeTownDeal)
{
}

NetworkProtocol::Message ClientSession::MakeTownDeal(std::uint32_t sequence, const NetworkProtocol::TownDeal& deal)
{
    switch (deal.kind)
    {
    case NetworkProtocol::TownDealKind::WindowOpen:
        return NetworkProtocol::TradeWindowOpenPacket{sequence, deal};
    case NetworkProtocol::TownDealKind::WindowMove:
        return NetworkProtocol::TradeWindowMovePacket{sequence, deal};
    case NetworkProtocol::TownDealKind::WindowCancel:
        return NetworkProtocol::TradeWindowCancelPacket{sequence, deal};
    case NetworkProtocol::TownDealKind::WindowDeal:
        return NetworkProtocol::TradeWindowDealPacket{sequence, deal};
    default:
        return NetworkProtocol::TownDealPacket{sequence, deal};
    }
}

std::vector<NetworkProtocol::TownDealResult> ClientSession::TakeTownDealResults()
{
    return std::exchange(connection.townDealResults, {});
}

void ClientSession::RequestTakeChests()
{
    if (!started || connection.takeWaiting)
    {
        return;
    }
    connection.takeWaiting = true;
    NetworkProtocol::TakeChestsPacket message;
    message.sequence = ++connection.takeSequence;
    SendTo(serverAddress, std::move(message));
}

std::optional<NetworkProtocol::TakeChestsResult> ClientSession::TakeTakeChestsResult()
{
    return std::exchange(connection.takeResult, std::nullopt);
}

ClientSession::JoinStep ClientSession::GetJoinStep() const
{
    if (connection.serverLost)
    {
        return JoinStep::ServerLost;
    }
    if (!connection.serverReachable || connection.serverLevelNumber == 0)
    {
        return JoinStep::Connecting;
    }
    if (connection.serverLevelName.empty())
    {
        return JoinStep::WaitingForLevel;
    }
    if (connection.admittedLevelNumber != connection.serverLevelNumber)
    {
        return JoinStep::WaitingToJoin;
    }
    if (connection.localLevelNumber != connection.serverLevelNumber)
    {
        return JoinStep::LoadingLevel;
    }
    return connection.spawned ? JoinStep::Playing : JoinStep::WaitingForPlace;
}

// client: the host plays another level: this game's level is not the host's.
void ClientSession::ApplyServerLevel(const std::string& newLevelName, std::uint32_t newLevelNumber)
{
    if (newLevelNumber == connection.serverLevelNumber)
    {
        return;
    }
    connection.serverLevelName = newLevelName;
    connection.serverLevelNumber = newLevelNumber;
    log(connection.serverLevelName.empty() ? std::string("the host plays no level") : "the host plays '" + connection.serverLevelName + "'");
    if (connection.localLevelNumber != 0)
    {
        connection.localLevelNumber = 0;
        connection.localReady = false;
        connection.spawned = false;
        connection.receivedSpawn.reset();
        ForgetServerWorld();
    }
    ReportStateChanged();
}

// client: the other trucks and the world vehicles of the host's level (the ones shown are removed)
void ClientSession::ForgetServerWorld()
{
    remotePlayers.clear();
    destroyedPlayers.clear();
    caravanDestroyed = false;
    // the ones shown are removed (the player names and characters the host sends again when this truck spawns)
    for (const auto& [objectId, vehicle] : serverWorld.worldVehicles)
    {
        connection.removedWorldVehicles.push_back({objectId, std::nullopt});
    }
    serverWorld = {};
    if (serverVotesHandler)
    {
        serverVotesHandler({});  // none shown until the host's come again
    }
}

void ClientSession::HandleMessage(const NetworkAddress& source, Message& message, double now)
{
    // here, not when decoded: a message after the server's names in its batch needs them handled
    if (prototypeRedirection.IsActive())
    {
        prototypeRedirection.ToLocal(message);
    }
    if (source != serverAddress || connection.serverLost)
    {
        return;  // clients only talk to the host, and not to one that went away (LoseServer)
    }
    if (!connection.serverReachable)
    {
        connection.serverReachable = true;
        log("connected to host " + serverAddress.ToString());
        ReportStateChanged();
    }

    // the server's level's messages (inLevel): another level's are dropped
    const bool inLevel = IsInServerLevel();
    const auto call = [](const auto& handler, const auto&... arguments)
    {
        if (handler)
        {
            handler(arguments...);
        }
    };
    using namespace NetworkProtocol;
    std::visit(
        Overloaded{
            [&](const WelcomePacket& packet) { HandleWelcome(packet); },
            [&](const LevelChangePacket& packet) { ApplyServerLevel(packet.levelName, packet.levelNumber); },
            [&](const JoinPacket& packet) { HandleJoin(packet); },
            [&](const SpawnPacket& packet) { HandleSpawn(packet); },
            [&](const StatePacket& packet) { HandleState(packet, now); },
            [&](const LeavePacket& packet) { HandleLeave(packet); },
            [&](const PrototypeNamesPacket& packet) { ReceivePrototypeNames(packet); },
            [&](const JoinRefusedPacket& packet)
            {
                connection.joinRefusal = packet.reason;
                log(packet.reason == JoinRefusal::Kicked   ? "the host removed this player (kicked)"
                    : packet.reason == JoinRefusal::Banned ? "the host refuses this player: it is banned there"
                    : packet.reason == JoinRefusal::Full   ? "the host refuses this player: the server is full"
                                                           : "the host refuses this nickname: another player plays with it");
            },
            [&](const PlayerNamePacket& packet) { HandlePlayerName(packet); },
            [&](const WorldVehiclesPacket& packet) { if (inLevel) { StoreWorldVehicles(packet, now); } },
            [&](const StaticAutoGunAimsPacket& packet) { if (inLevel) { call(staticAutoGunAimsHandler, packet); } },
            [&](const WorldVehicleSpawnPacket& packet) { if (inLevel) { StoreWorldVehicleSpawn(packet, now); } },
            [&](const WorldVehicleRemovedPacket& packet) { HandleWorldVehicleRemoved(packet); },
            [&](const WorldVehicleDestroyedPacket& packet) { HandleWorldVehicleDestroyed(packet); },
            [&](const PhysicsMovesPacket& packet) { HandlePhysicsMoves(packet, now); },
            [&](const AppearancePacket& packet) { HandleAppearance(packet); },
            [&](const PlayerHealthPacket& packet) { HandlePlayerHealth(packet); },
            [&](const GameTimePacket& packet) { HandleGameTime(packet); },
            [&](const WeatherPacket& packet) { if (inLevel) { StoreWeather(packet); } },
            [&](const RadarSettingsPacket& packet) { if (inLevel) { StoreRadar(packet); } },
            [&](const CaravanStatePacket& packet) { if (inLevel) { StoreCaravan(packet); } },
            [&](const SceneEventPacket& packet)
            {
                if (!packet.unreadable.empty())
                {
                    ReportDropped(source, std::format("message type {} (scene event {} of stream {}, skipped): {}",
                                                      static_cast<int>(MessageType::SceneEvent), packet.sequence,
                                                      packet.stream, packet.unreadable),
                                  now);
                }
                if (inLevel)
                {
                    StoreSceneEvent(packet);
                }
            },
            [&](const PlayerLivesPacket& packet) { if (inLevel) { StoreLives(packet); } },
            [&](const VoteStatePacket& packet) { if (inLevel) { StoreServerVotes(packet); } },
            [&](const AdminCommandPacket& packet)
            {
                if (AcceptAdminCommand(connection.serverAdminCommands, packet))  // the host sends only what is done here
                {
                    call(adminCommandHandler, packet.adminCommand);
                }
            },
            [&](const ServerStatsPacket& packet) { HandleServerStats(packet); },
            [&](const MessageBoxQuestionPacket& packet)
            { call(messageBoxQuestionHandler, MessageBoxQuestion{packet.sequence, packet.messageBoxId, packet.messageBoxPause}); },
            [&](const OwnInventoryPacket& packet) { HandleOwnInventory(packet); },
            [&](const PlayerRewardPacket& packet) { HandlePlayerReward(packet); },
            [&](const InventoryChangeResultPacket& packet)
            {
                if (inventoryChanges.Answer(packet.sequence))
                {
                    connection.inventoryChangeResults.push_back(packet.inventoryChangeResult);
                }
            },
            [&](const TakeChestsResultPacket& packet) { HandleTakeChestsResult(packet); },
            [&](const TownDealResultPacket& packet)
            {
                if (townDeals.Answer(packet.sequence))
                {
                    connection.townDealResults.push_back(packet.townDealResult);
                }
            },
            [&](const TownRequestAckPacket& packet)
            {
                if (std::optional<TownRequest> request = townRequests.Answer(packet.sequence))
                {
                    connection.townAnswers.push_back({std::move(*request), packet.allowed, packet.queued});
                }
            },
            [&](const GunReloadResultPacket& packet) { HandleGunReloadResult(packet); },
            [&](const DialogPacket& packet) { HandleDialogAnswer(packet); },
            [&](const ChatMessagePacket& packet) { HandleChat(packet); },
            [&](const VoiceFramePacket& packet)
            {
                if (inLevel && packet.playerId != localPlayerId)
                {
                    call(voiceFrameHandler, VoiceFrame{packet.playerId, packet.voiceChannels, packet.sequence, packet.voiceData});
                }
            },
            [&](const PersonalCutsceneEndPacket& packet) { call(personalCutsceneEndHandler, packet.number); },
            [&](const MoneyTransferResultPacket& packet) { call(moneyTransferResultHandler, packet); },
            [&](const GetUnstuckResultPacket& packet) { call(getUnstuckResultHandler, packet); },
            [&](const ShotResultsPacket& packet) { call(shotResultsHandler, packet); },
            [&](const LocationExitWaitPacket& packet) { call(locationExitWaitHandler, packet.present, packet.total); },
            [&](const AfkPlayersPacket& packet) { StoreAfk(packet); },
            [&](const AdminTruckStatesPacket& packet) { StoreAdminTruckStates(packet); },
            [&](const NavPointPacket& packet) { call(navPointHandler, packet.playerId, packet); },
            [&](const MapCellsPacket& packet) { call(mapCellsHandler, ServerPlayerId, packet); },
            [&](const TownPricesPacket& packet) { call(townPricesHandler, ServerPlayerId, packet); },
            [](const auto&) {},  // what only the server gets
        },
        message);
}

void ClientSession::HandleWelcome(const NetworkProtocol::WelcomePacket& packet)
{
    if (localPlayerId != packet.playerId)
    {
        localPlayerId = packet.playerId;
        connection.serverAdminCommands.lastReceivedNumber = 0;  // a new connection: the host counts from 1
        log("host assigned player id " + std::to_string(localPlayerId));
    }
    if (connection.localAdmin != packet.admin)
    {
        connection.localAdmin = packet.admin;
        log(connection.localAdmin ? "this player is an admin" : "this player is not an admin");
    }
    if (connection.localHostRole != packet.hostRole)
    {
        connection.localHostRole = packet.hostRole;
        log(connection.localHostRole ? "this player has the host role" : "this player does not have the host role");
        ReportStateChanged();
    }
    connection.serverCinematicSkipMode = packet.cinematicSkip;
    if (connection.serverVoiceChatMode != packet.voiceChatMode || connection.serverLocalVoiceDistance != packet.localVoiceDistance)
    {
        connection.serverVoiceChatMode = packet.voiceChatMode;
        connection.serverLocalVoiceDistance = packet.localVoiceDistance;
        ReportStateChanged();
    }
    if (connection.serverSyncInspector != packet.syncInspector)
    {
        connection.serverSyncInspector = packet.syncInspector;
        ReportStateChanged();
    }
    ApplyServerLevel(packet.levelName, packet.levelNumber);
}

void ClientSession::HandleJoin(const NetworkProtocol::JoinPacket& packet)
{
    ApplyServerLevel(packet.levelName, packet.levelNumber);  // it may come before the LevelChange
    if (connection.admittedLevelNumber != packet.levelNumber && !packet.levelName.empty())
    {
        connection.admittedLevelNumber = packet.levelNumber;
        connection.admittedLevelHeld = packet.levelHeld;
        log(packet.levelHeld ? "the host lets this player in (its lobby)" : "the host lets this player in");
        ReportStateChanged();
    }
}

void ClientSession::HandleSpawn(const NetworkProtocol::SpawnPacket& packet)
{
    // the first truck in the level, a new one after the own was destroyed (RequestRespawn), or a
    // newer one replacing it (an admin's truck change: the host counts every truck)
    if (packet.playerId == localPlayerId && packet.levelNumber == connection.localLevelNumber &&
        connection.localLevelNumber == connection.serverLevelNumber && connection.localReady &&
        (!connection.spawned || serverWorld.respawnRequested || packet.life > connection.localLife) && packet.life != connection.localLife)
    {
        connection.receivedSpawn = SpawnOrder();
        connection.receivedSpawn->position = packet.position;
        connection.receivedSpawn->rotation = packet.rotation;
        connection.receivedSpawn->camera = packet.camera;
        connection.receivedSpawn->life = packet.life;
        connection.receivedSpawn->money = packet.money;
        connection.receivedSpawn->townName = packet.townName;
        if (!packet.objectData.empty())
        {
            // (not decoded: the client's TakePlace refuses the spawn)
            connection.receivedSpawn->serializedTruck = ObjectXmlCodec::Decode(packet.objectData).value_or(std::string());
        }
        ReportStateChanged();
    }
}

void ClientSession::HandleState(const NetworkProtocol::StatePacket& packet, double now)
{
    if (IsInServerLevel() && packet.playerId != localPlayerId && !IsPlayerDestroyed(packet.playerId))
    {
        StoreState(packet.playerId, packet, now);
    }
    else if (connection.spawned && packet.playerId == localPlayerId && serverDrivenOwnTruckHandler)
    {
        serverDrivenOwnTruckHandler(packet.vehicle);  // only a host-driven truck's own State comes back
    }
}

void ClientSession::HandleLeave(const NetworkProtocol::LeavePacket& packet)
{
    if (packet.playerId == NetworkProtocol::ServerPlayerId)
    {
        LoseServer(true);  // the host left the game (its Stop)
        return;
    }
    serverWorld.playerNames.erase(packet.playerId);
    serverWorld.playerCharacters.erase(packet.playerId);
    serverWorld.earlyAppearances.erase(packet.playerId);
    if (remotePlayers.erase(packet.playerId) > 0)
    {
        log("player " + std::to_string(packet.playerId) + " left");
    }
}

void ClientSession::HandlePlayerName(const NetworkProtocol::PlayerNamePacket& packet)
{
    if (auto& name = serverWorld.playerNames[packet.playerId]; name != packet.playerName)
    {
        name = packet.playerName;
        log("player " + std::to_string(packet.playerId) + " is '" + name + "'");
        ReportStateChanged();
    }
    if (const PlayerCharacter character{packet.characterModel, packet.characterSkin, packet.characterCfg};
        serverWorld.playerCharacters[packet.playerId] != character)
    {
        serverWorld.playerCharacters[packet.playerId] = character;
        ReportStateChanged();
    }
}

void ClientSession::HandleWorldVehicleRemoved(const NetworkProtocol::WorldVehicleRemovedPacket& packet)
{
    if (IsInServerLevel())
    {
        serverWorld.removedWorldVehicleIds.insert(packet.objectId);
    }
    if (const auto vehicle = serverWorld.worldVehicles.find(packet.objectId); IsInServerLevel() && vehicle != serverWorld.worldVehicles.end())
    {
        connection.removedWorldVehicles.push_back({packet.objectId, vehicle->second.destroyed
                                                             ? std::optional<WorldVehicleSnapshot>(vehicle->second.snapshot)
                                                             : std::nullopt});
        serverWorld.worldVehicles.erase(vehicle);
    }
}

void ClientSession::HandleWorldVehicleDestroyed(const NetworkProtocol::WorldVehicleDestroyedPacket& packet)
{
    // its last snapshot says so (its copy is destroyed by it), whatever snapshots were lost
    if (const auto vehicle = serverWorld.worldVehicles.find(packet.objectId); IsInServerLevel() && vehicle != serverWorld.worldVehicles.end())
    {
        vehicle->second.destroyed = true;
        vehicle->second.snapshot.vehicle.health = 0.0f;
        vehicle->second.snapshot.lastDamageSource = packet.damageSource;
        vehicle->second.snapshot.deathKind = packet.deathKind;
    }
}

void ClientSession::HandlePhysicsMoves(const NetworkProtocol::PhysicsMovesPacket& packet, double now)
{
    if (IsInServerLevel())
    {
        const double time = PlaceSentTime(connection.physicsClockOffset, connection.physicsClockArrival < 0.0, packet.stateTime, now,
                                          connection.physicsClockArrival);
        connection.physicsClockArrival = now;
        for (const PhysicsMove& move : packet.physicsMoves)
        {
            if (connection.receivedPhysicsMoves.size() < MaximumReceivedPhysicsMoves)
            {
                connection.receivedPhysicsMoves.push_back({packet.sequence, time, move});
            }
        }
    }
}

void ClientSession::HandleAppearance(const NetworkProtocol::AppearancePacket& packet)
{
    if (IsInServerLevel())  // (another level's: dropped)
    {
        if (packet.appearanceSubject == NetworkProtocol::AppearanceSubject::World ||
            packet.playerId != localPlayerId)
        {
            StoreAppearance(packet);
        }
        else if (connection.spawned && connection.ownAppearance != packet.appearance)  // (before: its spawn brings it)
        {
            connection.ownAppearance = packet.appearance;  // the own truck's, as the host has it
            ++connection.ownAppearanceVersion;
        }
    }
}

void ClientSession::HandlePlayerHealth(const NetworkProtocol::PlayerHealthPacket& packet)
{
    // the newest only
    if (connection.spawned && packet.playerId == localPlayerId &&
        (!serverWorld.healthReport || IsNewerSequence(packet.sequence, serverWorld.healthSequence)))
    {
        serverWorld.healthReport = ServerHealthReport{packet.health, packet.healing, packet.fuel,
                                            packet.weaponsAmmunition, packet.lastShot};
        serverWorld.healthSequence = packet.sequence;
        ++serverHealthVersion;
    }
}

void ClientSession::HandleGameTime(const NetworkProtocol::GameTimePacket& packet)
{
    if (IsInServerLevel())  // (another level's: dropped)
    {
        // the newest only (a big jump backwards: the host started counting again)
        if (IsNewerSequence(packet.sequence, serverWorld.gameTimeSequence))
        {
            serverWorld.gameTimeSequence = packet.sequence;
            if (serverGameTimeHandler)
            {
                serverGameTimeHandler(packet.gameTime);
            }
        }
    }
}

void ClientSession::HandleServerStats(const NetworkProtocol::ServerStatsPacket& packet)
{
    connection.serverTicksPerSecond = packet.ticksPerSecond;
    connection.serverViewExposed = packet.serverViewExposed;
    connection.serverPlayerPings.clear();
    for (const NetworkProtocol::PlayerPing& ping : packet.playerPings)
    {
        connection.serverPlayerPings[ping.playerId] = ping.milliseconds / 1000.0;
    }
}

void ClientSession::HandleOwnInventory(const NetworkProtocol::OwnInventoryPacket& packet)
{
    if (IsNewerSequence(packet.sequence, connection.appliedOwnInventorySequence))
    {
        // a newer one replaces one not in the truck yet; answered once in it (AcknowledgeOwnInventory)
        connection.ownInventorySequence = packet.sequence;
        connection.ownInventory = packet.inventory;
        connection.ownInventoryObjects = packet.objects;
    }
}

void ClientSession::HandlePlayerReward(const NetworkProtocol::PlayerRewardPacket& packet)
{
    if (packet.sequence == connection.appliedRewards + 1)
    {
        ++connection.appliedRewards;
        if (connection.spawned && rewardHandler)
        {
            rewardHandler(packet.money);
        }
        else
        {
            connection.receivedRewards.push_back(packet.money);
        }
    }
}

void ClientSession::HandleTakeChestsResult(const NetworkProtocol::TakeChestsResultPacket& packet)
{
    if (connection.takeWaiting && packet.sequence == connection.takeSequence)
    {
        connection.takeWaiting = false;
        connection.takeResult = packet.takeResult;
    }
}

void ClientSession::HandleGunReloadResult(const NetworkProtocol::GunReloadResultPacket& packet)
{
    if (const std::optional<std::uint32_t> weapons = gunReloads.Answer(packet.sequence); weapons && gunReloadAnswerHandler)
    {
        gunReloadAnswerHandler({*weapons, packet.weapons & *weapons});
    }
}

void ClientSession::HandleDialogAnswer(const NetworkProtocol::DialogPacket& packet)
{
    if (packet.dialog.IsRequest())
    {
        return;  // a request is the server's to take
    }
    if (std::optional<NetworkProtocol::Dialog> request = dialogRequests.Answer(packet.sequence); request && dialogAnswerHandler)
    {
        dialogAnswerHandler({std::move(*request), packet.dialog});
    }
}

// In the host's order, each once (of the stream it has; one of an older stream is dropped). One this game could not
// read takes its place in the order and is skipped: the events after it go on.
void ClientSession::StoreSceneEvent(const NetworkProtocol::SceneEventPacket& message)
{
    if (message.stream != serverWorld.sceneStream)
    {
        serverWorld.sceneStream = message.stream;  // the host started a new stream for this game
        serverWorld.nextSceneSequence = 1;
        serverWorld.earlySceneEvents.clear();
    }
    if (message.sequence >= serverWorld.nextSceneSequence)
    {
        serverWorld.earlySceneEvents.try_emplace(message.sequence, message.unreadable.empty()
                                                                       ? std::optional<SceneEvent>(message.sceneEvent)
                                                                       : std::nullopt);
    }
    for (auto next = serverWorld.earlySceneEvents.begin(); next != serverWorld.earlySceneEvents.end() && next->first == serverWorld.nextSceneSequence;
         next = serverWorld.earlySceneEvents.erase(next))
    {
        if (next->second)
        {
            serverWorld.receivedSceneEvents.push_back(std::move(*next->second));
        }
        ++serverWorld.nextSceneSequence;
    }
}

// The newest (a big jump backwards: the host started counting again).
void ClientSession::StoreWeather(const NetworkProtocol::WeatherPacket& message)
{
    if (IsNewerSequence(message.sequence, serverWorld.weatherSequence))
    {
        serverWorld.weather = message.weather;
        serverWorld.dayTime = message.dayTime;
        serverWorld.weatherSequence = message.sequence;
        if (serverWeatherHandler)
        {
            serverWeatherHandler();
        }
    }
}

// The newest, for the radar handler (a big jump backwards: the host started counting again).
void ClientSession::StoreRadar(const NetworkProtocol::RadarSettingsPacket& message)
{
    if (IsNewerSequence(message.sequence, serverWorld.radarSequence))
    {
        serverWorld.radarSequence = message.sequence;
        if (serverRadarHandler)
        {
            serverRadarHandler(message.radar);
        }
    }
}

// The newest, for the caravan handler (a big jump backwards: the host started counting again).
void ClientSession::StoreCaravan(const NetworkProtocol::CaravanStatePacket& message)
{
    if (IsNewerSequence(message.sequence, serverWorld.caravanSequence))
    {
        serverWorld.caravanSequence = message.sequence;
        if (serverCaravanHandler)
        {
            serverCaravanHandler(message.caravan);
        }
    }
}

// True when it is new or changed.
bool ClientSession::StoreAppearance(const NetworkProtocol::AppearancePacket& message)
{
    if (message.appearanceSubject == NetworkProtocol::AppearanceSubject::World)
    {
        if (serverWorld.removedWorldVehicleIds.contains(message.objectId))
        {
            return false;  // gone already
        }
        RemoteWorldVehicle& vehicle = serverWorld.worldVehicles[message.objectId];
        if (vehicle.appearanceVersion == 0 || vehicle.appearance != message.appearance)
        {
            vehicle.appearance = message.appearance;
            ++vehicle.appearanceVersion;
            return true;
        }
        return false;
    }
    const auto player = remotePlayers.find(message.playerId);
    if (player == remotePlayers.end())
    {
        serverWorld.earlyAppearances[message.playerId] = message.appearance;  // its first State creates the player
        return true;
    }
    if (player->second.appearanceVersion == 0 || player->second.appearance != message.appearance)
    {
        player->second.appearance = message.appearance;
        ++player->second.appearanceVersion;
        return true;
    }
    return false;
}

void ClientSession::StoreWorldVehicles(const NetworkProtocol::WorldVehiclesPacket& message, double now)
{
    const double stateTime = PlaceSentTime(connection.serverClockOffset, connection.serverClockArrival < 0.0, message.stateTime, now, connection.serverClockArrival);
    connection.serverClockArrival = now;
    for (const WorldVehicleSnapshot& snapshot : message.worldVehicles)
    {
        if (serverWorld.removedWorldVehicleIds.contains(snapshot.objectId))
        {
            continue;  // sent before its removal, arrived after it
        }
        auto [entry, inserted] = serverWorld.worldVehicles.try_emplace(snapshot.objectId);
        RemoteWorldVehicle& vehicle = entry->second;
        if (!inserted && !IsNewerSequence(message.sequence, vehicle.lastSequence))
        {
            continue;  // older than the newest one received
        }
        // a vehicle the host said died stays so: a snapshot from before its death keeps its death
        const SharedVehicleReference deathSource = vehicle.snapshot.lastDamageSource;
        const std::uint8_t deathKind = vehicle.snapshot.deathKind;
        vehicle.snapshot = snapshot;
        if (vehicle.destroyed && snapshot.vehicle.health > 0.0f)
        {
            vehicle.snapshot.vehicle.health = 0.0f;
            vehicle.snapshot.lastDamageSource = deathSource;
            vehicle.snapshot.deathKind = deathKind;
        }
        vehicle.destroyed = vehicle.destroyed || snapshot.vehicle.health <= 0.0f;
        vehicle.lastSequence = message.sequence;
        vehicle.lastStateTime = now;
        vehicle.stateTime = stateTime;
        vehicle.serverStateTime = message.stateTime;
        if (vehicle.firstStateTime < 0.0)
        {
            vehicle.firstStateTime = now;
        }
    }
}

// The copy is made from it (WorldVehiclesManager). A state that came before it (unreliable, the spawn's resent) is
// newer than the spawn's: it stays; else the spawn's state is the first one. Its appearance counts as an Appearance
// (one that came after it, a change, is newer: kept).
void ClientSession::StoreWorldVehicleSpawn(const NetworkProtocol::WorldVehicleSpawnPacket& message, double now)
{
    RemoteWorldVehicle& vehicle = serverWorld.worldVehicles[message.vehicle.objectId];
    vehicle.spawned = true;
    if (vehicle.firstStateTime < 0.0)
    {
        vehicle.snapshot = message.vehicle;
        vehicle.destroyed = vehicle.destroyed || message.vehicle.vehicle.health <= 0.0f;
        vehicle.firstStateTime = now;
        vehicle.lastStateTime = now;
        vehicle.stateTime = now;
    }
    if (vehicle.appearanceVersion == 0)
    {
        vehicle.appearance = message.appearance;
        ++vehicle.appearanceVersion;
    }
}

std::vector<SceneEvent> ClientSession::TakeSceneEvents()
{
    std::vector<SceneEvent> taken;
    taken.swap(serverWorld.receivedSceneEvents);
    return taken;
}

std::vector<RemovedWorldVehicle> ClientSession::TakeRemovedWorldVehicles()
{
    std::vector<RemovedWorldVehicle> removed;
    removed.swap(connection.removedWorldVehicles);
    return removed;
}

std::vector<ReceivedPhysicsMove> ClientSession::TakePhysicsMoves(PhysicsMove::Kind kind)
{
    std::vector<ReceivedPhysicsMove> taken;
    std::erase_if(connection.receivedPhysicsMoves,
                  [&](const ReceivedPhysicsMove& received)
                  {
                      if (received.move.kind != kind)
                      {
                          return false;
                      }
                      taken.push_back(received);
                      return true;
                  });
    return taken;
}

void ClientSession::RequestGameTime()
{
    if (!started || !connection.spawned)
    {
        return;  // (a truck's spawn brings the host's game time)
    }
    // until a newer GameTime than it has arrives
    NetworkProtocol::GameTimeRequestPacket message;
    message.playerId = localPlayerId;
    message.sequence = serverWorld.gameTimeSequence;
    SendTo(serverAddress, std::move(message));
}

void ClientSession::SendLocalVehicle(const VehicleSnapshot* localVehicle)
{
    // the host has no truck; a client's is not (yet) at its place in the host's level, or a wreck
    // (the others watch theirs)
    if (!connection.spawned || IsLocalPlayerDestroyed() || localVehicle == nullptr)
    {
        return;
    }
    NetworkProtocol::StatePacket state;
    state.playerId = localPlayerId;
    state.sequence = ++connection.localSequence;
    state.vehicle = *localVehicle;
    state.vehicle.fuel = -1.0f;  // the host counts them (its puppet's), the client's word is not taken
    state.vehicle.weaponsAmmunition.clear();
    state.healing = localHealing;
    state.camera = connection.localCamera;
    state.stateTime = static_cast<std::uint32_t>(lastUpdateTime * 1000.0);
    SendTo(serverAddress, state, Delivery::Unreliable);
}

void ClientSession::SendHello()
{
    NetworkProtocol::HelloPacket hello;
    hello.playerName = localPlayerName;
    hello.levelName = connection.localLevelNumber != 0 ? connection.serverLevelName : std::string();
    hello.levelNumber = connection.localLevelNumber;
    hello.ready = connection.localReady;
    hello.respawn = serverWorld.respawnRequested;
    hello.hostRoleKey = hostRoleKey;
    hello.characterModel = localCharacter.model;
    hello.characterSkin = static_cast<std::uint8_t>(localCharacter.skin);
    hello.characterCfg = static_cast<std::uint16_t>(localCharacter.cfg);
    SendTo(serverAddress, hello);
}

// client: the host's list is complete: the redirection for this connection.
void ClientSession::ReceivePrototypeNames(const NetworkProtocol::PrototypeNamesPacket& packet)
{
    if (packet.firstId != connection.serverPrototypeNames.size())
    {
        log("prototypes: a part of the host's list came out of order: no redirection");
        connection.serverPrototypeNames.clear();
        return;
    }
    connection.serverPrototypeNames.insert(connection.serverPrototypeNames.end(), packet.names.begin(), packet.names.end());
    if (!packet.complete)
    {
        return;
    }
    std::vector<std::string> serverNames = std::exchange(connection.serverPrototypeNames, std::vector<std::string>());
    std::vector<std::string> localNames = prototypeNamesSource ? prototypeNamesSource() : std::vector<std::string>();
    if (localNames.empty())
    {
        log("prototypes: this game's list is not known: ids are used as the host sends them");
    }
    else if (prototypeRedirectionEnabled)
    {
        prototypeRedirection.Build(std::move(serverNames), std::move(localNames), log);
    }
    else if (serverNames != localNames)
    {
        log("prototypes: the host's list differs from this game's and prototype-redirection is off: "
            "items may show as other items, and deals with them may be refused");
    }
}

// client: the host left the game or went silent: its world goes, and this session is done with it
// (the player goes back to the menu: a new Connect starts again).
void ClientSession::LoseServer(bool closedConnection, NetworkTransport::Failure failure)
{
    if (connection.serverLost)
    {
        return;
    }
    connection.serverReachable = false;
    connection.serverLost = true;
    connection.serverClosedConnection = closedConnection;
    connection.serverFailure = failure;
    ForgetServerWorld();
    connection.spawned = false;
    connection.receivedSpawn.reset();
    connection.serverAdminCommands = AdminCommandChannel();  // a host that comes back counts from 1
    connection.takeWaiting = false;  // a host that comes back does not know the press
    transport->Disconnect(serverAddress);
    log((closedConnection ? "the host closed the connection: " : "lost the host (no answer): ") +
        serverAddress.ToString());
    ReportStateChanged();
}

// ---- away from the game (AFK) -------------------------------------------------------------

void ClientSession::ReportActivity(double now)
{
    if (!started || localPlayerId == NetworkProtocol::UnassignedPlayerId ||
        (now - connection.lastActivityReport < ActivityReportSeconds && !IsPlayerAfk(localPlayerId)))
    {
        return;
    }
    connection.lastActivityReport = now;
    SendTo(serverAddress, NetworkProtocol::PlayerActivityPacket{});
}

// client: unreliable, so a lost one is followed by the next within a second
void ClientSession::ReportSceneProgress(double now)
{
    const std::uint32_t seen = serverWorld.nextSceneSequence - 1;
    if (!IsConnected() || (seen == connection.reportedSceneEvents && serverWorld.sceneStream == connection.reportedSceneStream &&
                           now - connection.sceneProgressTime < SceneProgressReportSeconds))
    {
        return;
    }
    NetworkProtocol::SceneProgressPacket progress;
    progress.stream = serverWorld.sceneStream;
    progress.seenSceneEvents = seen;
    SendTo(serverAddress, progress, Delivery::Unreliable);
    connection.reportedSceneStream = serverWorld.sceneStream;
    connection.reportedSceneEvents = seen;
    connection.sceneProgressTime = now;
}

void ClientSession::StoreAfk(const NetworkProtocol::AfkPlayersPacket& message)
{
    if (!IsNewerSequence(message.sequence, connection.afkSequence))
    {
        return;
    }
    connection.afkSequence = message.sequence;
    afkTrucksProtected = message.protectedTrucks;
    const std::set<PlayerId> before = std::exchange(afkPlayers, std::set<PlayerId>(message.afkPlayerIds.begin(), message.afkPlayerIds.end()));
    for (const PlayerId playerId : afkPlayers)
    {
        if (!before.contains(playerId) && afkHandler)
        {
            afkHandler(playerId, true);
        }
    }
    for (const PlayerId playerId : before)
    {
        if (!afkPlayers.contains(playerId) && afkHandler)
        {
            afkHandler(playerId, false);
        }
    }
}

// The newest (the sequence starts again with each session, Session::Begin).
void ClientSession::StoreAdminTruckStates(const NetworkProtocol::AdminTruckStatesPacket& message)
{
    if (!IsNewerSequence(message.sequence, adminTruckStatesSequence))
    {
        return;
    }
    adminTruckStatesSequence = message.sequence;
    invinciblePlayers = std::set<PlayerId>(message.invinciblePlayerIds.begin(), message.invinciblePlayerIds.end());
    noCollisionPlayers = std::set<PlayerId>(message.noCollisionPlayerIds.begin(), message.noCollisionPlayerIds.end());
    if (adminTruckStatesHandler)
    {
        adminTruckStatesHandler();
    }
}
