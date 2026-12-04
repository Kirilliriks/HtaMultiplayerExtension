// NetworkTransport.h - the connections to the other games and the messages over them.
// GnsTransport (GameNetworkingSockets) is the real one; the session logic only depends on this
// interface. A peer is known by its address. A reliable message arrives once and in order (the
// transport sends it again until the peer has it); an unreliable one may be lost.

#pragma once

#include "network/NetworkAddress.h"

#include <cstddef>
#include <cstdint>
#include <optional>
#include <span>
#include <vector>

class NetworkTransport
{
public:
    enum class Delivery
    {
        Unreliable,
        Reliable,
    };

    // Why a connection that was never up failed.
    enum class Failure
    {
        None,              // it was up, or the peer closed it
        NoAnswer,          // this game could try, and the peer did not answer
        SteamUnavailable,  // this game cannot reach Steam's relays or get its certificate: it could not try
    };

    // A connection that ended: the peer closed it, or it went silent (timed out, a network problem).
    struct Closed
    {
        NetworkAddress peer;
        bool byPeer = false;
        Failure failure = Failure::None;
    };

    virtual ~NetworkTransport() = default;

    // client: opens the connection to the host; what is sent to it waits until it is up. False: it
    // cannot be opened.
    virtual bool Connect(const NetworkAddress& peer) = 0;

    // Ends the connection to the peer once what was sent to it reliably is out (none: nothing). What it sent and
    // Receive has not returned yet is dropped: the caller is done with that peer.
    virtual void Disconnect(const NetworkAddress& peer) = 0;

    // host: at most this many connections open at once; one more that comes is refused. A transport without
    // connections of its own ignores it.
    virtual void SetIncomingLimit([[maybe_unused]] std::size_t maximum) {}

    // False: no connection to the peer, or the message cannot be sent.
    virtual bool Send(const NetworkAddress& peer, std::span<const std::uint8_t> message, Delivery delivery) = 0;

    // False when no message is waiting (never blocks), or when a connection that ended comes first: TakeClosed has
    // it, and what came after it (a new connection's messages of the same peer) follows in the next calls.
    virtual bool Receive(NetworkAddress& peer, std::vector<std::uint8_t>& message) = 0;

    // A connection that ended since the last call; false when none did.
    virtual bool TakeClosed(Closed& closed) = 0;

    // The round trip time to the peer in seconds; nothing while it is not known.
    virtual std::optional<double> GetPing(const NetworkAddress& peer) const = 0;
};
