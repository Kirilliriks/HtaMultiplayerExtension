// ControlServer.cpp

#include "ControlServer.h"

#include "logging/Log.h"

#include <winsock2.h>
#include <ws2tcpip.h>

#include <algorithm>
#include <atomic>
#include <deque>
#include <format>
#include <mutex>
#include <thread>

namespace
{
    constexpr std::size_t MaximumLineLength = 64 * 1024;  // a longer line closes the connection
}

struct ControlServer::State
{
    std::atomic<SOCKET> listener = INVALID_SOCKET;
    std::atomic<bool> stopping = false;
    std::mutex lock;
    SOCKET client = INVALID_SOCKET;  // the connected client (lock)
    std::uint64_t connection = 0;    // its number (lock)
    std::deque<Request> requests;    // its commands not taken yet (lock)

    void Run();
    void Serve(SOCKET socket, std::uint64_t number);
};

ControlServer::~ControlServer()
{
    Stop();
}

bool ControlServer::Start(std::uint16_t port, std::string& errorMessage)
{
    WSADATA data{};
    if (const int result = WSAStartup(MAKEWORD(2, 2), &data); result != 0)
    {
        errorMessage = std::format("WSAStartup failed ({})", result);
        return false;
    }
    const SOCKET listener = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    sockaddr_in address{};
    address.sin_family = AF_INET;
    address.sin_port = htons(port);
    address.sin_addr.s_addr = htonl(INADDR_LOOPBACK);
    if (listener == INVALID_SOCKET || bind(listener, reinterpret_cast<const sockaddr*>(&address), sizeof(address)) != 0 ||
        listen(listener, 1) != 0)
    {
        errorMessage = std::format("127.0.0.1:{} cannot be listened on (error {})", port, WSAGetLastError());
        if (listener != INVALID_SOCKET)
        {
            closesocket(listener);
        }
        return false;
    }
    state = std::make_shared<State>();
    state->listener = listener;
    std::thread([shared = state] { shared->Run(); }).detach();
    return true;
}

void ControlServer::Stop()
{
    if (!state)
    {
        return;
    }
    state->stopping = true;
    if (const SOCKET listener = state->listener.exchange(INVALID_SOCKET); listener != INVALID_SOCKET)
    {
        closesocket(listener);
    }
    std::lock_guard guard(state->lock);
    if (state->client != INVALID_SOCKET)
    {
        closesocket(state->client);
        state->client = INVALID_SOCKET;
    }
    state.reset();
}

std::optional<ControlServer::Request> ControlServer::Take()
{
    if (!state)
    {
        return std::nullopt;
    }
    std::lock_guard guard(state->lock);
    if (state->requests.empty())
    {
        return std::nullopt;
    }
    Request request = std::move(state->requests.front());
    state->requests.pop_front();
    return request;
}

void ControlServer::Reply(const Request& request, std::string_view answer)
{
    if (!state)
    {
        return;
    }
    // its lines, a line "." after the last; a line of its own that starts with "." gets another one
    std::string text;
    for (std::size_t start = 0; start <= answer.size();)
    {
        const std::size_t end = std::min(answer.find('\n', start), answer.size());
        std::string_view line = answer.substr(start, end - start);
        if (!line.empty() && line.back() == '\r')
        {
            line.remove_suffix(1);
        }
        text += line.starts_with('.') ? "." : "";
        text += line;
        text += '\n';
        start = end + 1;
    }
    text += ".\n";
    std::lock_guard guard(state->lock);
    if (state->client == INVALID_SOCKET || state->connection != request.connection)
    {
        return;
    }
    for (std::size_t sent = 0; sent < text.size();)
    {
        const int result = send(state->client, text.data() + sent, static_cast<int>(text.size() - sent), 0);
        if (result <= 0)
        {
            return;  // the client has gone: its reading side closes the socket
        }
        sent += static_cast<std::size_t>(result);
    }
}

void ControlServer::State::Run()
{
    for (std::uint64_t number = 1; !stopping; ++number)
    {
        const SOCKET socket = accept(listener, nullptr, nullptr);
        if (socket == INVALID_SOCKET)
        {
            if (!stopping)
            {
                Log::Write("test control: no more clients (accept failed, error {})", WSAGetLastError());
            }
            return;
        }
        Serve(socket, number);
    }
}

void ControlServer::State::Serve(SOCKET socket, std::uint64_t number)
{
    {
        std::lock_guard guard(lock);
        client = socket;
        connection = number;
        requests.clear();  // a former client's commands are not run for this one
    }
    Log::Write("test control: client {} connected", number);
    std::string buffer;
    char chunk[4096];
    bool first = true;
    bool refused = false;
    while (!stopping && !refused)
    {
        const int received = recv(socket, chunk, sizeof(chunk), 0);
        if (received <= 0)
        {
            break;
        }
        buffer.append(chunk, static_cast<std::size_t>(received));
        for (std::size_t end = buffer.find('\n'); end != std::string::npos; end = buffer.find('\n'))
        {
            std::string line = buffer.substr(0, end);
            buffer.erase(0, end + 1);
            if (!line.empty() && line.back() == '\r')
            {
                line.pop_back();
            }
            // "POST / HTTP/1.1": a browser's request (a page's fetch), whose body could hold a command
            if (first && line.find("HTTP/") != std::string::npos)
            {
                Log::Write("test control: client {} sent an HTTP request: closed", number);
                refused = true;
                break;
            }
            if (!line.empty())
            {
                first = false;
                std::lock_guard guard(lock);
                requests.push_back({number, std::move(line)});
            }
        }
        if (buffer.size() > MaximumLineLength)
        {
            Log::Write("test control: client {} sent a line over {} bytes: closed", number, MaximumLineLength);
            break;
        }
    }
    std::lock_guard guard(lock);
    if (client == socket)
    {
        closesocket(socket);
        client = INVALID_SOCKET;
    }
    Log::Write("test control: client {} gone", number);
}
