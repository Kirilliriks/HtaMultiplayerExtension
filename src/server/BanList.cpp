// BanList.cpp

#include "server/BanList.h"
#include "tools/PathText.h"

#include "configuration/TomlGameText.h"
#include "configuration/WholeFile.h"
#include "logging/Log.h"
#include "multiplayer/Session.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <charconv>
#include <sstream>
#include <utility>

void BanList::Load(const std::filesystem::path& newFilePath)
{
    filePath = newFilePath;
    entries.clear();
    readable = true;
    if (std::error_code accessError; !std::filesystem::exists(filePath, accessError))
    {
        return;
    }
    toml::parse_result parsed = toml::parse_file(filePath.u8string());
    if (!parsed)
    {
        Log::Write("bans: {} not read: line {}: {} (nobody banned; new bans are not written to it)", PathText(filePath),
                   parsed.error().source().begin.line, parsed.error().description());
        readable = false;
        return;
    }
    const toml::array* const bans = parsed.table()["ban"].as_array();
    if (bans == nullptr)
    {
        return;
    }
    for (const toml::node& node : *bans)
    {
        const toml::table* const ban = node.as_table();
        if (ban == nullptr)
        {
            continue;
        }
        Entry entry;
        entry.name = TomlGameText::Read(*ban, "name");
        // a string: a Steam ID may not fit TOML's signed 64-bit integer
        const std::string steamId = (*ban)["steam-id"].value_or(std::string());
        if (std::from_chars(steamId.data(), steamId.data() + steamId.size(), entry.steamId).ec != std::errc())
        {
            entry.steamId = 0;
        }
        if (!entry.name.empty() || entry.steamId != 0)
        {
            entries.push_back(std::move(entry));
        }
    }
    Log::Write("bans: {} player(s) banned ({})", entries.size(), PathText(filePath));
}

bool BanList::Add(std::string name, std::uint64_t steamId)
{
    entries.push_back({std::move(name), steamId});
    return Save();
}

bool BanList::IsBanned(std::string_view name, std::uint64_t steamId) const
{
    const std::string folded = Session::FoldNickname(name);
    return std::ranges::any_of(entries, [&](const Entry& entry)
    {
        return (steamId != 0 && entry.steamId == steamId) ||
               (!folded.empty() && Session::FoldNickname(entry.name) == folded);
    });
}

bool BanList::Save() const
{
    if (!readable)
    {
        Log::Write("bans: {} is not written: it could not be read (correct it, the server reads it as it starts)",
                   PathText(filePath));
        return false;
    }
    toml::array bans;
    for (const Entry& entry : entries)
    {
        toml::table ban;
        TomlGameText::Write(ban, "name", entry.name);
        if (entry.steamId != 0)
        {
            ban.insert_or_assign("steam-id", std::to_string(entry.steamId));
        }
        bans.push_back(std::move(ban));
    }
    std::ostringstream text;
    text << "# Multiplayer Extension: the players banned from this server (the ImGui window's Ban), by name (in any\n"
            "# case) and by Steam ID. Delete an entry to lift its ban; the server reads this file when it starts.\n\n";
    text << toml::table{{"ban", std::move(bans)}} << "\n";
    if (!WriteWholeFile(filePath, text.str()))
    {
        Log::Write("bans: not saved to {}", PathText(filePath));
        return false;
    }
    return true;
}
