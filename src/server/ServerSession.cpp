// ServerSession.cpp

#include "server/ServerSession.h"

#include "network/ObjectXmlCodec.h"
#include "network/Overloaded.h"

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <format>
#include <span>
#include <utility>
#include <vector>

using NetworkProtocol::Message;
using NetworkProtocol::MessageType;

namespace
{
    // The game an admin command is done in: the host decides health, fuel and shells and runs the
    // world vehicles (the bots); a player's truck moves in its own game, its money is there; a
    // team (belong) is set on every game's copy of the vehicle.
    enum class AdminCommandPlace
    {
        Host,
        TargetPlayer,
        EveryGame,
    };

    AdminCommandPlace GetAdminCommandPlace(const NetworkProtocol::AdminCommand& command)
    {
        switch (command.action)
        {
        case NetworkProtocol::AdminAction::Teleport:
            return command.target.kind == SharedVehicleReference::Kind::Player ? AdminCommandPlace::TargetPlayer
                                                                               : AdminCommandPlace::Host;
        case NetworkProtocol::AdminAction::SetMoney:
            return AdminCommandPlace::TargetPlayer;
        case NetworkProtocol::AdminAction::SetSide:
            return AdminCommandPlace::EveryGame;
        default:
            return AdminCommandPlace::Host;
        }
    }

    // The rates of a client's messages that the server sends on to others (RateLimit: so many a second, so many at
    // once), far above what a player does: chat lines,
    constexpr double ChatLinesPerSecond = 2.0;
    constexpr double ChatLinesBurst = 10.0;
    // map squares (its game tells each one its truck drives into; a spawn or a teleport shows a few dozen at once),
    constexpr double MapSquaresPerSecond = 20.0;
    constexpr double MapSquaresBurst = 400.0;
    // nav points and town prices (a click on the level map; a town left),
    constexpr double MapMarksPerSecond = 2.0;
    constexpr double MapMarksBurst = 10.0;
    // game time requests (its clock jumped: a script, a cutscene's end, a pause; each answer goes to every client).
    constexpr double GameTimeRequestsPerSecond = 1.0;
    constexpr double GameTimeRequestsBurst = 5.0;
    // Connections the transport takes besides the players': the ones that have not sent their Hello yet, and the ones
    // whose Hello is refused (the server is full, a nickname taken) until they are closed.
    constexpr std::size_t ConnectionSlack = 4;
}

void ServerSession::Start(std::size_t newMaximumPlayers, NetworkTransport& newTransport, LogFunction newLog)
{
    Stop();
    maximumPlayers = std::clamp<std::size_t>(newMaximumPlayers, 2, MaximumPlayers);
    clients.clear();
    // a new server counts the trucks from 1 again (a client still running from another session would take its first
    // Spawn for the truck it already had, the same life), and its scene streams differ from the ones before
    hosting = {};
    hosting.lastSceneStream = static_cast<std::uint32_t>(std::chrono::system_clock::now().time_since_epoch().count());
    newTransport.SetIncomingLimit(maximumPlayers + ConnectionSlack);
    Begin(newTransport, std::move(newLog), NetworkProtocol::ServerPlayerId);
}

void ServerSession::UpdateRole(double now, [[maybe_unused]] const VehicleSnapshot* localVehicle)
{
    UpdateCaravan();
    UpdateAfk(now);
    UpdateBehind(now);
}

void ServerSession::SendLeave()
{
    NetworkProtocol::LeavePacket leave;
    leave.playerId = localPlayerId;
    SendToAllClients(leave, NetworkProtocol::UnassignedPlayerId, false);
}

// The client closed it, or it went silent, or the transport closed it (its send buffer full, a new connection from
// its address): that client is gone.
void ServerSession::OnConnectionClosed(const NetworkTransport::Closed& closed)
{
    for (const auto& [clientId, connection] : clients)
    {
        if (connection.address == closed.peer)
        {
            RemoveClient(clientId, closed.byPeer ? "left the game" : "timed out", !closed.byPeer, true);
            return;
        }
    }
}

bool ServerSession::SendAdminCommand(NetworkProtocol::AdminCommand command)
{
    if (!started)
    {
        return false;
    }
    command.adminPlayerId = NetworkProtocol::ServerPlayerId;
    RouteAdminCommand(command);
    return true;
}

std::optional<double> ServerSession::GetPing(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return started && client != clients.end() ? transport->GetPing(client->second.address) : std::nullopt;
}

std::vector<PlayerId> ServerSession::GetPlayerIds() const
{
    std::set<PlayerId> playerIds;
    if (!started)
    {
        return {};
    }
    for (const auto& [playerId, player] : remotePlayers)
    {
        playerIds.insert(playerId);
    }
    for (const NetworkProtocol::DestroyedPlayer& destroyed : destroyedPlayers)
    {
        playerIds.insert(destroyed.playerId);
    }
    for (const auto& [clientId, connection] : clients)
    {
        playerIds.insert(clientId);
    }
    return {playerIds.begin(), playerIds.end()};
}

std::string ServerSession::GetPlayerName(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? client->second.playerName : std::string();
}

Session::PlayerCharacter ServerSession::GetPlayerCharacter(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? client->second.character : PlayerCharacter();
}

void ServerSession::SetServerDriven(PlayerId playerId, bool driven)
{
    if (driven)
    {
        hosting.serverDrivenPlayers.insert(playerId);
    }
    else
    {
        hosting.serverDrivenPlayers.erase(playerId);
    }
}

void ServerSession::SetLevel(const std::string& newLevelName)
{
    levelName = newLevelName.substr(0, NetworkProtocol::MaximumLevelNameLength);
    ++levelNumber;
    if (!started)
    {
        return;
    }
    // everybody starts the level with a truck (the host its own, the clients when they get a place)
    if (!destroyedPlayers.empty() || caravanDestroyed)
    {
        destroyedPlayers.clear();
        caravanDestroyed = false;
        ++hosting.livesSequence;
    }
    // every client loads it again: their trucks and the world vehicles of the level before are gone
    remotePlayers.clear();
    hosting.worldAppearances.clear();
    hosting.worldSpawns.clear();
    for (auto& [clientId, connection] : clients)
    {
        SetClientWaiting(clientId, connection);
    }
    NetworkProtocol::LevelChangePacket levelChange;
    levelChange.levelName = levelName;
    levelChange.levelNumber = levelNumber;
    SendToAllClients(levelChange, NetworkProtocol::UnassignedPlayerId, false);
    if (!clients.empty())
    {
        log(levelName.empty() ? std::string("no level: the clients wait") : "the clients load '" + levelName + "'");
    }
}

// The clients pick makes a waiting player of (nothing: not waiting), in the order they joined.
template <class Pick>
std::vector<WaitingPlayer> ServerSession::CollectWaiting(Pick pick) const
{
    if (!started || levelName.empty())
    {
        return {};
    }
    std::vector<std::pair<std::uint32_t, WaitingPlayer>> waiting;
    for (const auto& [clientId, connection] : clients)
    {
        if (std::optional<WaitingPlayer> player = pick(clientId, connection))
        {
            waiting.emplace_back(connection.joinOrder, std::move(*player));
        }
    }
    std::ranges::sort(waiting, {}, &std::pair<std::uint32_t, WaitingPlayer>::first);
    std::vector<WaitingPlayer> players;
    players.reserve(waiting.size());
    for (auto& [order, player] : waiting)
    {
        players.push_back(std::move(player));
    }
    return players;
}

std::vector<WaitingPlayer> ServerSession::GetPlayersWaitingToJoin() const
{
    return CollectWaiting([this](PlayerId clientId, const ClientConnection& connection) -> std::optional<WaitingPlayer>
    {
        if (connection.joinState == JoinState::Waiting && connection.admittedLevelNumber != levelNumber)
        {
            return WaitingPlayer{clientId, connection.playerName};
        }
        return std::nullopt;
    });
}

void ServerSession::AdmitPlayer(PlayerId playerId)
{
    const auto client = clients.find(playerId);
    if (!started || levelName.empty() || client == clients.end() ||
        client->second.admittedLevelNumber == levelNumber)
    {
        return;
    }
    ClientConnection& connection = client->second;
    connection.admittedLevelNumber = levelNumber;
    SendTo(connection.address, MakeJoin());  // until its Hello has the level
    log("player " + std::to_string(playerId) + " ('" + connection.playerName + "') may join: it loads '" + levelName + "'");
}

NetworkProtocol::JoinPacket ServerSession::MakeJoin() const
{
    NetworkProtocol::JoinPacket join;
    join.levelName = levelName;
    join.levelNumber = levelNumber;
    join.levelHeld = levelHeld;
    return join;
}

bool ServerSession::IsAnyTruckComing() const
{
    return std::ranges::any_of(clients, [](const auto& client)
    { return client.second.joinState == JoinState::InLevel || client.second.joinState == JoinState::SpawnSent; });
}

std::vector<WaitingPlayer> ServerSession::GetPlayersWaitingForPlace() const
{
    return CollectWaiting([](PlayerId clientId, const ClientConnection& connection) -> std::optional<WaitingPlayer>
    {
        if (connection.joinState == JoinState::InLevel)
        {
            return WaitingPlayer{clientId, connection.playerName};
        }
        if (connection.joinState == JoinState::Playing && connection.respawnRequested && !connection.respawnSpawnSent)
        {
            return WaitingPlayer{clientId, connection.playerName, true};  // a respawn
        }
        return std::nullopt;
    });
}

void ServerSession::SendSpawn(PlayerId playerId, const SpawnOrder& spawn)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || client->second.joinState == JoinState::Waiting ||
        (client->second.joinState == JoinState::Playing && !client->second.respawnRequested))
    {
        return;  // not in the level yet, or its truck plays
    }
    PutSpawn(playerId, client->second, spawn);
}

bool ServerSession::SendTruckChange(PlayerId playerId, const SpawnOrder& spawn)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || client->second.joinState != JoinState::Playing ||
        client->second.respawnRequested || IsPlayerDestroyed(playerId))
    {
        return false;
    }
    PutSpawn(playerId, client->second, spawn);
    return true;
}

