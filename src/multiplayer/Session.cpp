// Session.cpp

#include "multiplayer/Session.h"

#include <algorithm>
#include <format>
#include <map>
#include <utility>
#include <vector>

using NetworkProtocol::Message;

namespace
{
    constexpr double ClockOffsetRisePerSecond = 0.01;  // s of a sender's clock offset per s
}

// The time a state was read in its sender's game, on this clock. The sender's clock is placed on this one by the
// quickest delivery seen (the smallest arrival minus send time): a state held up on the way (jitter, a relay's frame,
// a game that read nothing for a while) keeps the time it was read, so a puppet's target (extrapolated by the state's
// age) does not jump with each arrival, and old states are known as old. The offset rises only slowly, to follow a
// slower route or the clocks' drift. restart: a new sender (or one that started again).
double Session::PlaceSentTime(double& offset, bool restart, std::uint32_t sentMilliseconds, double now, double lastArrival)
{
    const double sent = sentMilliseconds / 1000.0;
    offset = restart ? now - sent : std::min(now - sent, offset + ClockOffsetRisePerSecond * (now - lastArrival));
    return sent + offset;
}

void Session::Begin(NetworkTransport& newTransport, LogFunction newLog, PlayerId firstLocalPlayerId)
{
    transport = &newTransport;
    log = std::move(newLog);
    started = true;
    remotePlayers.clear();
    invinciblePlayers.clear();
    noCollisionPlayers.clear();
    afkPlayers.clear();
    afkTrucksProtected = false;
    adminTruckStatesSequence = 0;
    lastUpdateTime = -1.0;
    otherVersionPeers.clear();
    droppedMessages.clear();
    localPlayerId = firstLocalPlayerId;
    if (startedHandler)
    {
        startedHandler(true);
    }
}

void Session::Update(double now, const VehicleSnapshot* localVehicle)
{
    if (!started)
    {
        return;
    }
    lastUpdateTime = now;
    ReceiveMessages(now);
    UpdateRole(now, localVehicle);
}

void Session::Stop()
{
    if (!started)
    {
        return;
    }
    SendLeave();
    started = false;
    if (startedHandler)
    {
        startedHandler(false);
    }
}

void Session::SetLocalCharacter(const PlayerCharacter& character)
{
    const PlayerCharacter newCharacter{character.model.substr(0, NetworkProtocol::MaximumObjectNameLength),
                                       std::clamp(character.skin, 0, 255), std::clamp(character.cfg, 0, 65535)};
    if (newCharacter == localCharacter)
    {
        return;
    }
    localCharacter = newCharacter;
    if (started)
    {
        OnLocalPlayerChanged();
    }
}

void Session::SetLocalPlayerName(const std::string& name)
{
    const std::string newName = CleanPlayerName(name);
    if (newName == localPlayerName)
    {
        return;
    }
    localPlayerName = newName;
    if (started)
    {
        OnLocalPlayerChanged();
    }
}

void Session::ReceiveMessages(double now)
{
    NetworkAddress source;
    std::vector<std::uint8_t> datagram;
    std::vector<std::pair<NetworkAddress, Message>> messages;
    // the connections that ended, each with the number of messages received before it: the transport returns no
    // message received after a Closed until that Closed is taken
    std::vector<std::pair<std::size_t, NetworkTransport::Closed>> closures;
    NetworkTransport::Closed closed;
    bool more = true;
    while (more)
    {
        while (transport->Receive(source, datagram))
        {
            Message message;
            std::string failure;
            if (NetworkProtocol::Decode(datagram, message, &failure))
            {
                messages.emplace_back(source, std::move(message));
            }
            // once for each: all it sends is dropped, which from outside looks like a connection that hangs
            else if (const std::optional<std::uint8_t> version = NetworkProtocol::FindOtherVersion(datagram))
            {
                if (otherVersionPeers.insert(source).second)
                {
                    log(std::format("{} plays protocol {}, this game {}: its messages are dropped; the two need the same build",
                                    source.ToString(), *version, NetworkProtocol::Version));
                }
            }
            else
            {
                ReportDropped(source, failure, now);
            }
        }
        more = false;
        while (transport->TakeClosed(closed))
        {
            closures.emplace_back(messages.size(), closed);
            more = true;
        }
    }
    const std::vector<bool> stale = FindStaleMessages(messages);
    std::size_t nextClosure = 0;
    for (std::size_t index = 0; index <= messages.size(); ++index)
    {
        for (; nextClosure < closures.size() && closures[nextClosure].first == index; ++nextClosure)
        {
            OnConnectionClosed(closures[nextClosure].second);
        }
        if (index < messages.size() && !stale[index])
        {
            HandleMessage(messages[index].first, messages[index].second, now);
        }
    }
}

