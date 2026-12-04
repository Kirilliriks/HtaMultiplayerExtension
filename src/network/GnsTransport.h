// GnsTransport.h - the connections over GameNetworkingSockets (Valve's open-source library):
// reliable and unreliable messages over UDP, encrypted. The library's own thread keeps the connections
// alive and times out a silent one, also while the game's thread is busy (a level's load). The
// transport's receiving thread takes every arrived message off the library's queue at once into its
// own, which the game's main thread reads: the library's queue holds 1000 messages a connection and
// drops what comes over that, so a game thread that reads nothing for a while (a load, a stall) would
// lose them. Connections and their changes are the main thread's. One at a time in the process: the
// library's callbacks are global.
//
// With Steam (SteamPlatform started) the same connections go over Steam's networking too, the same
// interface from Steam's steam_api.dll: P2P to a peer's Steam ID (NetworkAddress::IsSteam), through
// Steam's relays when no direct route is found. A host listens on both, so players join it by IP
// and through Steam at once.
//
// A peer is its Steam ID over Steam (Steam's certificate proves it) and its IP address and port over the library.
// One peer has one connection: a new one from the same peer ends the old one, whose Closed comes before anything
// the new one sent.

#pragma once

#include "network/NetworkTransport.h"

#include <atomic>
#include <chrono>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <mutex>
#include <optional>
#include <string>
#include <thread>
#include <vector>

class ISteamNetworkingSockets;
class ISteamNetworkingUtils;
class SteamPlatform;
struct SteamNetConnectionStatusChangedCallback_t;

class GnsTransport final : public NetworkTransport
{
public:
    using LogFunction = std::function<void(const std::string& message)>;

    GnsTransport() = default;
    // Leaves the library as it is: at the game's end (the extension's unload) its thread is not
    // joined under the loader lock, nor the receiving thread (at the process's exit it is already
    // ended); Close is the way to end the connections and the receiving.
    ~GnsTransport() override;

    GnsTransport(const GnsTransport&) = delete;
    GnsTransport& operator=(const GnsTransport&) = delete;

    // listenPort: the host's port, which clients connect to; 0: a client (no listening). steam:
    // Steam's networking besides (null or not started: IP only); a host then listens for Steam P2P
    // too. log gets the connections' changes, the library's warnings and Steam's own account of its
    // connections, its relays and its certificate (also from their threads).
    // False with errorMessage when it cannot.
    bool Open(std::uint16_t listenPort, const SteamPlatform* steam, LogFunction log, std::string& errorMessage);
    // Ends every connection (what was sent reliably still goes out) and the listening.
    void Close();
    bool IsOpen() const { return open; }

    // The address of "steam:<Steam ID>", a host name or "a.b.c.d" (blocks while a name is looked up).
    static std::optional<NetworkAddress> Resolve(const std::string& hostName, std::uint16_t port,
                                                 std::string& errorMessage);

    bool Connect(const NetworkAddress& peer) override;
    void Disconnect(const NetworkAddress& peer) override;
    void SetIncomingLimit(std::size_t maximum) override { incomingLimit = maximum; }
    bool Send(const NetworkAddress& peer, std::span<const std::uint8_t> message, Delivery delivery) override;
    bool Receive(NetworkAddress& peer, std::vector<std::uint8_t>& message) override;
    bool TakeClosed(Closed& closed) override;
    std::optional<double> GetPing(const NetworkAddress& peer) const override;

private:
    // what may wait to be sent on one connection: a client's spawn brings the host's whole scene
    static constexpr int SendBufferBytes = 8 * 1024 * 1024;
    static constexpr int MaximumMessagesAtOnce = 64;
    static constexpr unsigned ReceiveIntervalMilliseconds = 2;  // the receiving thread's wait between takes
    // Unreliable messages kept for a main thread that reads none (a truck's state, the world's snapshots,
    // a voice frame): the next one is due anyway, and every second of a stall adds hundreds. Reliable
    // ones are kept, as the library would keep them, ...
    static constexpr std::size_t MaximumQueuedUnreliable = 4096;
    // ... up to this many bytes of one peer: a peer that sends more than a stalled game reads ends its connection
    // (one left out would be a gap in their order), so it cannot fill this process's memory.
    static constexpr std::size_t MaximumQueuedReliableBytes = 16 * 1024 * 1024;
    // An accepted connection this game sends nothing to this long is closed: a host answers a client's Hello at once
    // (its Welcome, or the refusal before it closes the connection), so a peer that sends no Hello it takes, or nothing
    // it can read, would keep a place of the incoming limit.
    static constexpr auto UnansweredConnectionTime = std::chrono::seconds(30);
    // What Steam's relay route counts as slower when a P2P connection chooses its route. Without it a relay
    // a few milliseconds faster takes the place of a working direct route, and a relay that stops carrying one
    // direction is not noticed by the side that sends: it still hears the other side.
    static constexpr int SteamRelayPenaltyMilliseconds = 50;

