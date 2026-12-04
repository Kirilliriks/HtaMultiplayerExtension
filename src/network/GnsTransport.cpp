// GnsTransport.cpp

#include "network/GnsTransport.h"

#include "network/SteamPlatform.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <steam/isteamnetworkingutils.h>
#include <steam/steamnetworkingsockets.h>

#include <algorithm>
#include <format>

namespace
{
    // The library starts once and runs until the process ends: GameNetworkingSockets_Kill would
    // drop what closed connections still send (their reliable messages, the close itself), and at
    // the extension's unload it would join the library's thread under the loader lock.
    bool libraryStarted = false;

    // Every P2P connection of the co-op goes to this virtual port of the host's Steam ID.
    constexpr int SteamVirtualPort = 0;
    constexpr DWORD ListenCloseDelayMilliseconds = 250;  // Close: the closed connections' last sends

    // A connection of Steam: its Steam ID, which Steam's certificate proves. A connection of the library: where it comes
    // from, whatever identity it names - the library takes a peer without a certificate, so the identity of an IP peer
    // could be any player's Steam ID.
    NetworkAddress ToAddress(const SteamNetConnectionInfo_t& info, bool overSteam)
    {
        if (overSteam && info.m_identityRemote.GetSteamID64() != 0)
        {
            return NetworkAddress::FromSteamId(info.m_identityRemote.GetSteamID64());
        }
        return NetworkAddress{info.m_addrRemote.GetIPv4(), info.m_addrRemote.m_port};  // (an IPv4 peer of the dual-stack socket)
    }

    SteamNetworkingIPAddr ToLibraryAddress(const NetworkAddress& address)
    {
        SteamNetworkingIPAddr libraryAddress;
        libraryAddress.SetIPv4(address.ipAddress, address.port);
        return libraryAddress;
    }

    // The open transport's log, for the library's warnings and Steam's account: they come from those libraries' own
    // threads while Open and Close set it on the game's thread.
    std::mutex libraryLogMutex;
    GnsTransport::LogFunction libraryLog;  // under libraryLogMutex

    void SetLibraryLog(GnsTransport::LogFunction log)
    {
        const std::lock_guard lock(libraryLogMutex);
        libraryLog = std::move(log);
    }

    void LogFromLibrary(const std::string& message)
    {
        const std::lock_guard lock(libraryLogMutex);
        if (libraryLog)
        {
            libraryLog(message);
        }
    }

    void LogLibraryMessage([[maybe_unused]] ESteamNetworkingSocketsDebugOutputType type, const char* text)
    {
        if (text != nullptr)
        {
            LogFromLibrary(std::string("network: ") + text);
        }
    }

    void LogSteamMessage([[maybe_unused]] ESteamNetworkingSocketsDebugOutputType type, const char* text)
    {
        if (text != nullptr)
        {
            LogFromLibrary(std::string("network: Steam: ") + text);
        }
    }

    const char* DescribeAvailability(ESteamNetworkingAvailability availability)
    {
        switch (availability)
        {
        case k_ESteamNetworkingAvailability_CannotTry: return "cannot try";
        case k_ESteamNetworkingAvailability_Failed: return "failed";
        case k_ESteamNetworkingAvailability_Previously: return "lost";
        case k_ESteamNetworkingAvailability_Retrying: return "retrying";
        case k_ESteamNetworkingAvailability_NeverTried: return "never tried";
        case k_ESteamNetworkingAvailability_Waiting: return "waiting";
        case k_ESteamNetworkingAvailability_Attempting: return "attempting";
        case k_ESteamNetworkingAvailability_Current: return "ready";
        default: return "unknown";
        }
    }

    const char* DescribeState(ESteamNetworkingConnectionState state)
    {
        switch (state)
        {
        case k_ESteamNetworkingConnectionState_None: return "gone";
        case k_ESteamNetworkingConnectionState_Connecting: return "connecting";
        case k_ESteamNetworkingConnectionState_FindingRoute: return "finding a route";
        case k_ESteamNetworkingConnectionState_Connected: return "connected";
        case k_ESteamNetworkingConnectionState_ClosedByPeer: return "closed by the peer";
        case k_ESteamNetworkingConnectionState_ProblemDetectedLocally: return "problem here";
        default: return "other";
        }
    }