void ServerSession::PutSpawn(PlayerId playerId, ClientConnection& connection, const SpawnOrder& spawn)
{
    connection.spawn = NetworkProtocol::SpawnPacket();
    connection.spawn.playerId = playerId;
    connection.spawn.levelNumber = levelNumber;
    connection.spawn.position = spawn.position;
    connection.spawn.rotation = spawn.rotation;
    connection.spawn.camera = spawn.camera;
    connection.moveCheck.Send(spawn.position, lastUpdateTime);
    connection.truckPrototype = spawn.prototypeName;  // the host decides its truck
    connection.truckSupplies = TruckSupplies();       // the serialized truck's own (its puppet counts them)
    connection.serializedTruck = spawn.serializedTruck;  // ... and the truck itself
    connection.spawn.objectData = ObjectXmlCodec::Encode(spawn.serializedTruck);
    connection.truckHealth = -1.0f;                   // sent again for the new truck
    connection.spawn.life = ++hosting.playerLives[playerId];  // a new truck
    connection.spawn.money = spawn.money >= 0 ? spawn.money : connection.money;
    connection.money = connection.spawn.money;
    connection.spawn.townName = spawn.townName;
    if (radarSource)
    {
        if (const std::optional<RadarSettings> current = radarSource())
        {
            SetRadar(*current);
        }
    }
    if (connection.joinState != JoinState::Playing)
    {
        connection.joinState = JoinState::SpawnSent;
    }
    else if (connection.respawnRequested)
    {
        connection.respawnSpawnSent = true;  // it plays on, its first State brings the new truck
    }
    // else a truck change: it plays on, its States are of the new truck once its game took it
    SendTo(connection.address, connection.spawn);  // until its first State
}

// a client's truck spawned (it plays): it gets the names of the clients already playing,
// and they get its name.
void ServerSession::QueuePlayerNames(PlayerId spawnedPlayerId)
{
    const ClientConnection& spawnedClient = clients.at(spawnedPlayerId);
    for (const auto& [clientId, connection] : clients)
    {
        if (clientId != spawnedPlayerId && GetsWorld(connection))
        {
            PutPlayerName(spawnedClient, clientId);
            PutPlayerName(connection, spawnedPlayerId);
        }
    }
}

void ServerSession::PutPlayerName(const ClientConnection& connection, PlayerId playerId)
{
    NetworkProtocol::PlayerNamePacket name;
    name.playerId = playerId;
    name.playerName = GetPlayerName(playerId);
    const PlayerCharacter character = GetPlayerCharacter(playerId);
    name.characterModel = character.model;
    name.characterSkin = static_cast<std::uint8_t>(character.skin);
    name.characterCfg = static_cast<std::uint16_t>(character.cfg);
    SendTo(connection.address, std::move(name));
}

// The client is not in the host's level with a truck: it gets nothing of the
// game until its next place; the others forget its truck.
void ServerSession::SetClientWaiting(PlayerId playerId, ClientConnection& connection)
{
    if (connection.joinState != JoinState::Waiting && remotePlayers.count(playerId) > 0)
    {
        ForgetRemotePlayer(playerId);
        NetworkProtocol::LeavePacket leave;
        leave.playerId = playerId;
        SendToAllClients(leave, playerId);
    }
    connection.joinState = JoinState::Waiting;
    connection.ready = false;
    ForgetDestroyedPlayer(playerId);  // it gets a new truck with its place
    connection.respawnRequested = false;
    connection.respawnSpawnSent = false;
    // it forgets the world with the level and gets all of it again in the next (EnterLevel): the
    // scene events and chat lines in a new stream, numbered from 1 again
    connection.sceneStream = ++hosting.lastSceneStream;
    connection.nextSceneSequence = 1;
    connection.cutsceneEndSequence = 0;
    connection.seenSceneEvents = 0;
    connection.unseenSceneEvents.clear();
    connection.statesHeldUntil = 0;
    connection.nextChatSequence = 1;
}

NetworkProtocol::WelcomePacket ServerSession::MakeWelcome(PlayerId playerId) const
{
    NetworkProtocol::WelcomePacket welcome;
    welcome.playerId = playerId;
    welcome.levelName = levelName;
    welcome.levelNumber = levelNumber;
    welcome.hostRole = playerId == GetHostRolePlayerId();
    welcome.admin = allPlayersAdmins || welcome.hostRole;
    welcome.cinematicSkip = cinematicSkipMode;
    welcome.voiceChatMode = voiceChatMode;
    welcome.syncInspector = syncInspector;
    welcome.localVoiceDistance = localVoiceDistance;
    return welcome;
}

// ---- trucks' lives ----------------------------------------------------------------------------

void ServerSession::SetPlayerDestroyed(PlayerId playerId, const SharedVehicleReference& damageSource,
                                                     std::uint8_t deathKind)
{
    if (!started || IsPlayerDestroyed(playerId))
    {
        return;
    }
    const auto client = clients.find(playerId);
    if (client == clients.end() || client->second.joinState != JoinState::Playing)
    {
        return;
    }
    client->second.respawnRequested = false;
    client->second.respawnSpawnSent = false;
    // not into the co-op save as it is now: its record before stays (where it respawns)
    remotePlayers.erase(playerId);
    destroyedPlayers.push_back({playerId, hosting.playerLives[playerId], damageSource, deathKind});  // (counted by its Spawn)
    ShareLives();
    log("player " + std::to_string(playerId) + "'s truck is destroyed");
}

bool ServerSession::IsInLevel(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() && GetsWorld(client->second);
}

// that player's truck is not destroyed: a new one, or the player is gone.
void ServerSession::ForgetDestroyedPlayer(PlayerId playerId)
{
    if (std::erase_if(destroyedPlayers, [playerId](const NetworkProtocol::DestroyedPlayer& destroyed)
                      { return destroyed.playerId == playerId; }) > 0)
    {
        ShareLives();
    }
}

// the caravan is destroyed once a client in its level had a truck there and no client has
// one (or is about to get one); it stays so until the next level.
void ServerSession::UpdateCaravan()
{
    if (caravanDestroyed || levelName.empty() || destroyedPlayers.empty())
    {
        return;
    }
    for (const auto& [clientId, connection] : clients)
    {
        if ((connection.joinState == JoinState::SpawnSent || connection.joinState == JoinState::Playing) &&
            (!IsPlayerDestroyed(clientId) || connection.respawnSpawnSent))
        {
            return;  // a teammate lives
        }
    }
    caravanDestroyed = true;
    for (auto& [clientId, connection] : clients)
    {
        connection.respawnRequested = false;
    }
    ShareLives();
    log("every player's truck is destroyed: the caravan is destroyed");
}

void ServerSession::ShareLives()
{
    ++hosting.livesSequence;
    ReportStateChanged();
    SendToWorldClients(MakeLives());
}

// the destroyed players as they are now (a newer list replaces one waiting)
NetworkProtocol::PlayerLivesPacket ServerSession::MakeLives() const
{
    NetworkProtocol::PlayerLivesPacket lives;
    lives.sequence = hosting.livesSequence;
    lives.destroyedPlayers = destroyedPlayers;
    lives.caravanDestroyed = caravanDestroyed;
    return lives;
}

void ServerSession::SetRadar(const RadarSettings& newRadar)
{
    if (!started || hosting.radar == newRadar)
    {
        return;
    }
    hosting.radar = newRadar;
    ++hosting.radarSequence;
    SendToWorldClients(MakeRadar());
}

NetworkProtocol::RadarSettingsPacket ServerSession::MakeRadar() const
{
    NetworkProtocol::RadarSettingsPacket message;
    message.sequence = hosting.radarSequence;
    message.radar = *hosting.radar;
    return message;
}

void ServerSession::SetCaravan(const CaravanState& newCaravan)
{
    if (!started || hosting.caravan == newCaravan)
    {
        return;
    }
    hosting.caravan = newCaravan;
    ++hosting.caravanSequence;
    SendToWorldClients(MakeCaravan());
}

NetworkProtocol::CaravanStatePacket ServerSession::MakeCaravan() const
{
    NetworkProtocol::CaravanStatePacket message;
    message.sequence = hosting.caravanSequence;
    message.caravan = *hosting.caravan;
    return message;
}

std::vector<ReceivedTownRequest> ServerSession::TakeTownRequests()
{
    std::vector<ReceivedTownRequest> taken;
    taken.swap(hosting.townRequests);
    return taken;
}

void ServerSession::AnswerTownRequest(PlayerId playerId, std::uint32_t sequence, bool allowed,
                                                    bool queued)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || !client->second.townRequests.IsNewest(sequence))
    {
        return;
    }
    NetworkProtocol::TownRequestAckPacket answer;
    answer.sequence = sequence;
    answer.allowed = allowed;
    answer.queued = queued;
    SendTo(client->second.address, answer);
}

void ServerSession::AnswerGunReload(PlayerId playerId, std::uint32_t sequence, std::uint32_t refusedWeapons)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || !client->second.gunReloads.IsNewest(sequence))
    {
        return;
    }
    NetworkProtocol::GunReloadResultPacket answer;
    answer.sequence = sequence;
    answer.weapons = refusedWeapons;
    SendTo(client->second.address, answer);
}

// ---- votes ------------------------------------------------------------------------------

void ServerSession::SetClientVotes(PlayerId playerId, std::vector<SharedVote> votes)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || client->second.votes == votes)
    {
        return;
    }
    ClientConnection& connection = client->second;
    connection.votes = std::move(votes);
    ++connection.votesSequence;
    if (GetsWorld(connection))
    {
        PutVotes(connection);
    }
}

// the client's votes as they are now, numbered, with the newest VoteCast taken from it (a
// newer state replaces one waiting).
void ServerSession::PutVotes(const ClientConnection& connection)
{
    NetworkProtocol::VoteStatePacket message;
    message.sequence = connection.votesSequence;
    message.castSequence = connection.voteCasts.taken;
    message.votes = connection.votes;
    if (message.votes.size() > NetworkProtocol::MaximumVotes)
    {
        message.votes.erase(message.votes.begin(),
                            message.votes.end() - static_cast<std::ptrdiff_t>(NetworkProtocol::MaximumVotes));
    }
    SendTo(connection.address, std::move(message));
}

void ServerSession::SendNavPointTo(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint)
{
    const auto client = clients.find(playerId);
    // in the host's level: one that joins gets them before its truck (its level's load is behind it)
    if (started && client != clients.end() && client->second.joinState != JoinState::Waiting)
    {
        SendTo(client->second.address, navPoint);
    }
}

void ServerSession::SendShotResultsTo(PlayerId playerId, const NetworkProtocol::ShotResultsPacket& results)
{
    const auto client = clients.find(playerId);
    if (started && client != clients.end() && client->second.joinState == JoinState::Playing)
    {
        SendTo(client->second.address, results);
    }
}

void ServerSession::SendMapCellsTo(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells)
{
    const auto client = clients.find(playerId);
    // in the host's level: one that joins gets them before its truck (its level's load is behind it)
    if (started && client != clients.end() && client->second.joinState != JoinState::Waiting)
    {
        SendTo(client->second.address, mapCells);
    }
}

void ServerSession::SendTownPricesTo(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices)
{
    const auto client = clients.find(playerId);
    // in the host's level: one that joins gets them before its truck, as the explored map
    if (started && client != clients.end() && client->second.joinState != JoinState::Waiting)
    {
        SendTo(client->second.address, townPrices);
    }
}