void Session::StoreState(PlayerId playerId, const NetworkProtocol::StatePacket& message, double now)
{
    auto [entry, inserted] = remotePlayers.try_emplace(playerId);
    RemotePlayer& player = entry->second;
    if (inserted)
    {
        player.playerId = playerId;
        log("player " + std::to_string(playerId) + " is driving a " + message.vehicle.prototypeName);
        OnFirstState(player);
    }
    else if (player.hasVehicle && !IsNewerSequence(message.sequence, player.lastSequence))
    {
        return;  // older than the newest one received (datagrams can arrive out of order)
    }
    // A big jump backwards means the other game restarted: accept it.
    const bool restarted = !player.hasVehicle || message.sequence <= player.lastSequence;
    player.stateTime = PlaceSentTime(player.clockOffset, restarted, message.stateTime, now, player.lastStateTime);
    player.hasVehicle = true;
    player.vehicle = message.vehicle;
    player.lastSequence = message.sequence;
    player.lastStateTime = now;
    player.healing = message.healing;
    player.camera = message.camera;
}

void Session::SendTo(const NetworkAddress& destination, const Message& message, Delivery delivery)
{
    transport->Send(destination, NetworkProtocol::Encode(message), delivery);
}

bool Session::IsPlayerDestroyed(PlayerId playerId) const
{
    return std::ranges::any_of(destroyedPlayers, [playerId](const NetworkProtocol::DestroyedPlayer& destroyed)
                               { return destroyed.playerId == playerId; });
}

// ---- chat -------------------------------------------------------------------------------

std::string Session::SanitizeChatText(std::string_view text)
{
    std::string sanitized;
    for (const char character : text)
    {
        const auto byte = static_cast<unsigned char>(character);
        if (character == '@' || character == '%' || character == '|' || byte < 0x20 || byte == 0x7F)
        {
            continue;
        }
        sanitized.push_back(character);
    }
    const std::size_t first = sanitized.find_first_not_of(' ');
    if (first == std::string::npos)
    {
        return std::string();
    }
    sanitized = sanitized.substr(first, sanitized.find_last_not_of(' ') + 1 - first);
    if (sanitized.size() > NetworkProtocol::MaximumChatLength)
    {
        sanitized.resize(NetworkProtocol::MaximumChatLength);
    }
    return sanitized;
}

std::string Session::CleanPlayerName(std::string_view name)
{
    return SanitizeChatText(name.substr(0, NetworkProtocol::MaximumPlayerNameLength));
}

void Session::QueueAdminCommand(AdminCommandChannel& channel, const NetworkAddress& destination,
                                                    NetworkProtocol::AdminCommand command)
{
    command.number = channel.nextNumber++;
    NetworkProtocol::AdminCommandPacket message;
    message.adminCommand = command;
    SendTo(destination, std::move(message));
}

bool Session::AcceptAdminCommand(AdminCommandChannel& channel,
                                                     const NetworkProtocol::AdminCommandPacket& message)
{
    const std::uint32_t number = message.adminCommand.number;
    const bool next = number == channel.lastReceivedNumber + 1;
    if (next)
    {
        channel.lastReceivedNumber = number;
    }
    return next;
}

// ---- receiving --------------------------------------------------------------------------

