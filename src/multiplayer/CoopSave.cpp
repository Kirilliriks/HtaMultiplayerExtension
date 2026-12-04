// CoopSave.cpp

#include "multiplayer/CoopSave.h"

#include "configuration/PathText.h"
#include "configuration/TomlGameText.h"
#include "configuration/WholeFile.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"

#include <toml++/toml.hpp>

#include <algorithm>
#include <fstream>
#include <optional>
#include <span>
#include <sstream>
#include <utility>
#include <vector>

namespace
{
    constexpr std::string_view FileName = "multiplayer-extension.toml";

    toml::array ToArray(std::initializer_list<float> values)
    {
        toml::array array;
        for (const float value : values)
        {
            array.push_back(static_cast<double>(value));
        }
        return array;
    }

    // [x, y, z, ...] into values; false when it has not that many numbers.
    bool ReadNumbers(const toml::node_view<const toml::node> node, std::initializer_list<float*> values)
    {
        const toml::array* array = node.as_array();
        if (array == nullptr || array->size() != values.size())
        {
            return false;
        }
        std::size_t index = 0;
        for (float* value : values)
        {
            const std::optional<double> number = (*array)[index++].value<double>();
            if (!number)
            {
                return false;
            }
            *value = static_cast<float>(*number);
        }
        return true;
    }

    // One player's table; false (logged) when it has no level. The keys of the truck's fields older
    // saves wrote besides "truck" (prototype, health, skin, parts, fuel, shells, inventory) are not read.
    bool ReadPlayer(const toml::table& entry, SavedPlayer& player)
    {
        player.name = TomlGameText::Read(entry, "name");
        player.levelName = entry["level"].value_or(std::string());
        player.money = static_cast<std::int32_t>(entry["money"].value_or(std::int64_t{-1}));
        const toml::node_view<const toml::node> view(&entry);
        if (player.levelName.empty())
        {
            Log::Write("co-op save: an incomplete player entry skipped ('{}')", player.name);
            return false;
        }
        // no place: the player was not online at the save
        player.placeKnown =
            ReadNumbers(view["position"], {&player.position.x, &player.position.y, &player.position.z}) &&
            ReadNumbers(view["rotation"], {&player.rotation.x, &player.rotation.y, &player.rotation.z, &player.rotation.w});
        player.townName = player.placeKnown ? entry["town"].value_or(std::string()) : std::string();
        player.camera.known = ReadNumbers(view["camera"], {&player.camera.yaw, &player.camera.pitch});
        if (const toml::table* const triggers = entry["personal_triggers"].as_table())
        {
            for (const auto& [name, active] : *triggers)
            {
                if (const std::optional<bool> on = active.value<bool>())
                {
                    player.personal.triggers.emplace(std::string(name.str()), *on);
                }
            }
        }
        if (const toml::table* const variables = entry["personal_variables"].as_table())
        {
            for (const auto& [name, value] : *variables)
            {
                SavedVariable variable;
                if (const std::optional<double> number = value.value<double>())
                {
                    variable.number = static_cast<float>(*number);
                }
                else if (const toml::table* const text = value.as_table())
                {
                    variable.text = true;
                    variable.textValue = TomlGameText::Read(*text, "text");
                }
                else
                {
                    continue;
                }
                player.personal.variables.emplace(std::string(name.str()), std::move(variable));
            }
        }
        if (const std::optional<std::string> truck = entry["truck"].value<std::string>())
        {
            const std::optional<std::vector<std::uint8_t>> data = TomlGameText::FromBase64(*truck);
            const std::optional<std::string> save = data ? ObjectXmlCodec::Decode(*data) : std::nullopt;
            if (save)
            {
                player.truckSave = *save;
            }
            else
            {
                Log::Write("co-op save: player '{}''s truck cannot be read: a copy of the story teller's instead",
                           player.name);
            }
        }
        return true;
    }