void ServerSession::HoldStatesUntilSceneSeen(PlayerId playerId, double now)
{
    if (const auto client = clients.find(playerId); client != clients.end())
    {
        client->second.statesHeldUntil = client->second.nextSceneSequence;
        client->second.statesHeldSince = now;
    }
}

bool ServerSession::TransferMoney(PlayerId fromPlayerId, PlayerId toPlayerId, std::int32_t amount)
{
    const auto from = clients.find(fromPlayerId);
    const auto to = clients.find(toPlayerId);
    const std::optional<std::int32_t> fromMoney = GetPlayerMoney(fromPlayerId);
    const bool done = from != clients.end() && to != clients.end() && fromPlayerId != toPlayerId &&
                      to->second.joinState == JoinState::Playing && amount > 0 && fromMoney && *fromMoney >= amount;
    log("money: player " + std::to_string(fromPlayerId) + " gives " + std::to_string(amount) + " to player " +
        std::to_string(toPlayerId) + (done ? "" : ": refused (" + (fromMoney ? std::to_string(*fromMoney) : "unknown") + " money)"));
    NetworkProtocol::MoneyTransferResultPacket result;
    result.fromPlayerId = fromPlayerId;
    result.toPlayerId = toPlayerId;
    result.amount = amount;
    result.done = done;
    if (done)
    {
        GiveReward(fromPlayerId, -amount);
        GiveReward(toPlayerId, amount);
        if (moneyTransferredHandler)
        {
            moneyTransferredHandler(fromPlayerId, toPlayerId, amount);
        }
    }
    if (from != clients.end())
    {
        SendTo(from->second.address, result);
    }
    return done;
}

void ServerSession::SendGetUnstuckResultTo(PlayerId playerId, const NetworkProtocol::GetUnstuckResultPacket& result)
{
    const auto client = clients.find(playerId);
    if (started && client != clients.end() && client->second.joinState == JoinState::Playing)
    {
        client->second.moveCheck.Send(result.position, lastUpdateTime);
        SendTo(client->second.address, result);
    }
}

void ServerSession::AnswerDialog(PlayerId playerId, std::uint32_t sequence,
                                                   NetworkProtocol::Dialog answer)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end() || !client->second.dialogs.IsNewest(sequence))
    {
        return;
    }
    SendTo(client->second.address, NetworkProtocol::DialogPacket{sequence, std::move(answer)});
}

// a client's voice to the players that hear it, each told on which of the channels it
// hears it: the other members of its caravan (Caravan), the other playing clients whose trucks
// are within the local voice distance of its truck (Local). Only the channels the mode allows.
void ServerSession::RelayVoiceFrame(PlayerId playerId, const ClientConnection& connection,
                                                  const NetworkProtocol::VoiceFramePacket& message)
{
    const std::uint8_t channels = message.voiceChannels & NetworkProtocol::GetAllowedVoiceChannels(voiceChatMode);
    if (channels == 0 || connection.joinState != JoinState::Playing)
    {
        return;
    }
    const auto isMember = [this](PlayerId member) {
        return hosting.caravan &&
               std::find(hosting.caravan->memberIds.begin(), hosting.caravan->memberIds.end(), member) != hosting.caravan->memberIds.end();
    };
    const bool toCaravan = (channels & NetworkProtocol::VoiceChannels::Caravan) != 0 && isMember(playerId);
    const auto speaker = remotePlayers.find(playerId);
    const bool toNear = (channels & NetworkProtocol::VoiceChannels::Local) != 0 && speaker != remotePlayers.end() &&
                        speaker->second.hasVehicle;
    NetworkProtocol::VoiceFramePacket relayed = message;
    relayed.playerId = playerId;
    for (const auto& [clientId, client] : clients)
    {
        if (clientId == playerId || !GetsWorld(client))
        {
            continue;
        }
        relayed.voiceChannels = 0;
        if (toCaravan && isMember(clientId))
        {
            relayed.voiceChannels |= NetworkProtocol::VoiceChannels::Caravan;
        }
        const auto listener = remotePlayers.find(clientId);
        if (toNear && listener != remotePlayers.end() && listener->second.hasVehicle &&
            (listener->second.vehicle.position - speaker->second.vehicle.position).Length() <= localVoiceDistance)
        {
            relayed.voiceChannels |= NetworkProtocol::VoiceChannels::Local;
        }
        if (relayed.voiceChannels != 0)
        {
            SendTo(client.address, relayed, Delivery::Unreliable);
        }
    }
}

// that player's line to every playing client but its writer.
void ServerSession::QueueChatLine(PlayerId playerId, const std::string& text)
{
    for (auto& [clientId, connection] : clients)
    {
        if (clientId == playerId || !GetsWorld(connection))
        {
            continue;
        }
        NetworkProtocol::ChatMessagePacket message;
        message.stream = connection.sceneStream;
        message.sequence = connection.nextChatSequence++;
        message.playerId = playerId;
        message.chatText = text;
        SendTo(connection.address, std::move(message));
    }
}

// a client's line (the next of its stream): taken and sent on to the others. One above the rate is taken (its next
// line follows it) and dropped.
void ServerSession::HandleChat(PlayerId playerId, ClientConnection& connection,
                               const NetworkProtocol::ChatMessagePacket& message, double now)
{
    if (message.stream != connection.chatStream)
    {
        connection.chatStream = message.stream;  // the client started again: it counts from 1
        connection.chatReceivedSequence = 0;
    }
    if (message.sequence == connection.chatReceivedSequence + 1)
    {
        connection.chatReceivedSequence = message.sequence;
        if (!Throttle(playerId, connection.chatLimit, now, ChatLinesPerSecond, ChatLinesBurst, 1.0, "chat lines"))
        {
            return;
        }
        const std::string text = SanitizeChatText(message.chatText);  // its game may not have
        if (text.starts_with('/') && chatCommandHandler)
        {
            chatCommandHandler(playerId, text);  // a command for the server: no line for the others
        }
        else if (!text.empty())
        {
            QueueChatLine(playerId, text);
            if (chatHandler)
            {
                chatHandler({playerId, text});
            }
        }
    }
}

// ---- admins and ping --------------------------------------------------------------------------

void ServerSession::SetAllPlayersAdmins(bool newAllPlayersAdmins)
{
    allPlayersAdmins = newAllPlayersAdmins;
}

void ServerSession::SendServerStats(float ticksPerSecond,
                                                  const std::function<bool(PlayerId)>& serverViewExposedTo)
{
    if (!started)
    {
        return;
    }
    NetworkProtocol::ServerStatsPacket message;
    message.ticksPerSecond = ticksPerSecond;
    for (const auto& [clientId, connection] : clients)
    {
        if (const std::optional<double> ping = transport->GetPing(connection.address))
        {
            message.playerPings.push_back({clientId, static_cast<std::uint32_t>(*ping * 1000.0)});
        }
    }
    for (const auto& [clientId, connection] : clients)
    {
        if (allPlayersAdmins || clientId == hosting.hostRolePlayerId)  // (its Welcome's admin)
        {
            message.serverViewExposed = serverViewExposedTo && serverViewExposedTo(clientId);
            SendTo(connection.address, message, Delivery::Unreliable);
        }
    }
}

std::uint32_t ServerSession::AskMessageBox(PlayerId playerId, std::int32_t messageId, bool pause)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end())
    {
        return 0;
    }
    NetworkProtocol::MessageBoxQuestionPacket message;
    message.sequence = ++hosting.messageBoxQuestion;
    message.messageBoxId = messageId;
    message.messageBoxPause = pause;
    hosting.messageBoxQuestions[hosting.messageBoxQuestion] = {playerId, std::nullopt};
    SendTo(client->second.address, message);
    return hosting.messageBoxQuestion;
}

std::optional<std::int32_t> ServerSession::GetMessageBoxAnswer(std::uint32_t question) const
{
    const auto open = hosting.messageBoxQuestions.find(question);
    return open != hosting.messageBoxQuestions.end() ? open->second.answer : std::nullopt;
}

// an admin's command is done here and / or sent to the clients it concerns
// (GetAdminCommandPlace).
void ServerSession::RouteAdminCommand(const NetworkProtocol::AdminCommand& command)
{
    if (command.action == NetworkProtocol::AdminAction::SetInvincible ||
        command.action == NetworkProtocol::AdminAction::SetNoCollision)
    {
        SetAdminTruckState(command);
        return;
    }
    const AdminCommandPlace place = GetAdminCommandPlace(command);
    const PlayerId targetPlayerId = command.GetTargetPlayerId();
    if (place != AdminCommandPlace::TargetPlayer)
    {
        if (adminCommandHandler)
        {
            adminCommandHandler(command);
        }
    }
    if (place == AdminCommandPlace::EveryGame)
    {
        for (auto& [clientId, connection] : clients)
        {
            QueueAdminCommand(connection.adminCommands, connection.address, command);
        }
    }
    else if (place == AdminCommandPlace::TargetPlayer)
    {
        const auto client = clients.find(targetPlayerId);
        if (client == clients.end())
        {
            log("admin command for player " + std::to_string(targetPlayerId) + ": no such player");
            return;
        }
        if (command.action == NetworkProtocol::AdminAction::SetMoney)
        {
            client->second.money = command.GetMoney();
        }
        if (command.action == NetworkProtocol::AdminAction::Teleport)
        {
            client->second.moveCheck.Send(command.position, lastUpdateTime);
        }
        QueueAdminCommand(client->second.adminCommands, client->second.address, command);
    }
}

std::optional<std::int32_t> ServerSession::GetPlayerMoney(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    if (client == clients.end() || client->second.money < 0)
    {
        return std::nullopt;
    }
    return client->second.money;
}

void ServerSession::GiveInventory(PlayerId playerId, std::vector<NetworkProtocol::InventoryItem> inventory,
                                                std::vector<NetworkProtocol::SerializedItem> objects)
{
    const auto client = clients.find(playerId);
    if (client == clients.end())
    {
        return;
    }
    ClientConnection& connection = client->second;
    NetworkProtocol::OwnInventoryPacket message;
    message.sequence = ++connection.givenInventorySequence;
    message.inventory = std::move(inventory);
    message.objects = std::move(objects);
    // until the client's truck has it (OwnInventoryApplied): IsGivingInventory
    SendTo(connection.address, std::move(message));
}

bool ServerSession::IsGivingInventory(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() &&
           client->second.appliedInventorySequence != client->second.givenInventorySequence;
}