    struct Received
    {
        NetworkAddress peer;
        std::vector<std::uint8_t> bytes;
        bool reliable = false;
        // no message: the peer's connection ended here, after what it sent before (Receive hands it to TakeClosed)
        std::optional<Closed> closed;
    };

    // A connection: of the library (IP) or of Steam; the handles of the two do not tell them apart.
    struct Connection
    {
        ISteamNetworkingSockets* sockets = nullptr;
        std::uint32_t handle = 0;  // HSteamNetConnection
        // an accepted one this game has sent nothing to yet, since then (the main thread's)
        std::optional<std::chrono::steady_clock::time_point> unansweredSince;
        // under receiveMutex: it sent more than MaximumQueuedReliableBytes (the receiving thread sets it, the main
        // thread closes it)
        bool overflowed = false;
    };

    // One of the two networks: its interface, listen socket and poll group.
    struct Network
    {
        ISteamNetworkingSockets* sockets = nullptr;  // null: not used
        std::uint32_t listenSocket = 0;              // HSteamListenSocket (0: none)
        std::uint32_t pollGroup = 0;                 // HSteamNetPollGroup: every connection's messages
    };

    static void OnConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t* change);
    static void OnSteamConnectionStatusChanged(SteamNetConnectionStatusChangedCallback_t* change);
    void HandleConnectionStatusChanged(const Network& network, const SteamNetConnectionStatusChangedCallback_t& change);
    std::optional<NetworkAddress> FindPeer(const ISteamNetworkingSockets* sockets, std::uint32_t connection) const;
    // under receiveMutex: a connection known by its peer and by its handle, or forgotten; a connection that ended, in
    // its place among the messages received
    void Remember(const NetworkAddress& peer, const Connection& connection);
    void Forget(const NetworkAddress& peer);
    void QueueClosed(const Closed& closed);
    // under receiveMutex: what the peer sent and Receive has not returned is dropped
    void DropReceived(const NetworkAddress& peer);
    // under receiveMutex: the connections that sent too much, and the ones this game has not answered, are closed
    void CloseMisbehaving();
    void ReceiveFrom(const Network& network);  // under receiveMutex
    void RunReceiving();
    void StopReceiving();
    void CloseNetwork(Network& network);
    void LogSteamStatus(const std::string& when) const;
    bool IsSteamReady() const;
    void LogDetails(const Network& network, std::uint32_t connection, const std::string& peer) const;

    bool open = false;
    LogFunction log;
    Network library;  // IP
    Network steam;    // Steam P2P
    ISteamNetworkingUtils* steamUtils = nullptr;
    // Changed only by the main thread, under receiveMutex: the receiving thread reads them (and sets a Connection's
    // overflowed, under receiveMutex). peers: each connection's peer by its key.
    std::map<NetworkAddress, Connection> connections;
    using ConnectionKey = std::pair<const ISteamNetworkingSockets*, std::uint32_t>;  // its interface, its handle
    std::map<ConnectionKey, NetworkAddress> peers;
    std::size_t incomingLimit = SIZE_MAX;  // SetIncomingLimit: connections at most
    // The receiving thread's and the main thread's takes, in the order the library gave them.
    std::mutex receiveMutex;
    std::deque<Received> received;          // under receiveMutex
    std::size_t queuedUnreliable = 0;       // under receiveMutex: those of received
    std::size_t droppedUnreliable = 0;      // under receiveMutex: over MaximumQueuedUnreliable, not logged yet
    std::map<NetworkAddress, std::size_t> queuedReliableBytes;  // under receiveMutex: those of received, by peer
    std::thread receiver;
    std::atomic<bool> receiving = false;
    std::deque<Closed> closedConnections;

    static inline GnsTransport* active = nullptr;  // the open one (the library's callbacks)
};
