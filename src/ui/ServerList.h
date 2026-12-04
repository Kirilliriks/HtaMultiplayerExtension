// ServerList.h
//
// The servers the player saved in the server list window, kept in
// data\extensions\multiplayer-extension\servers.toml:
//
//     [[server]]
//     name = "Alice"
//     address = "192.168.1.10"   # an IPv4 address, a host name or "steam:<Steam ID>"
//     port = 27015               # not used for a Steam ID

#pragma once

#include <cstdint>
#include <filesystem>
#include <string>
#include <vector>

struct ServerEntry
{
    std::string name;
    std::string address;
    std::uint16_t port = 0;

    std::string Describe() const;  // "name - address:port" ("name - steam:<Steam ID>"), a line of the list
};

class ServerList
{
public:
    // Reads the file (none yet: an empty list). A file that does not parse is logged and copied to
    // servers.toml.damaged, as the list's next save writes only what was read.
    void Load(const std::filesystem::path& filePath);
    bool Save() const;

    const std::vector<ServerEntry>& GetEntries() const { return entries; }
    void Add(ServerEntry entry);
    void Remove(std::size_t index);

private:
    std::filesystem::path filePath;
    std::vector<ServerEntry> entries;
};