    // A P2P connection needs both: the relays to reach the peer and to find a route, the certificate to
    // prove who connects. Each tells its changes through Steam's callbacks.
    void OnSteamRelayStatusChanged(SteamRelayNetworkStatus_t* status)
    {
        LogFromLibrary(std::format("network: Steam relays: {} (network config {}, any relay {}) {}", DescribeAvailability(status->m_eAvail),
                                   DescribeAvailability(status->m_eAvailNetworkConfig), DescribeAvailability(status->m_eAvailAnyRelay),
                                   status->m_debugMsg));
    }

    void OnSteamAuthenticationStatusChanged(SteamNetAuthenticationStatus_t* status)
    {
        LogFromLibrary(std::format("network: Steam certificate: {} {}", DescribeAvailability(status->m_eAvail), status->m_debugMsg));
    }
}

bool GnsTransport::Open(std::uint16_t listenPort, const SteamPlatform* steamPlatform, LogFunction newLog,
                        std::string& errorMessage)
{
    Close();
    log = std::move(newLog);
    if (!libraryStarted)
    {
        SteamNetworkingErrMsg libraryError{};
        if (!GameNetworkingSockets_Init(nullptr, libraryError))
        {
            errorMessage = std::string("GameNetworkingSockets: ") + libraryError;
            return false;
        }
        libraryStarted = true;
    }
    ISteamNetworkingUtils* const utils = SteamNetworkingUtils();
    SetLibraryLog(log);
    utils->SetDebugOutputFunction(k_ESteamNetworkingSocketsDebugOutputType_Warning, &LogLibraryMessage);
    utils->SetGlobalCallback_SteamNetConnectionStatusChanged(&OnConnectionStatusChanged);
    utils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendBufferSize, SendBufferBytes);
    active = this;
    open = true;
    library.sockets = SteamNetworkingSockets();
    library.pollGroup = library.sockets->CreatePollGroup();
    if (listenPort != 0)
    {
        SteamNetworkingIPAddr address;
        address.Clear();
        address.m_port = listenPort;
        library.listenSocket = library.sockets->CreateListenSocketIP(address, 0, nullptr);
        if (library.listenSocket == k_HSteamListenSocket_Invalid)
        {
            errorMessage = "the port is in use";
            Close();
            return false;
        }
    }
    if (steamPlatform != nullptr && steamPlatform->IsStarted())
    {
        steamUtils = steamPlatform->GetUtils();
        // Steam's own account of a connection: a failed attempt says nothing else about why it failed
        steamUtils->SetDebugOutputFunction(k_ESteamNetworkingSocketsDebugOutputType_Verbose, &LogSteamMessage);
        steamUtils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_LogLevel_P2PRendezvous,
                                              k_ESteamNetworkingSocketsDebugOutputType_Verbose);
        steamUtils->SetGlobalCallback_SteamRelayNetworkStatusChanged(&OnSteamRelayStatusChanged);
        steamUtils->SetGlobalCallback_SteamNetAuthenticationStatusChanged(&OnSteamAuthenticationStatusChanged);
        steamUtils->SetGlobalCallback_SteamNetConnectionStatusChanged(&OnSteamConnectionStatusChanged);
        steamUtils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_SendBufferSize, SendBufferBytes);
        if (!steamUtils->SetGlobalConfigValueInt32(k_ESteamNetworkingConfig_P2P_Transport_SDR_Penalty,
                                                   SteamRelayPenaltyMilliseconds) && log)
        {
            log("network: Steam's relay route cannot be made less preferred");
        }
        steam.sockets = steamPlatform->GetSockets();
        steam.pollGroup = steam.sockets->CreatePollGroup();
        if (listenPort != 0)
        {
            steam.listenSocket = steam.sockets->CreateListenSocketP2P(SteamVirtualPort, 0, nullptr);
            if (steam.listenSocket == k_HSteamListenSocket_Invalid && log)
            {
                log("network: no Steam P2P listening (players join by IP only)");
            }
        }
        LogSteamStatus(listenPort != 0 ? "listening" : "opened");
    }
    receiving = true;
    receiver = std::thread(&GnsTransport::RunReceiving, this);
    return true;
}