void ServerSession::GiveReward(PlayerId playerId, std::int32_t money)
{
    const auto client = clients.find(playerId);
    if (client == clients.end() || money == 0)
    {
        return;
    }
    AddPlayerMoney(playerId, money);
    ClientConnection& connection = client->second;
    NetworkProtocol::PlayerRewardPacket message;
    message.sequence = ++connection.rewardSequence;
    message.money = money;
    SendTo(connection.address, std::move(message));
}

std::vector<InventoryChangeRequest> ServerSession::TakeInventoryChanges()
{
    return std::exchange(hosting.inventoryChanges, {});
}

void ServerSession::AnswerInventoryChange(const InventoryChangeRequest& request,
                                                        const NetworkProtocol::InventoryChangeResult& result)
{
    const auto client = clients.find(request.playerId);
    if (client == clients.end() || !client->second.inventoryChanges.IsNewest(request.sequence))
    {
        return;
    }
    NetworkProtocol::InventoryChangeResultPacket message;
    message.sequence = request.sequence;
    message.inventoryChangeResult = result;
    SendTo(client->second.address, message);
}

void ServerSession::AnswerTownDeal(const TownDealRequest& request,
                                                 const NetworkProtocol::TownDealResult& result)
{
    const auto client = clients.find(request.playerId);
    if (client == clients.end() || !client->second.townDeals.IsNewest(request.sequence))
    {
        return;
    }
    NetworkProtocol::TownDealResultPacket message;
    message.sequence = request.sequence;
    message.townDealResult = result;
    SendTo(client->second.address, message);
}

void ServerSession::SetPlayerMoney(PlayerId playerId, std::int32_t money)
{
    const auto client = clients.find(playerId);
    if (client != clients.end() && money >= 0)
    {
        client->second.money = money;
    }
}

void ServerSession::AddPlayerMoney(PlayerId playerId, std::int32_t amount)
{
    const auto client = clients.find(playerId);
    if (client != clients.end() && client->second.money >= 0)
    {
        // (in 64 bits: the sum of two 32-bit amounts)
        client->second.money = static_cast<std::int32_t>(std::clamp<std::int64_t>(
            std::int64_t{client->second.money} + amount, 0, NetworkProtocol::MaximumMoney));
    }
}

std::vector<TakeChestsRequest> ServerSession::TakeTakeChestsRequests()
{
    return std::exchange(hosting.takeRequests, {});
}

void ServerSession::AnswerTakeChests(const TakeChestsRequest& request,
                                                   const NetworkProtocol::TakeChestsResult& result)
{
    const auto client = clients.find(request.playerId);
    if (client == clients.end() || !client->second.takes.IsNewest(request.sequence))
    {
        return;
    }
    NetworkProtocol::TakeChestsResultPacket message;
    message.sequence = request.sequence;
    message.takeResult = result;
    SendTo(client->second.address, message);
}

std::string ServerSession::RefuseHello(const NetworkAddress& address, const NetworkProtocol::HelloPacket& packet,
                                       PlayerId except)
{
    // its name as every game shows it: a Hello may hold any bytes, and every game gets this name
    const std::string playerName = CleanPlayerName(packet.playerName);
    const bool hostRoleKeyGiven = !hostRoleKey.empty() && packet.hostRoleKey == hostRoleKey;
    if (FindPlayerByName(playerName, except))  // another client plays with it
    {
        SendTo(address, NetworkProtocol::JoinRefusedPacket{NetworkProtocol::JoinRefusal::NicknameTaken});
        return "its nickname '" + playerName + "' is taken";
    }
    if (!hostRoleKeyGiven && banCheck && banCheck(playerName, address))
    {
        SendTo(address, NetworkProtocol::JoinRefusedPacket{NetworkProtocol::JoinRefusal::Banned});
        return "'" + playerName + "' is banned (banned.toml)";
    }
    return std::string();
}

void ServerSession::HandleHello(PlayerId playerId, ClientConnection& connection,
                                                    const NetworkProtocol::HelloPacket& packet)
{
    // a playing client's new name or the server's ban list may refuse it too
    if (const std::string refusal = RefuseHello(connection.address, packet, playerId); !refusal.empty())
    {
        RemoveClient(playerId, refusal);
        return;
    }
    const std::string playerName = CleanPlayerName(packet.playerName);
    const bool hostRoleKeyGiven = !hostRoleKey.empty() && packet.hostRoleKey == hostRoleKey;
    // the player that started this server (its key) has the host role, whenever it connects
    if (hosting.hostRolePlayerId == NetworkProtocol::UnassignedPlayerId && !hosting.hostRoleLeft && hostRoleKeyGiven)
    {
        hosting.hostRolePlayerId = playerId;
        log("player " + std::to_string(playerId) + " has the host role (it hosted the co-op)");
        SendTo(connection.address, MakeWelcome(playerId));
        ReportStateChanged();
    }
    if (connection.playerName != playerName)
    {
        connection.playerName = playerName;
        ReportStateChanged();
        log("player " + std::to_string(playerId) + " is '" + connection.playerName + "'");
    }
    if (const PlayerCharacter character{packet.characterModel, packet.characterSkin, packet.characterCfg};
        connection.character != character)
    {
        connection.character = character;
        ReportStateChanged();
        log("player " + std::to_string(playerId) + "'s character is '" + packet.characterModel + "' skin " +
            std::to_string(packet.characterSkin) + " cfg " + std::to_string(packet.characterCfg));
    }
    if (connection.joinState != JoinState::Waiting && packet.levelNumber != levelNumber)
    {
        SetClientWaiting(playerId, connection);  // it loaded another level
    }
    connection.levelNumber = packet.levelNumber;
    connection.ready = packet.ready;
    if (packet.respawn && connection.joinState == JoinState::Playing && !connection.respawnRequested &&
        !caravanDestroyed && IsPlayerDestroyed(playerId))
    {
        connection.respawnRequested = true;
        connection.joinOrder = hosting.nextJoinOrder++;  // in the spawn queue with the joining players
        ReportStateChanged();
        log("player " + std::to_string(playerId) + " ('" + connection.playerName + "') waits for a new truck");
    }
    if ((connection.joinState == JoinState::InLevel || connection.joinState == JoinState::SpawnSent) &&
        !(connection.ready && connection.levelNumber == levelNumber))
    {
        connection.joinState = JoinState::Waiting;  // out of the level: the world and a place again later
    }
    if (connection.joinState == JoinState::Waiting && connection.ready && connection.levelNumber == levelNumber &&
        connection.admittedLevelNumber == levelNumber && !levelName.empty())
    {
        EnterLevel(playerId, connection);
    }
}

void ServerSession::HandleState(PlayerId playerId, ClientConnection& connection,
                                                    const NetworkProtocol::StatePacket& packet, double now)
{
    if (connection.joinState == JoinState::Waiting || connection.joinState == JoinState::InLevel)
    {
        return;  // from its level before: the LevelChange is on its way
    }
    if (connection.joinState == JoinState::SpawnSent)
    {
        connection.joinState = JoinState::Playing;  // the world it has since it is in the level
        connection.lastActivity = now;               // a truck of its own just spawned
        ReportStateChanged();
        log("player " + std::to_string(playerId) + " ('" + connection.playerName + "') plays in '" + levelName + "'");
    }
    if (IsPlayerDestroyed(playerId))
    {
        if (!connection.respawnSpawnSent || packet.vehicle.health <= 0.0f)
        {
            return;  // its destroyed truck: the new one has not arrived
        }
        ForgetDestroyedPlayer(playerId);
        connection.respawnRequested = false;
        connection.respawnSpawnSent = false;
        log("player " + std::to_string(playerId) + " ('" + connection.playerName + "') plays again");
    }
    if (connection.seenSceneEvents < connection.statesHeldUntil && now - connection.statesHeldSince < StatesHoldSeconds)
    {
        return;  // made before its game ran the host's script that moved its truck
    }
    NetworkProtocol::StatePacket relayed = packet;
    relayed.playerId = playerId;
    const bool serverDriven = hosting.serverDrivenPlayers.contains(playerId);
    const std::optional<ServerTruck> serverTruck = serverTruckReader ? serverTruckReader(playerId) : std::nullopt;
    const float allowedSpeed = TruckMoveCheck::AllowedSpeed(serverTruck ? serverTruck->topSpeed : 0.0f);
    if (serverTruckReader && !serverDriven &&
        !connection.moveCheck.Take(packet.vehicle.position, now, allowedSpeed,
                                   serverTruck ? std::optional<Vector3>(serverTruck->position) : std::nullopt))
    {
        RefuseMove(playerId, connection, packet.vehicle.position, serverTruck, now);
        return;
    }
    // its puppet's speed (what a ram of it does) and the other games' copies' at most the allowed one
    if (const float speed = relayed.vehicle.linearVelocity.Length(); allowedSpeed > 0.0f && speed > allowedSpeed)
    {
        relayed.vehicle.linearVelocity = relayed.vehicle.linearVelocity * (allowedSpeed / speed);
    }
    if (const std::optional<VehicleSnapshot> truck =
            serverDriven && serverDrivenTruckReader ? serverDrivenTruckReader(playerId) : std::nullopt)
    {
        const float health = relayed.vehicle.health;
        relayed.vehicle = *truck;  // where the host's town drives it, not its word
        relayed.vehicle.health = health;
        relayed.vehicle.firingWeapons = 0;
    }
    if (!connection.truckPrototype.empty())
    {
        relayed.vehicle.prototypeName = connection.truckPrototype;  // the host's, not its word
    }
    relayed.vehicle.fuel = connection.truckSupplies.fuel;  // the host's count, never its word
    relayed.vehicle.weaponsAmmunition = connection.truckSupplies.weaponsAmmunition;
    connection.recentVelocities.push_back({now, relayed.vehicle.linearVelocity});
    while (now - connection.recentVelocities.front().time > RecentVelocitySeconds)
    {
        connection.recentVelocities.pop_front();
    }
    StoreState(playerId, relayed, now);
    // a host-driven truck's own game gets the host's word too
    SendToAllClients(relayed, serverDriven ? NetworkProtocol::UnassignedPlayerId : playerId, true, Delivery::Unreliable);
}

std::deque<ServerSession::TimedVelocity> ServerSession::GetRecentVelocities(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? client->second.recentVelocities : std::deque<TimedVelocity>();
}

