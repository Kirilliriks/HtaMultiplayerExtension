// RequestQueue.h
//
// A client's requests of one kind to the server (a town's gate, a gun's reload, a talk's step, a vote, an inventory
// window, a town deal), one at a time: each is numbered from 1, the first waiting one is sent, and the next one goes
// once the server answers it. The connection is reliable (each message arrives once and in order), so no request is
// sent twice.
// The server takes the numbers in order and answers only a request it could read: one its reader refuses would keep
// its number for good, and every later request would wait behind it. Both games read with the same code, so a request
// this game cannot read back is not queued.

#pragma once

#include "network/NetworkProtocol.h"

#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <optional>
#include <string>
#include <utility>

// What the queues of one session share: how a message goes to the server, and the session's log.
struct RequestLink
{
    std::function<void(const NetworkProtocol::Message& message)> send;
    std::function<void(const std::string& line)> log;
};

template <class Request>
class RequestQueue
{
public:
    // The request's message with that number.
    using Maker = std::function<NetworkProtocol::Message(std::uint32_t sequence, const Request& request)>;

    RequestQueue(std::size_t maximum, const RequestLink& link, Maker maker) : maximum(maximum), link(link), maker(std::move(maker))
    {
    }

    // Queued, and sent when none waits. False when maximum wait already or the protocol cannot read it (the request
    // is dropped).
    bool Push(Request request)
    {
        if (waiting.size() >= maximum)
        {
            return false;
        }
        if (!IsReadable(request))
        {
            return false;
        }
        waiting.push_back(std::move(request));
        if (waiting.size() == 1)
        {
            SendFirst();
        }
        return true;
    }

    // The newest request not sent yet, which a newer one of the same purpose may replace (ReplaceUnsent); null when
    // none waits behind the one on its way.
    const Request* GetUnsent() const { return waiting.size() > 1 ? &waiting.back() : nullptr; }

    // False when there is none or the protocol cannot read the new one (the unsent one stays).
    bool ReplaceUnsent(Request request)
    {
        if (waiting.size() < 2 || !IsReadable(request))
        {
            return false;
        }
        waiting.back() = std::move(request);
        return true;
    }

    // The server's answer to that number: the request it answers (the next one goes), or nothing for another number.
    std::optional<Request> Answer(std::uint32_t sequence)
    {
        if (waiting.empty() || sequence != answered + 1)
        {
            return std::nullopt;
        }
        Request request = std::move(waiting.front());
        waiting.pop_front();
        ++answered;
        SendFirst();
        return request;
    }

    // Every request up to that number answered at once (an answer that names the newest request the server took).
    void AnswerUpTo(std::uint32_t sequence)
    {
        if (waiting.empty() || sequence <= answered)
        {
            return;
        }
        while (!waiting.empty() && answered < sequence)
        {
            waiting.pop_front();
            ++answered;
        }
        SendFirst();
    }

    bool IsEmpty() const { return waiting.empty(); }

    // A new connection: the server counts from 1 again.
    void Clear()
    {
        waiting.clear();
        answered = 0;
    }

private:
    bool IsReadable(const Request& request) const
    {
        NetworkProtocol::Message read;
        std::string failure;
        if (NetworkProtocol::Decode(NetworkProtocol::Encode(maker(1, request)), read, &failure))
        {
            return true;
        }
        link.log("a request to the server is dropped: the protocol does not read it (" + failure + ")");
        return false;
    }

    void SendFirst()
    {
        if (!waiting.empty())
        {
            link.send(maker(answered + 1, waiting.front()));
        }
    }

    std::size_t maximum;
    const RequestLink& link;
    Maker maker;
    std::deque<Request> waiting;  // the first is on its way
    std::uint32_t answered = 0;   // the first waiting one's number is one more
};