GnsTransport::~GnsTransport()
{
    receiving = false;
    if (receiver.joinable())
    {
        receiver.detach();
    }
}

void GnsTransport::RunReceiving()
{
    while (receiving)
    {
        {
            const std::lock_guard lock(receiveMutex);
            ReceiveFrom(library);
            ReceiveFrom(steam);
        }
        Sleep(ReceiveIntervalMilliseconds);
    }
}

void GnsTransport::StopReceiving()
{
    receiving = false;
    if (receiver.joinable())
    {
        receiver.join();
    }
}

void GnsTransport::LogSteamStatus(const std::string& when) const
{
    if (!log || steamUtils == nullptr || steam.sockets == nullptr)
    {
        return;
    }
    SteamRelayNetworkStatus_t relays{};
    SteamNetAuthenticationStatus_t certificate{};
    const ESteamNetworkingAvailability relaysAvailable = steamUtils->GetRelayNetworkStatus(&relays);
    const ESteamNetworkingAvailability certificateAvailable = steam.sockets->GetAuthenticationStatus(&certificate);
    log(std::format("network: Steam, {}: relays {} ({}), certificate {} ({})", when, DescribeAvailability(relaysAvailable),
                    relays.m_debugMsg, DescribeAvailability(certificateAvailable), certificate.m_debugMsg));
}

bool GnsTransport::IsSteamReady() const
{
    SteamRelayNetworkStatus_t relays{};
    SteamNetAuthenticationStatus_t certificate{};
    return steamUtils != nullptr && steam.sockets != nullptr &&
           steamUtils->GetRelayNetworkStatus(&relays) == k_ESteamNetworkingAvailability_Current &&
           steam.sockets->GetAuthenticationStatus(&certificate) == k_ESteamNetworkingAvailability_Current;
}

void GnsTransport::LogDetails(const Network& network, std::uint32_t connection, const std::string& peer) const
{
    char details[8192]{};
    if (log && network.sockets->GetDetailedConnectionStatus(connection, details, sizeof(details)) == 0)
    {
        log(std::format("network: the connection to {} in detail:\n{}", peer, details));
    }
}

void GnsTransport::Close()
{
    if (!open)
    {
        return;
    }
    StopReceiving();
    for (const auto& [peer, connection] : connections)
    {
        // linger: what was sent reliably goes out, then the peer learns it was closed
        connection.sockets->FlushMessagesOnConnection(connection.handle);
        connection.sockets->CloseConnection(connection.handle, k_ESteamNetConnectionEnd_App_Generic, "closed", true);
    }
    // closing a listen socket ends the connections it accepted at once, lingering or not: a host's
    // last messages (its Leave) and the close would not reach the peers, which time out instead.
    // Their own thread gets a moment to send them first.
    const bool listening = library.listenSocket != k_HSteamListenSocket_Invalid ||
                           steam.listenSocket != k_HSteamListenSocket_Invalid;
    if (listening && !connections.empty())
    {
        Sleep(ListenCloseDelayMilliseconds);
    }
    connections.clear();
    peers.clear();
    CloseNetwork(library);
    CloseNetwork(steam);
    received.clear();
    queuedUnreliable = 0;
    droppedUnreliable = 0;
    queuedReliableBytes.clear();
    closedConnections.clear();
    open = false;
    active = nullptr;
    SetLibraryLog(nullptr);
}

void GnsTransport::CloseNetwork(Network& network)
{
    if (network.sockets == nullptr)
    {
        return;
    }
    if (network.listenSocket != k_HSteamListenSocket_Invalid)
    {
        network.sockets->CloseListenSocket(network.listenSocket);
    }
    if (network.pollGroup != k_HSteamNetPollGroup_Invalid)
    {
        network.sockets->DestroyPollGroup(network.pollGroup);
    }
    network = Network();
}

