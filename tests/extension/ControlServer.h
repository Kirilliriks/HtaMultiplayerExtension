// ControlServer.h
//
// The test control's TCP port on 127.0.0.1 (never reachable from another computer): one client at
// a time sends one command a line and gets its answer: lines, the first "ok ..." or "error ...",
// then a line "." alone (a line of the answer that starts with "." comes with another "." first).
// A web page the player opens may send to 127.0.0.1 too, but only HTTP: a connection whose first
// line is an HTTP request line is closed before any of its lines is taken as a command.
// Its own thread accepts and reads; the game thread takes the commands (Take) and answers them
// (Reply), so a command runs in the game's frames.

#pragma once

#include <cstdint>
#include <memory>
#include <optional>
#include <string>
#include <string_view>

class ControlServer
{
public:
    struct Request
    {
        std::uint64_t connection = 0;  // which client sent it (a later client's answers go to it only)
        std::string line;
    };

    ControlServer() = default;
    ~ControlServer();
    ControlServer(const ControlServer&) = delete;
    ControlServer& operator=(const ControlServer&) = delete;

    // Listens on 127.0.0.1:port. False (and why in errorMessage) when it cannot.
    bool Start(std::uint16_t port, std::string& errorMessage);
    // Closes the port and the client: the thread ends by itself (it is not waited for: this runs at
    // the extension's end, under the loader lock).
    void Stop();

    // Game thread: the next command, nothing when none waits.
    std::optional<Request> Take();
    // Game thread: the answer to a command, one line or several separated by newlines (dropped
    // when its client has gone).
    void Reply(const Request& request, std::string_view answer);

private:
    struct State;  // shared with the thread, which outlives this object when the game ends
    std::shared_ptr<State> state;
};