// Unreliable messages repeat many times a second (the world vehicles' states): the first of a kind is told at once, the
// next with the count of those dropped since, at most every DroppedLogSeconds.
void Session::ReportDropped(const NetworkAddress& source, const std::string& failure, double now)
{
    constexpr double DroppedLogSeconds = 10.0;
    const std::string sender = source.ToString();
    if (droppedMessageHandler)
    {
        droppedMessageHandler(sender, failure);
    }
    const std::string key = failure.substr(0, failure.find(" (")) + " from " + sender;
    auto [dropped, first] = droppedMessages.try_emplace(key);
    if (!first && now - dropped->second.loggedTime < DroppedLogSeconds)
    {
        ++dropped->second.unlogged;
        return;
    }
    log(std::format("network: a message from {} could not be read and is dropped: {}{}", sender, failure,
                    dropped->second.unlogged > 0 ? std::format(" ({} more like it dropped since the last line)",
                                                               dropped->second.unlogged)
                                                 : std::string()));
    dropped->second = {now, 0};
}

// The newest State of each sender and player, the newest WorldVehicles tick of each sender (all its
// parts: every tick has every vehicle), the last VoiceFrames of each speaker: older unreliable ones
// read in the same go are replaced by these (a game that stood still reads all it missed at once, and
// playing them one after the other made the trucks jump through where they were). The PhysicsMoves
// all stay: a tick has only the chests and debris that moved in it.
std::vector<bool> Session::FindStaleMessages(
    const std::vector<std::pair<NetworkAddress, Message>>& messages)
{
    constexpr std::size_t KeptVoiceFrames = 10;  // 200 ms of a speaker
    std::vector<bool> stale(messages.size(), false);
    std::map<std::pair<NetworkAddress, PlayerId>, std::size_t> newestState;
    std::map<NetworkAddress, std::uint32_t> newestWorld;
    std::map<std::pair<NetworkAddress, PlayerId>, std::size_t> voiceFrames;
    for (std::size_t index = 0; index < messages.size(); ++index)
    {
        const auto& [source, message] = messages[index];
        if (const auto* state = std::get_if<NetworkProtocol::StatePacket>(&message))
        {
            const auto [found, added] = newestState.try_emplace({source, state->playerId}, index);
            if (!added)
            {
                const auto& kept = std::get<NetworkProtocol::StatePacket>(messages[found->second].second);
                const bool newer = IsNewerSequence(state->sequence, kept.sequence);
                stale[newer ? found->second : index] = true;
                if (newer)
                {
                    found->second = index;
                }
            }
        }
        else if (const auto* world = std::get_if<NetworkProtocol::WorldVehiclesPacket>(&message))
        {
            std::uint32_t& newest = newestWorld.try_emplace(source, world->sequence).first->second;
            if (IsNewerSequence(world->sequence, newest))
            {
                newest = world->sequence;
            }
        }
        else if (const auto* voice = std::get_if<NetworkProtocol::VoiceFramePacket>(&message))
        {
            ++voiceFrames[{source, voice->playerId}];
        }
    }
    std::map<std::pair<NetworkAddress, PlayerId>, std::size_t> voiceSeen;
    for (std::size_t index = 0; index < messages.size(); ++index)
    {
        const auto& [source, message] = messages[index];
        if (const auto* world = std::get_if<NetworkProtocol::WorldVehiclesPacket>(&message))
        {
            stale[index] = world->sequence != newestWorld[source];
        }
        else if (const auto* voice = std::get_if<NetworkProtocol::VoiceFramePacket>(&message))
        {
            const std::pair<NetworkAddress, PlayerId> speaker{source, voice->playerId};
            stale[index] = ++voiceSeen[speaker] + KeptVoiceFrames <= voiceFrames[speaker];
        }
    }
    return stale;
}

std::string Session::FoldNickname(std::string_view nickname)
{
    std::string folded(nickname);
    for (char& character : folded)
    {
        const auto byte = static_cast<unsigned char>(character);
        if ((byte >= 'A' && byte <= 'Z') || (byte >= 0xC0 && byte <= 0xDF))
        {
            character = static_cast<char>(byte + 0x20);
        }
        else if (byte == 0xA8)
        {
            character = static_cast<char>(0xB8);
        }
    }
    return folded;
}