std::optional<NetworkAddress> GnsTransport::Resolve(const std::string& hostName, std::uint16_t port,
                                                    std::string& errorMessage)
{
    if (hostName.starts_with(NetworkAddress::SteamPrefix))
    {
        const std::optional<NetworkAddress> address = NetworkAddress::ParseSteam(hostName);
        if (!address)
        {
            errorMessage = "not a Steam ID: " + hostName;
        }
        return address;
    }
    if (const std::optional<std::uint32_t> ipAddress = NetworkAddress::ParseIpAddress(hostName))
    {
        return NetworkAddress{*ipAddress, port};
    }
    WSADATA winsockData;
    if (WSAStartup(MAKEWORD(2, 2), &winsockData) != 0)
    {
        errorMessage = "WSAStartup failed";
        return std::nullopt;
    }
    addrinfo hints{};
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    addrinfo* found = nullptr;
    std::optional<NetworkAddress> address;
    if (getaddrinfo(hostName.c_str(), nullptr, &hints, &found) == 0 && found != nullptr)
    {
        const sockaddr_in* socketAddress = reinterpret_cast<const sockaddr_in*>(found->ai_addr);
        address = NetworkAddress{ntohl(socketAddress->sin_addr.s_addr), port};
        freeaddrinfo(found);
    }
    else
    {
        errorMessage = "no address found for " + hostName;
    }
    WSACleanup();
    return address;
}

bool GnsTransport::Connect(const NetworkAddress& peer)
{
    if (!open)
    {
        return false;
    }
    Disconnect(peer);
    const Network& network = peer.IsSteam() ? steam : library;
    if (network.sockets == nullptr)
    {
        if (log)
        {
            log("network: " + peer.ToString() + " is reached through Steam, which is not running here");
        }
        return false;
    }
    HSteamNetConnection connection = k_HSteamNetConnection_Invalid;
    if (peer.IsSteam())
    {
        LogSteamStatus("connecting to " + peer.ToString());
        SteamNetworkingIdentity identity;
        identity.SetSteamID64(peer.steamId);
        connection = network.sockets->ConnectP2P(identity, SteamVirtualPort, 0, nullptr);
    }
    else
    {
        connection = network.sockets->ConnectByIPAddress(ToLibraryAddress(peer), 0, nullptr);
    }
    if (connection == k_HSteamNetConnection_Invalid)
    {
        return false;
    }
    // known before its first message reaches the poll group, which the receiving thread reads
    const std::lock_guard lock(receiveMutex);
    Remember(peer, {network.sockets, connection});
    network.sockets->SetConnectionPollGroup(connection, network.pollGroup);
    return true;
}

void GnsTransport::Disconnect(const NetworkAddress& peer)
{
    const auto connection = connections.find(peer);
    if (!open || connection == connections.end())
    {
        return;
    }
    connection->second.sockets->CloseConnection(connection->second.handle, k_ESteamNetConnectionEnd_App_Generic,
                                                "disconnected", true);
    const std::lock_guard lock(receiveMutex);
    Forget(peer);
    DropReceived(peer);  // (a client the host removed: a Hello of it still here would make it a client again)
}

void GnsTransport::Remember(const NetworkAddress& peer, const Connection& connection)
{
    connections[peer] = connection;
    peers[ConnectionKey{connection.sockets, connection.handle}] = peer;
}

void GnsTransport::Forget(const NetworkAddress& peer)
{
    if (const auto connection = connections.find(peer); connection != connections.end())
    {
        peers.erase(ConnectionKey{connection->second.sockets, connection->second.handle});
        connections.erase(connection);
    }
}

void GnsTransport::QueueClosed(const Closed& closed)
{
    received.push_back({closed.peer, {}, true, closed});
}

void GnsTransport::DropReceived(const NetworkAddress& peer)
{
    std::erase_if(received, [this, &peer](const Received& entry)
    {
        const bool dropped = entry.peer == peer && !entry.closed;
        queuedUnreliable -= dropped && !entry.reliable ? 1 : 0;
        return dropped;
    });
    queuedReliableBytes.erase(peer);
}