// a State at a place the client's truck cannot have got to: not taken (its puppet stops where it
// is, as for a silent client); its game is sent back to the puppet as an admin's teleport would send it
void ServerSession::RefuseMove(PlayerId playerId, ClientConnection& connection, const Vector3& place,
                                             const std::optional<ServerTruck>& serverTruck, double now)
{
    constexpr double MoveCorrectionSeconds = 1.0;
    ++connection.refusedMoves;
    if (now - connection.lastMoveCorrection < MoveCorrectionSeconds)
    {
        return;
    }
    connection.lastMoveCorrection = now;
    const Vector3 taken = connection.moveCheck.taken.value_or(place);
    log(std::format("player {} ('{}'): {} State(s) refused, its truck at ({:.1f}, {:.1f}) cannot have got there from "
                    "({:.1f}, {:.1f}) (top speed {:.1f} m/s){}",
                    playerId, connection.playerName, connection.refusedMoves, place.x, place.z, taken.x, taken.z,
                    serverTruck ? serverTruck->topSpeed : 0.0f, serverTruck ? ": sent back to its truck here" : ""));
    connection.refusedMoves = 0;
    if (serverTruck)
    {
        NetworkProtocol::AdminCommand command;
        command.action = NetworkProtocol::AdminAction::Teleport;
        command.target = {SharedVehicleReference::Kind::Player, playerId};
        command.position = serverTruck->position;
        command.adminPlayerId = NetworkProtocol::ServerPlayerId;
        RouteAdminCommand(command);
    }
}

void ServerSession::HandleTownRequest(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::TownRequestPacket& packet)
{
    if (connection.townRequests.TakeNext(packet.sequence))
    {
        hosting.townRequests.push_back({playerId, packet.sequence, packet.townRequest});
    }
}

void ServerSession::HandleGunReload(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::GunReloadRequestPacket& packet)
{
    if (connection.gunReloads.TakeNext(packet.sequence) && gunReloadHandler)
    {
        gunReloadHandler({playerId, packet.sequence, packet.weapons});
    }
}

void ServerSession::HandleDialogRequest(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::DialogPacket& packet)
{
    if (packet.dialog.IsRequest() && connection.dialogs.TakeNext(packet.sequence) && dialogRequestHandler)
    {
        dialogRequestHandler({playerId, packet.sequence, packet.dialog});
    }
}

void ServerSession::HandleVoteCast(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::VoteCastPacket& packet)
{
    // the next one is taken; its answer is the next VoteState
    if (GetsWorld(connection) && connection.voteCasts.TakeNext(packet.sequence))
    {
        if (voteCastHandler)
        {
            voteCastHandler({playerId, packet.voteCast});  // may change this client's votes
        }
        ++connection.votesSequence;  // it answers the cast, even if the votes stay
        PutVotes(connection);
    }
}

void ServerSession::HandleAdminCommand(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::AdminCommandPacket& packet)
{
    if (!AcceptAdminCommand(connection.adminCommands, packet))
    {
        return;
    }
    if (!allPlayersAdmins && playerId != GetHostRolePlayerId())
    {
        log("player " + std::to_string(playerId) + " ('" + connection.playerName +
            "') is not an admin: its command is refused");
        return;
    }
    NetworkProtocol::AdminCommand command = packet.adminCommand;
    command.adminPlayerId = playerId;
    RouteAdminCommand(command);
}

void ServerSession::HandleTakeChests(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::TakeChestsPacket& packet)
{
    if (connection.takes.TakeNext(packet.sequence))  // a new press: the game answers it
    {
        hosting.takeRequests.push_back({playerId, packet.sequence});
    }
}

void ServerSession::HandleInventoryChange(PlayerId playerId, ClientConnection& connection,
    const NetworkProtocol::InventoryChangePacket& packet)
{
    if (connection.inventoryChanges.TakeNext(packet.sequence))  // the next one: the game does it
    {
        hosting.inventoryChanges.push_back({playerId, packet.sequence, packet.inventoryChange});
    }
}

// A TownDeal or one of the exchange window's steps: they share the TownDeal numbers.
void ServerSession::HandleTownDealStep(PlayerId playerId, ClientConnection& connection, std::uint32_t sequence,
                                       const NetworkProtocol::TownDeal& deal)
{
    if (!connection.townDeals.TakeNext(sequence))
    {
        return;
    }
    if (townDealHandler)
    {
        townDealHandler({playerId, sequence, deal});  // may answer it
    }
}

// Its clock jumped: a new game time for it unless a newer one than it has is on its way (a copy of the same
// request); the others get it too.
void ServerSession::HandleGameTimeRequest(PlayerId playerId, ClientConnection& connection,
                                          const NetworkProtocol::GameTimeRequestPacket& packet, double now)
{
    if (GetsWorld(connection) && packet.sequence >= hosting.gameTimeSequence &&
        Throttle(playerId, connection.gameTimeLimit, now, GameTimeRequestsPerSecond, GameTimeRequestsBurst, 1.0,
                 "game time requests"))
    {
        ++hosting.gameTimeSequence;
        SendToWorldClients(MakeGameTime());
    }
}

void ServerSession::HandleCinematicSkip(PlayerId playerId, ClientConnection& connection,
                                        const NetworkProtocol::CinematicSkipPacket& packet)
{
    if (!GetsWorld(connection) || packet.sequence <= connection.cinematicSkipSequence)
    {
        return;
    }
    connection.cinematicSkipSequence = packet.sequence;
    // pressed before its game heard of the last cutscene's end: the press is about that one, not about the cutscene
    // that plays here now, which its game may not have reached yet
    if (packet.seenSceneEvents < connection.cutsceneEndSequence)
    {
        log("cinematic: player " + std::to_string(playerId) + "'s skip press does not count: it was made in a cutscene that ended");
    }
    else if (cinematicSkipHandler)
    {
        cinematicSkipHandler(playerId);
    }
}

void ServerSession::HandleMessageBoxAnswer(PlayerId playerId, const NetworkProtocol::MessageBoxAnswerPacket& packet)
{
    const auto open = hosting.messageBoxQuestions.find(packet.sequence);
    if (open != hosting.messageBoxQuestions.end() && open->second.playerId == playerId && !open->second.answer)
    {
        open->second.answer = packet.messageBoxAnswer;
        if (messageBoxAnswerHandler)
        {
            messageBoxAnswerHandler(packet.sequence, packet.messageBoxAnswer);
        }
    }
}

void ServerSession::HandleHostRoleCommand(PlayerId playerId, const NetworkProtocol::HostRoleCommandPacket& packet)
{
    if (playerId != hosting.hostRolePlayerId)
    {
        log("player " + std::to_string(playerId) + " has no host role: its host command is refused");
    }
    else if (hostRoleCommandHandler)
    {
        hostRoleCommandHandler({packet.hostRoleCommand, packet.saveName, packet.saveDescription, packet.quickSave});
    }
}

void ServerSession::HandleMessage(const NetworkAddress& source, Message& message, double now)
{
    // Clients are identified by their address; the id inside their messages is only used
    // to notice a client that missed its Welcome.
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    for (auto& [clientId, connection] : clients)
    {
        if (connection.address == source)
        {
            playerId = clientId;
            break;
        }
    }
    if (std::holds_alternative<NetworkProtocol::LeavePacket>(message))
    {
        if (playerId != NetworkProtocol::UnassignedPlayerId)
        {
            RemoveClient(playerId, "left the game");
        }
        return;
    }

    if (playerId == NetworkProtocol::UnassignedPlayerId)
    {
        // A client's first message is its Hello (the transport drops what a client removed here had sent before its
        // connection was closed): a connection that sends anything else first is closed.
        const auto* const hello = std::get_if<NetworkProtocol::HelloPacket>(&message);
        if (hello == nullptr)
        {
            log("refused " + source.ToString() + ": its first message is no Hello");
            transport->Disconnect(source);
            return;
        }
        // refused before it is a client: the others hear nothing of it
        if (const std::string refusal = RefuseHello(source, *hello, NetworkProtocol::UnassignedPlayerId); !refusal.empty())
        {
            log("refused " + source.ToString() + ": " + refusal);
            transport->Disconnect(source);
            return;
        }
        playerId = RegisterClient(source);
        if (playerId == NetworkProtocol::UnassignedPlayerId)
        {
            return;  // full
        }
    }

    ClientConnection& connection = clients.at(playerId);
    // what only a playing client's game sends: its handler's when set
    const auto whenPlaying = [&connection](const auto& handler, const auto&... arguments)
    {
        if (connection.joinState == JoinState::Playing && handler)
        {
            handler(arguments...);
        }
    };
    using namespace NetworkProtocol;
    std::visit(
        Overloaded{
            [&](const PlayerActivityPacket&) { connection.lastActivity = now; },  // (an AFK player comes back on the next UpdateAfk)
            [&](const HelloPacket& packet) { HandleHello(playerId, connection, packet); },
            [&](const StatePacket& packet) { HandleState(playerId, connection, packet, now); },
            [&](const GameTimeRequestPacket& packet) { HandleGameTimeRequest(playerId, connection, packet, now); },
            [&](const CaravanLeaderPacket& packet)
            {
                if (packet.sequence > connection.leaderRequestSequence)
                {
                    connection.leaderRequestSequence = packet.sequence;
                    if (leaderChangeHandler)
                    {
                        leaderChangeHandler({playerId, packet.playerId});
                    }
                }
            },
            [&](const TownRequestPacket& packet) { HandleTownRequest(playerId, connection, packet); },
            [&](const GunReloadRequestPacket& packet) { HandleGunReload(playerId, connection, packet); },
            [&](const DialogPacket& packet) { HandleDialogRequest(playerId, connection, packet); },
            [&](const ChatMessagePacket& packet) { HandleChat(playerId, connection, packet, now); },
            [&](const VoiceFramePacket& packet) { RelayVoiceFrame(playerId, connection, packet); },
            [&](const VoteCastPacket& packet) { HandleVoteCast(playerId, connection, packet); },
            [&](const SceneProgressPacket& packet)
            {
                if (packet.stream == connection.sceneStream)
                {
                    connection.seenSceneEvents = std::max(connection.seenSceneEvents, packet.seenSceneEvents);
                }
            },
            [&](const GetUnstuckRequestPacket&) { whenPlaying(getUnstuckRequestHandler, playerId); },
            [&](const PersonalTriggerPacket& packet)
            { whenPlaying(personalTriggerHandler, playerId, packet.triggerName, packet.eventId); },
            [&](const PersonalCutsceneEndPacket& packet)
            { whenPlaying(personalCutsceneEndHandler, playerId, packet.number, packet.skipped); },
            [&](const MoneyTransferPacket& packet)
            {
                if (connection.joinState == JoinState::Playing)
                {
                    TransferMoney(playerId, packet.toPlayerId, packet.amount);
                }
            },
            [&](const CinematicSkipPacket& packet) { HandleCinematicSkip(playerId, connection, packet); },
            [&](const CinematicCopyEndedPacket& packet)
            {
                // about the cutscene that played before (its game had not heard of its end): not about this one
                if (GetsWorld(connection) && packet.seenSceneEvents >= connection.cutsceneEndSequence &&
                    cinematicCopyEndedHandler)
                {
                    cinematicCopyEndedHandler(playerId);
                }
            },
            [&](const MessageBoxAnswerPacket& packet) { HandleMessageBoxAnswer(playerId, packet); },
            // of the level it plays in: the server's (a made-up level would grow the server's game's map and save)
            [&](const NavPointPacket& packet)
            {
                if (IsServerLevel(packet.levelName) &&
                    Throttle(playerId, connection.mapMarksLimit, now, MapMarksPerSecond, MapMarksBurst, 1.0, "nav points"))
                {
                    whenPlaying(navPointHandler, playerId, packet);
                }
            },
            [&](const MapCellsPacket& packet)
            {
                if (IsServerLevel(packet.levelName) &&
                    Throttle(playerId, connection.mapCellsLimit, now, MapSquaresPerSecond, MapSquaresBurst,
                             static_cast<double>(packet.cells.size()), "map squares"))
                {
                    whenPlaying(mapCellsHandler, playerId, packet);
                }
            },
            [&](const TownPricesPacket& packet)
            {
                if (IsServerLevel(packet.levelName) &&
                    Throttle(playerId, connection.mapMarksLimit, now, MapMarksPerSecond, MapMarksBurst, 1.0, "town prices"))
                {
                    whenPlaying(townPricesHandler, playerId, packet);
                }
            },
            [&](const ShotsPacket& packet) { whenPlaying(shotsHandler, playerId, packet); },
            [&](const QuestChangePacket& packet) { whenPlaying(questChangeHandler, playerId, packet.questName, packet.questAction); },
            [&](const HostRoleCommandPacket& packet) { HandleHostRoleCommand(playerId, packet); },
            [&](const OwnInventoryAppliedPacket& packet)
            {
                // the client's truck has that one (a newer one may be on its way: IsGivingInventory then)
                connection.appliedInventorySequence = std::max(connection.appliedInventorySequence, packet.sequence);
                if (inventoryAppliedHandler)
                {
                    inventoryAppliedHandler(playerId, packet.objects);
                }
            },
            [&](const AdminCommandPacket& packet) { HandleAdminCommand(playerId, connection, packet); },
            [&](const TakeChestsPacket& packet) { HandleTakeChests(playerId, connection, packet); },
            [&](const InventoryChangePacket& packet) { HandleInventoryChange(playerId, connection, packet); },
            [&](const TownDealPacket& packet) { HandleTownDealStep(playerId, connection, packet.sequence, packet.townDeal); },
            [&](const TradeWindowOpenPacket& packet) { HandleTownDealStep(playerId, connection, packet.sequence, packet.townDeal); },
            [&](const TradeWindowMovePacket& packet) { HandleTownDealStep(playerId, connection, packet.sequence, packet.townDeal); },
            [&](const TradeWindowCancelPacket& packet) { HandleTownDealStep(playerId, connection, packet.sequence, packet.townDeal); },
            [&](const TradeWindowDealPacket& packet) { HandleTownDealStep(playerId, connection, packet.sequence, packet.townDeal); },
            [](const auto&) {},  // what only a client gets
        },
        message);
}

