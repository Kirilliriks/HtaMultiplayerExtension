// BanList.h
//
// The players banned from this server (banned.toml in the extension's folder, next to coop-mode.toml): each by its
// name, compared in any case as the server compares nicknames, and by its Steam ID when it played over Steam. A joining
// player that matches either is refused (ServerSession::SetBanCheck). An admin's Ban adds one and writes the file; an
// entry deleted from the file is lifted at the server's next start.
// shortcut: no IP bans (the players of one PC or LAN share an address, the host-role player's too); add them when a
// server on the internet sees each player's own address.

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <string_view>
#include <vector>

class BanList
{
public:
    // Reads the file (none: nobody is banned).
    void Load(const std::filesystem::path& filePath);
    // steamId: 0 when the player came over IP. False when the file is not written - it could not be, or it could not
    // be read (written, its other bans would be lost): the ban holds while the server runs.
    bool Add(std::string name, std::uint64_t steamId);
    bool IsBanned(std::string_view name, std::uint64_t steamId) const;

private:
    bool Save() const;

    struct Entry
    {
        std::string name;  // as the server showed it (the game's windows-1251)
        std::uint64_t steamId = 0;
    };
    std::filesystem::path filePath;
    std::vector<Entry> entries;
    bool readable = true;  // the file was read, or there was none (Save may write it)
};