void GnsTransport::CloseMisbehaving()
{
    const auto now = std::chrono::steady_clock::now();
    std::vector<NetworkAddress> ended;
    for (const auto& [peer, connection] : connections)
    {
        if (connection.overflowed ||
            (connection.unansweredSince && now - *connection.unansweredSince > UnansweredConnectionTime))
        {
            ended.push_back(peer);
        }
    }
    for (const NetworkAddress& peer : ended)
    {
        const Connection connection = connections.at(peer);
        if (log)
        {
            log("network: the connection of " + peer.ToString() +
                (connection.overflowed ? " is closed: it sent more than this game has read"
                                       : " is closed: nothing it sent was taken (no Hello)"));
        }
        connection.sockets->CloseConnection(connection.handle, k_ESteamNetConnectionEnd_App_Generic,
                                            connection.overflowed ? "too much sent" : "not taken", false);
        Forget(peer);
        if (connection.overflowed)
        {
            QueueClosed({peer, false, Failure::None});  // its peer may be a client (an unanswered one never was)
        }
    }
}

bool GnsTransport::Send(const NetworkAddress& peer, std::span<const std::uint8_t> message, Delivery delivery)
{
    const auto connection = connections.find(peer);
    if (!open || connection == connections.end())
    {
        return false;
    }
    connection->second.unansweredSince.reset();  // this game took the peer (or tells it why not)
    // an unreliable message (a truck's state, the world's snapshots, a voice frame) that cannot go
    // out at once is dropped, not queued behind what is pending (a peer that read nothing for
    // minutes): queued, it would arrive old, after the backlog, and the next one is due anyway
    const int flags =
        delivery == Delivery::Reliable ? k_nSteamNetworkingSend_Reliable : k_nSteamNetworkingSend_UnreliableNoDelay;
    const EResult result = connection->second.sockets->SendMessageToConnection(
        connection->second.handle, message.data(), static_cast<std::uint32_t>(message.size()), flags, nullptr);
    if (result != k_EResultOK && delivery == Delivery::Reliable && log)
    {
        log("network: a reliable message to " + peer.ToString() + " was not sent (" +
            std::to_string(static_cast<int>(result)) + ")");
    }
    if (result == k_EResultLimitExceeded && delivery == Delivery::Reliable)
    {
        // More waits to be sent than the connection's send buffer holds. The peer takes its reliable messages in
        // their order and by their numbers, so one left out is a gap its game waits at for good, connected all
        // the while. The connection ends here instead, as one that timed out: the peer may join again and gets
        // everything anew.
        if (log)
        {
            log("network: the connection to " + peer.ToString() + " is closed: its send buffer is full");
        }
        connection->second.sockets->CloseConnection(connection->second.handle, k_ESteamNetConnectionEnd_App_Generic,
                                                    "send buffer full", false);
        const std::lock_guard lock(receiveMutex);
        Forget(peer);
        QueueClosed({peer, false, Failure::None});
    }
    return result == k_EResultOK;
}

bool GnsTransport::Receive(NetworkAddress& peer, std::vector<std::uint8_t>& message)
{
    if (!open)
    {
        return false;
    }
    std::unique_lock lock(receiveMutex);
    if (received.empty())
    {
        // the connections' changes (OnConnectionStatusChanged), outside the lock their handler takes
        lock.unlock();
        for (const Network* network : {&library, &steam})
        {
            if (network->sockets != nullptr)
            {
                network->sockets->RunCallbacks();
            }
        }
        lock.lock();
        CloseMisbehaving();
        ReceiveFrom(library);
        ReceiveFrom(steam);
    }
    if (droppedUnreliable != 0 && log)
    {
        log(std::format("network: {} unreliable messages dropped: {} were waiting for the game to read them",
                        droppedUnreliable, MaximumQueuedUnreliable));
    }
    droppedUnreliable = 0;
    if (received.empty())
    {
        return false;
    }
    Received& front = received.front();
    if (front.closed)
    {
        // what came after it waits until it is taken: the peer's next connection's messages are a new client's
        closedConnections.push_back(*front.closed);
        received.pop_front();
        return false;
    }
    peer = front.peer;
    message = std::move(front.bytes);
    if (!front.reliable)
    {
        --queuedUnreliable;
    }
    else if (const auto bytes = queuedReliableBytes.find(peer); bytes != queuedReliableBytes.end())
    {
        bytes->second -= std::min(bytes->second, message.size());
        if (bytes->second == 0)
        {
            queuedReliableBytes.erase(bytes);
        }
    }
    received.pop_front();
    return true;
}

