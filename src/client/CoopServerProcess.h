// CoopServerProcess.h
//
// The dedicated co-op server a player's Host Cooperative starts: a second hta.exe of this game's
// folder (the same profile and saves), started with -mode=coop (hidden and silent: it reads
// coop-mode.toml, see MultiplayerExtension.cpp), -difficulty=<level> (a new game's) or
// -save=<folder> (the saved game it loads), and -host-key=<key>, a random key its player sends
// (GetHostRoleKey): the host role is that player's alone, whoever connects first. Its
// player connects to it on this PC; once that player leaves, the server's game ends by itself, and
// this game ends it when it is still there a moment later (EndAfterLeaving). A player that goes back
// to the menu without having left it (its connection never came up, or was lost) does not end it:
// it stays until its window is closed or this game ends. It runs in a job
// object that ends it with this game's process (a crash too); a server still running at the next
// Start (it would hold the port) is ended first.

#pragma once

#include <string>

class CoopServerProcess
{
public:
    CoopServerProcess() = default;
    CoopServerProcess(const CoopServerProcess&) = delete;
    CoopServerProcess& operator=(const CoopServerProcess&) = delete;
    ~CoopServerProcess();

    // Starts the server (difficulty: the new game's level index, -1 the profile's own; save: the
    // saved game's folder name, empty: a new game); false (error: why) when it cannot.
    bool Start(int difficulty, const std::string& save, std::string& error);
    // A server started here that never got its player: it is ended (nobody else knows of it).
    void Terminate();
    // Its host-role player left it (its Leave sent): its game ends by itself; still running
    // EndWaitMilliseconds later (its exit hung), it is ended.
    void EndAfterLeaving();
    // The server started last still runs (it may still be loading: it hosts once its load is done).
    bool IsRunning() const;
    // The key of the server started last.
    const std::string& GetHostRoleKey() const { return hostRoleKey; }

private:
    void End(const char* why);
    void CloseProcess();

    void* process = nullptr;  // the server's process handle (null: none started)
    void* job = nullptr;      // a kill-on-close job: its servers end with this game's process
    std::string hostRoleKey;
};