    toml::table WritePlayer(const SavedPlayer& player)
    {
        toml::table entry{{"level", player.levelName}};
        TomlGameText::Write(entry, "name", player.name);
        if (player.placeKnown)
        {
            entry.insert_or_assign("position", ToArray({player.position.x, player.position.y, player.position.z}));
            entry.insert_or_assign("rotation",
                                   ToArray({player.rotation.x, player.rotation.y, player.rotation.z, player.rotation.w}));
        }
        if (player.placeKnown && !player.townName.empty())
        {
            entry.insert_or_assign("town", player.townName);
        }
        if (player.money >= 0)
        {
            entry.insert_or_assign("money", player.money);
        }
        if (player.camera.known)
        {
            entry.insert_or_assign("camera", ToArray({player.camera.yaw, player.camera.pitch}));  // radians
        }
        if (!player.personal.triggers.empty())
        {
            toml::table triggers;
            for (const auto& [name, active] : player.personal.triggers)
            {
                triggers.insert_or_assign(name, active);
            }
            entry.insert_or_assign("personal_triggers", std::move(triggers));  // its own state of the level's personal triggers
        }
        if (!player.personal.variables.empty())
        {
            toml::table variables;
            for (const auto& [name, variable] : player.personal.variables)
            {
                if (variable.text)
                {
                    toml::table text;
                    TomlGameText::Write(text, "text", variable.textValue);
                    variables.insert_or_assign(name, std::move(text));
                }
                else
                {
                    variables.insert_or_assign(name, static_cast<double>(variable.number));
                }
            }
            entry.insert_or_assign("personal_variables", std::move(variables));  // its own personal variables' values
        }
        if (!player.truckSave.empty())
        {
            // its compressed form (ObjectXmlCodec) in base64: the game's text is windows-1251, a TOML file's strings UTF-8
            entry.insert_or_assign("truck", TomlGameText::ToBase64(ObjectXmlCodec::Encode(player.truckSave)));
        }
        return entry;
    }
}

void CoopSave::RenamePlayerInSaves(const std::filesystem::path& savesFolder, const std::string& oldName,
                                   const std::string& newName)
{
    // (stepped with an error code: a range-for's step throws on a folder's error)
    std::error_code error;
    for (std::filesystem::directory_iterator entry(savesFolder, error), end; !error && entry != end; entry.increment(error))
    {
        const std::filesystem::path file = entry->path() / FileName;
        CoopSave save;
        std::error_code fileError;
        if (!std::filesystem::exists(file, fileError) || !save.Load(file) || save.players.contains(newName))
        {
            continue;
        }
        bool changed = false;
        if (auto player = save.players.extract(oldName))
        {
            player.key() = newName;
            player.mapped().name = newName;
            save.players.insert(std::move(player));
            changed = true;
        }
        // (the new name's own explored map stays: extracted first, the old one would be lost with it)
        if (!save.explored.contains(newName))
        {
            if (auto explored = save.explored.extract(oldName))
            {
                explored.key() = newName;
                save.explored.insert(std::move(explored));
                changed = true;
            }
        }
        if (changed)
        {
            save.Save(file);
        }
    }
}

std::filesystem::path CoopSave::GetFile(std::string_view mapsFolder)
{
    // relative to the game folder (the game's working folder)
    return (EngineProtocol::GetGameDirectory() / std::filesystem::path(mapsFolder)).parent_path() / FileName;
}