// to that client.
void ServerSession::QueueAppearance(const ClientConnection& connection,
                                                  NetworkProtocol::AppearanceSubject subject, std::int32_t id,
                                                  const VehicleAppearance& appearance)
{
    NetworkProtocol::AppearancePacket message;
    message.appearanceSubject = subject;
    message.playerId = subject == NetworkProtocol::AppearanceSubject::Player ? static_cast<PlayerId>(id)
                                                                             : NetworkProtocol::UnassignedPlayerId;
    message.objectId = subject == NetworkProtocol::AppearanceSubject::World ? id : -1;
    message.appearance = appearance;
    SendTo(connection.address, std::move(message));
}

// a client's truck spawned (it plays): it gets the appearance of the other playing clients'
// trucks and of the world vehicles (the host has no truck; a client's own comes from the host).
void ServerSession::QueueAppearances(PlayerId spawnedPlayerId)
{
    const ClientConnection& spawnedClient = clients.at(spawnedPlayerId);
    for (const auto& [clientId, connection] : clients)
    {
        const auto player = remotePlayers.find(clientId);
        if (clientId != spawnedPlayerId && connection.joinState == JoinState::Playing &&
            player != remotePlayers.end() && player->second.puppetAppearance)
        {
            QueueAppearance(spawnedClient, NetworkProtocol::AppearanceSubject::Player, clientId,
                            *player->second.puppetAppearance);
        }
    }
    for (const auto& [objectId, appearance] : hosting.worldAppearances)
    {
        QueueAppearance(spawnedClient, NetworkProtocol::AppearanceSubject::World, objectId, appearance);
    }
}

// that player's truck is gone from the session (kept for the co-op save, see
// SetPlayerRemovedHandler); its appearance is not sent.
void ServerSession::ForgetRemotePlayer(PlayerId playerId, RemovedPlayer::Leave leave)
{
    if (const auto player = remotePlayers.find(playerId); player != remotePlayers.end())
    {
        if (player->second.hasVehicle)
        {
            if (playerRemovedHandler)
            {
                playerRemovedHandler({playerId, GetPlayerName(playerId), player->second,
                                      GetPlayerMoney(playerId).value_or(-1), leave});
            }
        }
        remotePlayers.erase(player);
    }
}

// ---- sending ------------------------------------------------------------------------------

void ServerSession::SendWorldVehicleSpawn(const WorldVehicleSnapshot& vehicle, const VehicleAppearance& appearance)
{
    if (!started)
    {
        return;
    }
    NetworkProtocol::WorldVehicleSpawnPacket spawn;
    spawn.vehicle = vehicle;
    spawn.appearance = appearance;
    hosting.worldAppearances[vehicle.objectId] = appearance;  // the clients have it: an Appearance only when it changes
    SendToWorldClients(spawn);
    hosting.worldSpawns[vehicle.objectId] = std::move(spawn);
}

// to a client that came into the level, every world vehicle spawned, as it is now (its last state).
void ServerSession::QueueWorldSpawns(const ClientConnection& connection)
{
    for (const auto& [objectId, spawn] : hosting.worldSpawns)
    {
        SendTo(connection.address, spawn);
    }
}

void ServerSession::SendWorldVehicles(const std::vector<WorldVehicleSnapshot>& vehicles)
{
    if (!started || vehicles.empty())
    {
        return;
    }
    for (const WorldVehicleSnapshot& vehicle : vehicles)
    {
        if (const auto spawn = hosting.worldSpawns.find(vehicle.objectId); spawn != hosting.worldSpawns.end())
        {
            spawn->second.vehicle = vehicle;  // a client that comes later gets it where it is now
        }
    }
    ++hosting.worldSequence;
    for (const std::vector<std::uint8_t>& datagram :
         NetworkProtocol::EncodeWorldVehicles(hosting.worldSequence, static_cast<std::uint32_t>(lastUpdateTime * 1000.0), vehicles))
    {
        SendEncodedToWorldClients(datagram, Delivery::Unreliable);
    }
}

std::uint32_t ServerSession::SendPhysicsMoves(const std::vector<PhysicsMove>& moves)
{
    if (!started || moves.empty())
    {
        return 0;
    }
    if (++hosting.physicsSequence == 0)
    {
        hosting.physicsSequence = 1;  // 0 is "no move" (SceneChest::moveSequence)
    }
    // the time of this update, as the world vehicles' states have it (lastUpdateTime)
    const auto stateTime = static_cast<std::uint32_t>(lastUpdateTime * 1000.0);
    for (const std::vector<std::uint8_t>& datagram : NetworkProtocol::EncodePhysicsMoves(hosting.physicsSequence, stateTime, moves))
    {
        SendEncodedToWorldClients(datagram, Delivery::Unreliable);
    }
    return hosting.physicsSequence;
}

void ServerSession::SendWorldVehicleAppearance(std::int32_t objectId, const VehicleAppearance& appearance)
{
    if (!started)
    {
        return;
    }
    auto [entry, inserted] = hosting.worldAppearances.try_emplace(objectId, appearance);
    if (!inserted)
    {
        if (entry->second == appearance)
        {
            return;  // unchanged: the clients have it
        }
        entry->second = appearance;
    }
    if (const auto spawn = hosting.worldSpawns.find(objectId); spawn != hosting.worldSpawns.end())
    {
        spawn->second.appearance = appearance;  // a client that comes later gets it as it is now
    }
    for (auto& [clientId, connection] : clients)
    {
        if (GetsWorld(connection))
        {
            QueueAppearance(connection, NetworkProtocol::AppearanceSubject::World, objectId, appearance);
        }
    }
}

void ServerSession::SharePuppetAppearance(PlayerId playerId, const VehicleAppearance& appearance)
{
    if (!started)
    {
        return;
    }
    const auto player = remotePlayers.find(playerId);
    if (player == remotePlayers.end() || player->second.puppetAppearance == appearance)
    {
        return;  // unchanged: the clients have it
    }
    player->second.puppetAppearance = appearance;
    for (auto& [clientId, connection] : clients)
    {
        if (GetsWorld(connection))
        {
            QueueAppearance(connection, NetworkProtocol::AppearanceSubject::Player, playerId, appearance);
        }
    }
}

void ServerSession::SetPlayerTruck(PlayerId playerId, const std::string& prototypeName,
                                                 const VehicleAppearance& appearance)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end())
    {
        return;
    }
    client->second.truckPrototype = prototypeName;
    client->second.truckSupplies = TruckSupplies();  // the new truck's own (its new puppet's)
    if (const auto player = remotePlayers.find(playerId); player != remotePlayers.end())
    {
        player->second.vehicle.prototypeName = prototypeName;  // its next State says it too
    }
    SharePuppetAppearance(playerId, appearance);
}

void ServerSession::SetPlayerHealth(PlayerId playerId, float health, float healing,
                                                  const TruckSupplies& supplies, std::uint32_t lastShot)
{
    if (!started)
    {
        return;
    }
    const auto client = clients.find(playerId);
    if (client == clients.end() || client->second.joinState != JoinState::Playing)
    {
        return;
    }
    if (const auto player = remotePlayers.find(playerId); player != remotePlayers.end())
    {
        player->second.serverHealth = health;
    }
    ClientConnection& connection = client->second;
    const TruckSupplies& sent = connection.truckSupplies;
    const bool fuelStands = supplies.fuel == connection.lastFuel && supplies.fuel != sent.fuel;
    connection.lastFuel = supplies.fuel;
    const bool changed =
        connection.truckHealth < 0.0f || std::abs(health - connection.truckHealth) > HealthTolerance ||
        std::abs(healing - connection.truckHealing) > HealthTolerance ||
        std::abs(supplies.fuel - sent.fuel) >= FuelStep || (supplies.fuel > 0.0f) != (sent.fuel > 0.0f) || fuelStands ||
        supplies.weaponsAmmunition != sent.weaponsAmmunition || lastShot != connection.truckLastShot;
    if (!changed)
    {
        return;
    }
    connection.truckHealth = health;
    connection.truckHealing = healing;
    connection.truckSupplies = supplies;
    connection.truckLastShot = lastShot;
    ++connection.healthSequence;
    PutHealth(playerId, connection);
}