void GnsTransport::ReceiveFrom(const Network& network)
{
    if (!open || network.sockets == nullptr)
    {
        return;
    }
    SteamNetworkingMessage_t* messages[MaximumMessagesAtOnce];
    int count = 0;
    do
    {
        count = network.sockets->ReceiveMessagesOnPollGroup(network.pollGroup, messages, MaximumMessagesAtOnce);
        for (int index = 0; index < count; ++index)
        {
            SteamNetworkingMessage_t* const message = messages[index];
            const bool reliable = (message->m_nFlags & k_nSteamNetworkingSend_Reliable) != 0;
            const std::size_t size = static_cast<std::size_t>(message->m_cbSize);
            const auto source = peers.find(ConnectionKey{network.sockets, message->m_conn});
            // (none: a connection that ended, or that sent too much: the rest of it is dropped)
            Connection* const connection = source != peers.end() ? &connections.at(source->second) : nullptr;
            if (connection != nullptr && !connection->overflowed)
            {
                if (!reliable && queuedUnreliable >= MaximumQueuedUnreliable)
                {
                    ++droppedUnreliable;
                }
                else if (reliable && (queuedReliableBytes[source->second] += size) > MaximumQueuedReliableBytes)
                {
                    connection->overflowed = true;  // the main thread closes it (CloseMisbehaving)
                    DropReceived(source->second);
                }
                else
                {
                    const auto* const data = static_cast<const std::uint8_t*>(message->m_pData);
                    received.push_back({source->second, std::vector<std::uint8_t>(data, data + size), reliable});
                    queuedUnreliable += reliable ? 0 : 1;
                }
            }
            message->Release();
        }
    } while (count == MaximumMessagesAtOnce);
}

bool GnsTransport::TakeClosed(Closed& closed)
{
    if (closedConnections.empty())
    {
        return false;
    }
    closed = closedConnections.front();
    closedConnections.pop_front();
    return true;
}

std::optional<double> GnsTransport::GetPing(const NetworkAddress& peer) const
{
    const auto connection = connections.find(peer);
    if (!open || connection == connections.end())
    {
        return std::nullopt;
    }
    SteamNetConnectionRealTimeStatus_t status{};
    if (connection->second.sockets->GetConnectionRealTimeStatus(connection->second.handle, &status, 0, nullptr) !=
            k_EResultOK ||
        status.m_nPing < 0)
    {
        return std::nullopt;
    }
    return status.m_nPing / 1000.0;
}

void GnsTransport::OnConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t* change)
{
    if (active != nullptr && change != nullptr)
    {
        active->HandleConnectionStatusChanged(active->library, *change);
    }
}

void GnsTransport::OnSteamConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t* change)
{
    if (active != nullptr && change != nullptr && active->steam.sockets != nullptr)
    {
        active->HandleConnectionStatusChanged(active->steam, *change);
    }
}

