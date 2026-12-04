// ServerList.cpp

#include "configuration/TomlGameText.h"
#include "tools/PathText.h"
#include "configuration/WholeFile.h"
#include "ui/ServerList.h"

#include "logging/Log.h"
#include "network/NetworkAddress.h"

#include <toml++/toml.hpp>

#include <format>
#include <fstream>
#include <sstream>

std::string ServerEntry::Describe() const
{
    if (address.starts_with(NetworkAddress::SteamPrefix))
    {
        return std::format("{} - {}", name, address);
    }
    return std::format("{} - {}:{}", name, address, port);
}

void ServerList::Load(const std::filesystem::path& newFilePath)
{
    filePath = newFilePath;
    entries.clear();
    if (std::error_code accessError; !std::filesystem::exists(filePath, accessError))
    {
        return;
    }
    toml::parse_result parsed = toml::parse_file(filePath.u8string());
    if (!parsed)
    {
        std::filesystem::path kept = filePath;
        kept += ".damaged";
        std::error_code error;
        std::filesystem::copy_file(filePath, kept, std::filesystem::copy_options::overwrite_existing, error);
        Log::Write("server list {} not read: line {}: {}; {}", PathText(filePath), parsed.error().source().begin.line,
                   parsed.error().description(), error ? "NOT kept: " + error.message() : "kept as " + PathText(kept));
        return;
    }
    const toml::array* servers = parsed.table()["server"].as_array();
    if (servers == nullptr)
    {
        return;
    }
    for (const toml::node& node : *servers)
    {
        const toml::table* server = node.as_table();
        if (server == nullptr)
        {
            continue;
        }
        ServerEntry entry;
        entry.name = TomlGameText::Read(*server, "name");
        entry.address = (*server)["address"].value_or(std::string());
        const std::int64_t port = (*server)["port"].value_or(std::int64_t{0});
        if (entry.address.empty() || port < 1 || port > 65535)
        {
            Log::Write("server list: an entry without address or port 1..65535 skipped ('{}')", entry.name);
            continue;
        }
        entry.port = static_cast<std::uint16_t>(port);
        if (entry.name.empty())
        {
            entry.name = entry.address;
        }
        entries.push_back(std::move(entry));
    }
}

bool ServerList::Save() const
{
    toml::array servers;
    for (const ServerEntry& entry : entries)
    {
        toml::table server{{"address", entry.address}, {"port", entry.port}};
        TomlGameText::Write(server, "name", entry.name);  // as its player typed it in the game
        servers.push_back(std::move(server));
    }
    std::ostringstream text;
    text << "# Multiplayer Extension: the servers of the server list (main menu, \"Multiplayer Extension\").\n\n";
    text << toml::table{{"server", std::move(servers)}} << "\n";
    if (!WriteWholeFile(filePath, text.str()))
    {
        Log::Write("server list not saved to {}", PathText(filePath));
        return false;
    }
    return true;
}

void ServerList::Add(ServerEntry entry)
{
    entries.push_back(std::move(entry));
}

void ServerList::Remove(std::size_t index)
{
    if (index < entries.size())
    {
        entries.erase(entries.begin() + static_cast<std::ptrdiff_t>(index));
    }
}