void ServerSession::ResendPlayerHealth(PlayerId playerId)
{
    const auto client = clients.find(playerId);
    if (client != clients.end() && client->second.joinState == JoinState::Playing)
    {
        ++client->second.healthSequence;
        PutHealth(playerId, client->second);
    }
}

TruckSupplies ServerSession::GetPlayerSupplies(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? client->second.truckSupplies : TruckSupplies();
}

std::string ServerSession::TakeSerializedTruck(PlayerId playerId)
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? std::exchange(client->second.serializedTruck, std::string()) : std::string();
}

// that playing client's truck's health, fuel and shells as they are now (a newer state
// replaces one waiting).
void ServerSession::PutHealth(PlayerId playerId, const ClientConnection& connection)
{
    NetworkProtocol::PlayerHealthPacket message;
    message.playerId = playerId;
    message.sequence = connection.healthSequence;
    message.health = connection.truckHealth;
    message.healing = connection.truckHealing;
    message.fuel = connection.truckSupplies.fuel;
    message.weaponsAmmunition = connection.truckSupplies.weaponsAmmunition;
    message.lastShot = connection.truckLastShot;
    SendTo(connection.address, std::move(message));
}

void ServerSession::SendGameTime(std::int64_t newGameTime, double now)
{
    if (!started)
    {
        return;
    }
    const double elapsed = hosting.lastGameTimeUpdate < 0.0 ? 0.0 : now - hosting.lastGameTimeUpdate;
    hosting.lastGameTimeUpdate = now;
    if (newGameTime < 0)
    {
        hosting.gameTime = -1;  // no level
        hosting.gameTimeStillSince = -1.0;
        return;
    }
    bool jumped = hosting.gameTime < 0;  // the first one
    if (!jumped && !gameTimeChangesReported)
    {
        const std::int64_t change = newGameTime - hosting.gameTime;
        if (change < 0 || change > GameTimeJumpMilliseconds)
        {
            jumped = true;  // set by a script (or the player slept)
        }
        else if (change == 0)
        {
            if (hosting.gameTimeStillSince < 0.0)
            {
                hosting.gameTimeStillSince = now - elapsed;
            }
        }
        else
        {
            jumped = hosting.gameTimeStillSince >= 0.0 && now - hosting.gameTimeStillSince >= GameTimeStillSeconds;  // paused
            hosting.gameTimeStillSince = -1.0;
        }
        jumped = jumped || elapsed >= StallSeconds;  // this game stood still, its clock with it
    }
    hosting.gameTime = newGameTime;
    if (jumped)
    {
        ++hosting.gameTimeSequence;
        SendToWorldClients(MakeGameTime());
        return;
    }
}

void ServerSession::ReportGameTimeChange(std::int64_t newGameTime)
{
    if (started && newGameTime >= 0)
    {
        hosting.gameTime = newGameTime;
        ++hosting.gameTimeSequence;
        SendToWorldClients(MakeGameTime());
    }
}

NetworkProtocol::GameTimePacket ServerSession::MakeGameTime() const
{
    NetworkProtocol::GameTimePacket message;
    message.sequence = hosting.gameTimeSequence;
    message.gameTime = hosting.gameTime;
    return message;
}

void ServerSession::SetWeather(std::int32_t newWeather, std::int32_t newDayTime)
{
    if (!started || (newWeather == hosting.weather && newDayTime == hosting.dayTime))
    {
        return;
    }
    hosting.weather = newWeather;
    hosting.dayTime = newDayTime;
    ++hosting.weatherSequence;
    if (hosting.weather >= 0)
    {
        SendToWorldClients(MakeWeather());
    }
}

NetworkProtocol::WeatherPacket ServerSession::MakeWeather() const
{
    NetworkProtocol::WeatherPacket message;
    message.sequence = hosting.weatherSequence;
    message.weather = hosting.weather;
    message.dayTime = hosting.dayTime;
    return message;
}

void ServerSession::SendStaticAutoGunAims(const std::vector<StaticAutoGunAim>& aims)
{
    if (!started)
    {
        return;
    }
    ++hosting.staticAutoGunAimsSequence;
    for (const NetworkProtocol::StaticAutoGunAimsPacket& part :
         NetworkProtocol::SplitStaticAutoGunAims(hosting.staticAutoGunAimsSequence, aims))
    {
        SendToAllClients(part, NetworkProtocol::UnassignedPlayerId, true, Delivery::Unreliable);
    }
}

void ServerSession::SendWorldVehicleDestroyed(std::int32_t objectId,
                                                            const SharedVehicleReference& damageSource,
                                                            std::uint8_t deathKind)
{
    if (!started)
    {
        return;
    }
    NetworkProtocol::WorldVehicleDestroyedPacket destroyed;
    destroyed.objectId = objectId;
    destroyed.damageSource = damageSource;
    destroyed.deathKind = deathKind;
    SendToAllClients(destroyed, NetworkProtocol::UnassignedPlayerId);
}

void ServerSession::SendWorldVehicleRemoved(std::int32_t objectId)
{
    if (!started)
    {
        return;
    }
    hosting.worldAppearances.erase(objectId);
    hosting.worldSpawns.erase(objectId);
    NetworkProtocol::WorldVehicleRemovedPacket removed;
    removed.objectId = objectId;
    SendToAllClients(removed, NetworkProtocol::UnassignedPlayerId);
}

void ServerSession::SendSceneEvent(const SceneEvent& sceneEvent)
{
    if (!started)
    {
        return;
    }
    for (auto& [clientId, connection] : clients)
    {
        if (GetsWorld(connection))  // the others load the level fresh: they get the world once in it
        {
            PutSceneEvent(connection, sceneEvent);
        }
    }
}

// the next of that client's scene events, in its stream.
void ServerSession::PutSceneEvent(ClientConnection& connection, const SceneEvent& sceneEvent)
{
    NetworkProtocol::SceneEventPacket message;
    message.stream = connection.sceneStream;
    message.sequence = connection.nextSceneSequence++;
    connection.unseenSceneEvents.emplace_back(message.sequence, lastUpdateTime);
    if (std::holds_alternative<SceneEvents::CinematicSkipped>(sceneEvent))
    {
        connection.cutsceneEndSequence = message.sequence;
    }
    message.sceneEvent = sceneEvent;
    SendTo(connection.address, std::move(message));
}

bool ServerSession::SendSceneEventTo(PlayerId playerId, const SceneEvent& sceneEvent)
{
    if (!started)
    {
        return false;
    }
    const auto client = clients.find(playerId);
    if (client == clients.end() || !GetsWorld(client->second))
    {
        return false;  // it loads the level fresh: it gets the world once in it
    }
    PutSceneEvent(client->second, sceneEvent);
    return true;
}

// Ahead of every scene script the host runs from now on (its stream holds nothing else yet: only
// playing clients get scene events).
// From now on the client gets the whole world - every scene event, the other players' trucks, the
// world vehicles, ... - before it has a truck: it watches the story teller while it waits for a place,
// and a script the host runs meanwhile (a cutscene's start) reaches it as it reaches every player.
void ServerSession::EnterLevel(PlayerId playerId, ClientConnection& connection)
{
    connection.joinState = JoinState::InLevel;
    ReportStateChanged();  // it waits for a place
    QueueSceneObjects(playerId, connection);
    QueuePlayerNames(playerId);
    QueueWorldSpawns(connection);  // before the appearances: a world vehicle's later look follows its spawn
    QueueAppearances(playerId);
    if (hosting.livesSequence != 0)
    {
        SendTo(connection.address, MakeLives());
    }
    if (hosting.gameTime >= 0)
    {
        SendTo(connection.address, MakeGameTime());
    }
    if (hosting.weather >= 0)
    {
        SendTo(connection.address, MakeWeather());
    }
    if (hosting.radar)
    {
        SendTo(connection.address, MakeRadar());
    }
    if (hosting.caravan)
    {
        SendTo(connection.address, MakeCaravan());
    }
    if (hosting.afkSequence != 0)
    {
        SendTo(connection.address, MakeAfk());
    }
    if (adminTruckStatesSequence != 0)
    {
        SendTo(connection.address, MakeAdminTruckStates());
    }
    if (connection.votesSequence != 0)
    {
        PutVotes(connection);  // its walker's votes again in the new level
    }
    log("player " + std::to_string(playerId) + " ('" + connection.playerName + "') is in '" + levelName +
        "': it gets the world and waits for a place");
    if (clientJoinedHandler)
    {
        clientJoinedHandler(playerId);
    }
}

void ServerSession::QueueSceneObjects(PlayerId spawnedPlayerId, ClientConnection& connection)
{
    for (const auto& [name, source] : sceneSources)
    {
        const std::vector<SceneEvent> parts = source(spawnedPlayerId);
        for (const SceneEvent& part : parts)
        {
            PutSceneEvent(connection, part);
        }
        log(std::format("player {}: sending {} in {} part(s)", spawnedPlayerId, name, parts.size()));
    }
}

// its list, in parts as big as a reliable message may be, after the Welcome and before any message
// with a prototype id.
void ServerSession::PutPrototypeNames(const NetworkAddress& address)
{
    if (!prototypeNamesSource)
    {
        return;
    }
    const std::vector<std::string> names = prototypeNamesSource();
    NetworkProtocol::PrototypeNamesPacket part;
    std::size_t size = 0;
    for (std::size_t id = 0; id < names.size(); ++id)
    {
        if (size + names[id].size() + 1 > NetworkProtocol::MaximumReliablePartSize)
        {
            SendTo(address, part);
            part.firstId = static_cast<std::uint32_t>(id);
            part.names.clear();
            size = 0;
        }
        part.names.push_back(names[id]);
        size += names[id].size() + 1;
    }
    part.complete = true;
    SendTo(address, part);
}

void ServerSession::SendToWorldClients(const Message& message, Delivery delivery)
{
    SendEncodedToWorldClients(NetworkProtocol::Encode(message), delivery);
}

void ServerSession::SendEncodedToWorldClients(std::span<const std::uint8_t> encoded, Delivery delivery)
{
    for (const auto& [clientId, connection] : clients)
    {
        if (GetsWorld(connection))
        {
            transport->Send(connection.address, encoded, delivery);
        }
    }
}