void GnsTransport::HandleConnectionStatusChanged(const Network& network,
                                                 const SteamNetConnectionStatusChangedCallback_t& change)
{
    ISteamNetworkingSockets* const sockets = network.sockets;
    if (log)
    {
        log(std::format("network: {}: {} -> {} ({})", change.m_info.m_szConnectionDescription, DescribeState(change.m_eOldState),
                        DescribeState(change.m_info.m_eState), sockets == steam.sockets ? "Steam" : "IP"));
    }
    switch (change.m_info.m_eState)
    {
    case k_ESteamNetworkingConnectionState_Connected:
        // the route it took: a direct one or which relay
        if (sockets == steam.sockets)
        {
            LogDetails(network, change.m_hConn, change.m_info.m_szConnectionDescription);
        }
        break;
    case k_ESteamNetworkingConnectionState_Connecting:
        // a client connects to this host (its own Connect's comes here too: nothing to do)
        if (change.m_info.m_hListenSocket != k_HSteamListenSocket_Invalid)
        {
            const NetworkAddress peer = ToAddress(change.m_info, sockets == steam.sockets);
            const auto old = connections.find(peer);
            const bool replaces =
                old != connections.end() && (old->second.sockets != sockets || old->second.handle != change.m_hConn);
            if (!replaces && connections.size() >= incomingLimit)
            {
                if (log)
                {
                    log(std::format("network: the connection of {} is refused: {} are open, at most", peer.ToString(),
                                    connections.size()));
                }
                sockets->CloseConnection(change.m_hConn, k_ESteamNetConnectionEnd_App_Generic, "full", false);
                return;
            }
            if (sockets->AcceptConnection(change.m_hConn) != k_EResultOK)
            {
                if (log)
                {
                    log("network: the connection of " + peer.ToString() + " could not be accepted");
                }
                sockets->CloseConnection(change.m_hConn, k_ESteamNetConnectionEnd_App_Generic, "not accepted", false);
                return;
            }
            // known before its first message reaches the poll group, which the receiving thread reads
            const std::lock_guard lock(receiveMutex);
            if (replaces)
            {
                // the peer's game connected again (it started anew while its old connection has not timed out yet): the
                // old one ends here, before anything of the new one, which is a new client's
                if (log)
                {
                    log("network: " + peer.ToString() + " connected again: its connection before is closed");
                }
                old->second.sockets->CloseConnection(old->second.handle, k_ESteamNetConnectionEnd_App_Generic,
                                                     "replaced", false);
                Forget(peer);
                QueueClosed({peer, false, Failure::None});
            }
            Remember(peer, {sockets, change.m_hConn, std::chrono::steady_clock::now()});
            sockets->SetConnectionPollGroup(change.m_hConn, network.pollGroup);
        }
        break;
    case k_ESteamNetworkingConnectionState_ClosedByPeer:
    case k_ESteamNetworkingConnectionState_ProblemDetectedLocally:
    {
        const bool byPeer = change.m_info.m_eState == k_ESteamNetworkingConnectionState_ClosedByPeer;
        if (log)
        {
            log(std::format("network: {} ended, reason {}: {}", change.m_info.m_szConnectionDescription, change.m_info.m_eEndReason,
                            change.m_info.m_szEndDebug));
        }
        LogDetails(network, change.m_hConn, change.m_info.m_szConnectionDescription);
        if (const std::optional<NetworkAddress> peer = FindPeer(sockets, change.m_hConn))
        {
            // ended before it was up: the state it left says so
            const bool wasUp = change.m_eOldState == k_ESteamNetworkingConnectionState_Connected;
            const Failure failure = byPeer || wasUp                        ? Failure::None
                                    : sockets == steam.sockets && !IsSteamReady() ? Failure::SteamUnavailable
                                                                                  : Failure::NoAnswer;
            {
                // after what it sent before (already received, not read yet: a Leave, the host's JoinRefused)
                const std::lock_guard lock(receiveMutex);
                Forget(*peer);
                QueueClosed({*peer, byPeer, failure});
            }
            if (log)
            {
                log("network: the connection to " + peer->ToString() + (byPeer ? " was closed by it (" : " ended (") +
                    change.m_info.m_szEndDebug + ")");
            }
        }
        sockets->CloseConnection(change.m_hConn, k_ESteamNetConnectionEnd_App_Generic, nullptr, false);
        break;
    }
    default:
        break;
    }
}

std::optional<NetworkAddress> GnsTransport::FindPeer(const ISteamNetworkingSockets* sockets, std::uint32_t connection) const
{
    const auto peer = peers.find(ConnectionKey{sockets, connection});
    return peer != peers.end() ? std::optional<NetworkAddress>(peer->second) : std::nullopt;
}