bool CoopSave::Load(const std::filesystem::path& file)
{
    Clear();
    ForgetExplored();
    std::error_code accessError;
    if (!std::filesystem::exists(file, accessError))
    {
        if (accessError)
        {
            Log::Write("co-op save {} not read: {}", PathText(file), accessError.message());
        }
        return !accessError;
    }
    toml::parse_result parsed = toml::parse_file(file.u8string());
    if (!parsed)
    {
        // the next save of this slot writes only the players online: what this one holds is kept apart
        std::filesystem::path kept = file;
        kept += ".damaged";
        std::error_code error;
        std::filesystem::copy_file(file, kept, std::filesystem::copy_options::overwrite_existing, error);
        Log::Write("co-op save {} not read: line {}: {}; {}", PathText(file), parsed.error().source().begin.line,
                   parsed.error().description(), error ? "NOT kept: " + error.message() : "kept as " + PathText(kept));
        return false;
    }
    if (const toml::array* entries = parsed.table()["player"].as_array())
    {
        for (const toml::node& node : *entries)
        {
            const toml::table* entry = node.as_table();
            SavedPlayer player;
            if (entry == nullptr || !ReadPlayer(*entry, player) || player.name.empty())
            {
                continue;
            }
            std::string name = player.name;
            players.insert_or_assign(std::move(name), std::move(player));
        }
    }
    if (const toml::array* entries = parsed.table()["explored"].as_array())
    {
        for (const toml::node& node : *entries)
        {
            const toml::table* entry = node.as_table();
            const std::string name = entry != nullptr ? TomlGameText::Read(*entry, "name") : std::string();
            const std::optional<std::string> level = entry != nullptr ? (*entry)["level"].value<std::string>() : std::nullopt;
            const toml::array* cells = entry != nullptr ? (*entry)["cells"].as_array() : nullptr;
            if (name.empty() || !level || cells == nullptr)
            {
                continue;
            }
            for (const toml::node& cell : *cells)
            {
                if (const std::optional<std::int64_t> index = cell.value<std::int64_t>(); index && *index >= 0 && *index <= 0xFFFF)
                {
                    AddExplored(name, *level, static_cast<std::uint16_t>(*index));
                }
            }
        }
    }
    Log::Write("co-op save {}: {} player(s), {} player(s)' own explored map", PathText(file), players.size(),
               explored.size());
    return true;
}

bool CoopSave::Save(const std::filesystem::path& file) const
{
    toml::array entries;
    for (const auto& [name, player] : players)
    {
        entries.push_back(WritePlayer(player));
    }
    toml::array exploredEntries;
    for (const auto& [name, levels] : explored)
    {
        for (const auto& [levelName, cells] : levels)
        {
            toml::array indexes;
            for (const std::uint16_t cell : cells)
            {
                indexes.push_back(static_cast<std::int64_t>(cell));
            }
            toml::table entry{{"level", levelName}, {"cells", std::move(indexes)}};
            TomlGameText::Write(entry, "name", name);
            exploredEntries.push_back(std::move(entry));
        }
    }
    toml::table root{{"player", std::move(entries)}};
    if (!exploredEntries.empty())
    {
        root.insert_or_assign("explored", std::move(exploredEntries));  // the level map squares each player showed
    }
    std::ostringstream text;
    text << "# Multiplayer Extension: the co-op players of this saved game (their trucks are not in\n"
            "# maps\\currentmap.xml). Written by the host when the game is saved.\n\n";
    text << root << "\n";
    if (!WriteWholeFile(file, text.str()))
    {
        Log::Write("co-op save not written to {}", PathText(file));
        return false;
    }
    Log::Write("co-op save {}: {} player(s)", PathText(file), players.size());
    return true;
}

void CoopSave::Remember(SavedPlayer player)
{
    std::string name = player.name;
    players.insert_or_assign(std::move(name), std::move(player));
}

bool CoopSave::AddExplored(std::string_view name, std::string_view levelName, std::uint16_t cell)
{
    auto player = explored.find(name);
    if (player == explored.end())
    {
        player = explored.emplace(std::string(name), ExploredLevels{}).first;
    }
    auto level = player->second.find(levelName);
    if (level == player->second.end())
    {
        level = player->second.emplace(std::string(levelName), std::set<std::uint16_t>{}).first;
    }
    return level->second.insert(cell).second;
}

const CoopSave::ExploredLevels* CoopSave::FindExplored(std::string_view name) const
{
    const auto player = explored.find(name);
    return player != explored.end() ? &player->second : nullptr;
}

const SavedPlayer* CoopSave::Find(std::string_view name, std::string_view levelName) const
{
    const auto player = players.find(name);
    return player != players.end() && player->second.levelName == levelName ? &player->second : nullptr;
}

void CoopSave::Forget(std::string_view name)
{
    if (const auto player = players.find(name); player != players.end())
    {
        players.erase(player);
    }
}