void ServerSession::SendToAllClients(const Message& message, PlayerId exceptPlayerId, bool worldOnly,
                                                   Delivery delivery)
{
    const std::vector<std::uint8_t> encoded = NetworkProtocol::Encode(message);
    for (const auto& [clientId, connection] : clients)
    {
        if (clientId != exceptPlayerId && (!worldOnly || GetsWorld(connection)))
        {
            transport->Send(connection.address, encoded, delivery);
        }
    }
}

// ---- players coming and going -------------------------------------------------------------

PlayerId ServerSession::RegisterClient(const NetworkAddress& address)
{
    if (clients.size() >= maximumPlayers)
    {
        log("refused " + address.ToString() + ": already " + std::to_string(maximumPlayers) + " players");
        SendTo(address, NetworkProtocol::JoinRefusedPacket{NetworkProtocol::JoinRefusal::Full});
        transport->Disconnect(address);
        return NetworkProtocol::UnassignedPlayerId;
    }
    PlayerId playerId = 1;
    while (clients.count(playerId) > 0)
    {
        ++playerId;
    }
    ClientConnection& connection = clients[playerId];
    connection.address = address;
    connection.sceneStream = ++hosting.lastSceneStream;
    connection.joinOrder = hosting.nextJoinOrder++;
    SendTo(address, MakeWelcome(playerId));
    PutPrototypeNames(address);
    log("player " + std::to_string(playerId) + " joined from " + address.ToString());
    ReportStateChanged();
    return playerId;
}

void ServerSession::KickPlayer(PlayerId playerId, NetworkProtocol::JoinRefusal reason, std::string_view why)
{
    const auto client = clients.find(playerId);
    if (client == clients.end())
    {
        return;
    }
    SendTo(client->second.address, NetworkProtocol::JoinRefusedPacket{reason});
    RemoveClient(playerId, why);
}

std::optional<PlayerId> ServerSession::FindPlayerByName(std::string_view name, PlayerId except) const
{
    const std::string wanted = FoldNickname(name);
    const auto client = std::ranges::find_if(clients, [&](const auto& entry) {
        return entry.first != except && !wanted.empty() && FoldNickname(entry.second.playerName) == wanted;
    });
    return client != clients.end() ? std::optional<PlayerId>(client->first) : std::nullopt;
}

std::uint64_t ServerSession::GetPlayerSteamId(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() ? client->second.address.steamId : 0;
}

bool ServerSession::Throttle(PlayerId playerId, RateLimit& limit, double now, double rate, double burst, double cost,
                             const char* what)
{
    if (limit.Take(now, rate, burst, cost))
    {
        return true;
    }
    ++limit.dropped;
    if (limit.logged < 0.0 || now - limit.logged >= ThrottleLogSeconds)
    {
        log(std::format("player {} ('{}'): {} of its {} dropped, above {} a second", playerId, GetPlayerName(playerId),
                        limit.dropped, what, rate));
        limit.logged = now;
        limit.dropped = 0;
    }
    return false;
}

bool ServerSession::IsServerLevel(std::string_view name) const
{
    return !levelName.empty() && std::ranges::equal(name, levelName, [](char a, char b)
                                                    { return std::tolower(static_cast<unsigned char>(a)) ==
                                                             std::tolower(static_cast<unsigned char>(b)); });
}

void ServerSession::RemoveClient(PlayerId playerId, std::string_view reason, bool timedOut, bool connectionEnded)
{
    const LeftPlayer left{playerId, GetPlayerName(playerId), timedOut};
    // (its name is still known here)
    ForgetRemotePlayer(playerId, left.timedOut ? RemovedPlayer::Leave::LostConnection : RemovedPlayer::Leave::Quit);
    ForgetDestroyedPlayer(playerId);
    if (!connectionEnded)
    {
        transport->Disconnect(clients.at(playerId).address);
    }
    clients.erase(playerId);
    // its id goes to the next client that joins, which is not away
    if (afkPlayers.erase(playerId) > 0)
    {
        ++hosting.afkSequence;
        SendToWorldClients(MakeAfk());
    }
    if (playerId == hosting.hostRolePlayerId)
    {
        hosting.hostRolePlayerId = NetworkProtocol::UnassignedPlayerId;
        hosting.hostRoleLeft = true;
        log("the player with the host role left: the server is done");
        ReportStateChanged();
    }
    log("player " + std::to_string(playerId) + " " + std::string(reason));

    NetworkProtocol::LeavePacket leave;
    leave.playerId = playerId;
    SendToAllClients(leave, NetworkProtocol::UnassignedPlayerId, false);
    if (invinciblePlayers.erase(playerId) + noCollisionPlayers.erase(playerId) > 0)
    {
        SendAdminTruckStates();  // an admin's states end with the player's play
    }
    ReportStateChanged();
    if (playerLeftHandler)
    {
        playerLeftHandler(left);
    }
}

void ServerSession::SetAfkSettings(double newAfkSeconds, double kickSeconds, bool protection)
{
    afkSeconds = newAfkSeconds;
    afkKickSeconds = kickSeconds;
    afkTrucksProtected = protection;
}

bool ServerSession::IsPlayerBehind(PlayerId playerId) const
{
    const auto client = clients.find(playerId);
    return client != clients.end() && client->second.behind;
}

void ServerSession::UpdateBehind(double now)
{
    std::vector<std::pair<PlayerId, bool>> changes;
    for (auto& [playerId, connection] : clients)
    {
        auto& unseen = connection.unseenSceneEvents;
        while (!unseen.empty() && unseen.front().first <= connection.seenSceneEvents)
        {
            unseen.pop_front();
        }
        const bool behind = connection.joinState == JoinState::Playing && !unseen.empty() &&
                            now - unseen.front().second > BehindSeconds;
        if (behind != connection.behind)
        {
            connection.behind = behind;
            changes.emplace_back(playerId, behind);
        }
    }
    for (const auto& [playerId, behind] : changes)
    {
        log("player " + std::to_string(playerId) + " ('" + GetPlayerName(playerId) + "') " +
            (behind ? "is behind: the host's scene events do not reach its game" : "caught up with the host's scene events"));
        if (behindHandler)
        {
            behindHandler(playerId, behind);
        }
    }
}

// a playing client is AFK after afkSeconds without activity, back with its next one; one AFK
// for afkKickSeconds more is removed from the server (0: never).
void ServerSession::UpdateAfk(double now)
{
    std::vector<std::pair<PlayerId, bool>> changes;
    std::vector<PlayerId> kicked;
    for (auto& [playerId, connection] : clients)
    {
        if (connection.joinState != JoinState::Playing)
        {
            continue;
        }
        if (!connection.afk && now - connection.lastActivity >= afkSeconds)
        {
            connection.afk = true;
            connection.afkSince = now;
            changes.emplace_back(playerId, true);
        }
        else if (connection.afk && connection.lastActivity > connection.afkSince)
        {
            connection.afk = false;
            changes.emplace_back(playerId, false);
        }
        else if (connection.afk && afkKickSeconds > 0.0 && now - connection.afkSince >= afkKickSeconds)
        {
            kicked.push_back(playerId);
        }
    }
    for (const PlayerId playerId : kicked)
    {
        log("player " + std::to_string(playerId) + " ('" + GetPlayerName(playerId) + "') is removed: AFK too long");
        KickPlayer(playerId, NetworkProtocol::JoinRefusal::Kicked, "AFK too long");
        changes.emplace_back(playerId, false);
    }
    if (changes.empty())
    {
        return;
    }
    afkPlayers.clear();
    for (const auto& [playerId, connection] : clients)
    {
        if (connection.afk)
        {
            afkPlayers.insert(playerId);
        }
    }
    ++hosting.afkSequence;
    SendToWorldClients(MakeAfk());
    for (const auto& [playerId, afk] : changes)
    {
        if (std::ranges::find(kicked, playerId) == kicked.end())
        {
            log("player " + std::to_string(playerId) + " ('" + GetPlayerName(playerId) + "') " + (afk ? "is AFK" : "is back"));
            if (afkHandler)
            {
                afkHandler(playerId, afk);
            }
        }
    }
}

NetworkProtocol::AfkPlayersPacket ServerSession::MakeAfk() const
{
    NetworkProtocol::AfkPlayersPacket message;
    message.sequence = hosting.afkSequence;
    message.afkPlayerIds.assign(afkPlayers.begin(), afkPlayers.end());
    message.protectedTrucks = afkTrucksProtected;
    return message;
}

bool ServerSession::SendPersonalCutsceneEnd(PlayerId playerId, std::uint32_t number)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end())
    {
        return false;
    }
    SendTo(client->second.address, NetworkProtocol::PersonalCutsceneEndPacket{number, false});
    return true;
}

// An admin's SetInvincible or SetNoCollision of a player's truck: kept here, every game told (AdminTruckStates).
void ServerSession::SetAdminTruckState(const NetworkProtocol::AdminCommand& command)
{
    const PlayerId playerId = command.GetTargetPlayerId();
    const bool invincible = command.action == NetworkProtocol::AdminAction::SetInvincible;
    const char* const what = invincible ? "invincible" : "without collisions";
    if (!clients.contains(playerId))
    {
        log(std::string("admin: ") + what + ": player " + std::to_string(playerId) + " does not play");
        return;
    }
    std::set<PlayerId>& players = invincible ? invinciblePlayers : noCollisionPlayers;
    const bool on = command.amount != 0.0f;
    if (on ? !players.insert(playerId).second : players.erase(playerId) == 0)
    {
        return;  // as it was
    }
    log("admin player " + std::to_string(command.adminPlayerId) + ": player " + std::to_string(playerId) + " ('" +
        GetPlayerName(playerId) + "') " + (on ? "" : "no more ") + what);
    SendAdminTruckStates();
}

void ServerSession::SendAdminTruckStates()
{
    ++adminTruckStatesSequence;
    SendToWorldClients(MakeAdminTruckStates());
    if (adminTruckStatesHandler)
    {
        adminTruckStatesHandler();
    }
}

NetworkProtocol::AdminTruckStatesPacket ServerSession::MakeAdminTruckStates() const
{
    NetworkProtocol::AdminTruckStatesPacket message;
    message.sequence = adminTruckStatesSequence;
    message.invinciblePlayerIds.assign(invinciblePlayers.begin(), invinciblePlayers.end());
    message.noCollisionPlayerIds.assign(noCollisionPlayers.begin(), noCollisionPlayers.end());
    return message;
}

void ServerSession::SendLocationExitWait(PlayerId playerId, std::uint8_t present, std::uint8_t total)
{
    const auto client = clients.find(playerId);
    if (!started || client == clients.end())
    {
        return;
    }
    NetworkProtocol::LocationExitWaitPacket message;
    message.present = present;
    message.total = total;
    SendTo(client->second.address, message);
}
