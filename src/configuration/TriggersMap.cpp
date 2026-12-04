// TriggersMap.cpp

#include "configuration/TriggersMap.h"

#include "configuration/PathText.h"

#include <toml++/toml.hpp>

#include <format>
#include <algorithm>
#include <optional>
#include <utility>

namespace
{
    // One trigger's options: a table of the known ones.
    bool ReadOptions(const toml::node& node, std::string_view where, TriggerOptions& options, std::string& errorMessage)
    {
        const toml::table* const table = node.as_table();
        if (table == nullptr)
        {
            errorMessage = std::format("'{}' must be a table of options, e.g. {{ personal = true }}", where);
            return false;
        }
        for (const auto& [key, value] : *table)
        {
            bool* const option = key.str() == "personal"       ? &options.personal
                                 : key.str() == "player_ghost" ? &options.playerGhost
                                                               : nullptr;
            if (option == nullptr)
            {
                errorMessage = std::format("'{}' has an unknown option '{}'", where, key.str());
                return false;
            }
            const std::optional<bool> on = value.value<bool>();
            if (!on)
            {
                errorMessage = std::format("'{}.{}' must be true or false", where, key.str());
                return false;
            }
            *option = *on;
        }
        if (options.playerGhost && !options.personal)
        {
            errorMessage = std::format("'{}': player_ghost needs personal = true (the host runs only a personal trigger "
                                       "for one player)",
                                       where);
            return false;
        }
        return true;
    }
}

bool TriggersMap::Load(const std::filesystem::path& filePath, std::string& errorMessage)
{
    levels.clear();
    level = nullptr;
    std::error_code error;
    if (!std::filesystem::exists(filePath, error))
    {
        if (error)
        {
            errorMessage = std::format("{}: {}", PathText(filePath), error.message());
            return false;
        }
        return true;
    }
    toml::parse_result parsed = toml::parse_file(filePath.u8string());
    if (!parsed)
    {
        const toml::parse_error& parseError = parsed.error();
        errorMessage = std::format("{} line {}: {}", PathText(filePath), parseError.source().begin.line,
                                   parseError.description());
        return false;
    }
    std::map<std::string, Level, std::less<>> read;
    for (const auto& [levelKey, levelNode] : parsed.table())
    {
        const toml::table* const triggers = levelNode.as_table();
        if (triggers == nullptr)
        {
            errorMessage = std::format("{}: '{}' must be a level's table, [{}]", PathText(filePath), levelKey.str(),
                                       levelKey.str());
            return false;
        }
        Level& levelRead = read[std::string(levelKey.str())];
        for (const auto& [triggerKey, triggerNode] : *triggers)
        {
            if (triggerKey.str() == "player_personal_variables")
            {
                const toml::array* const names = triggerNode.as_array();
                if (names == nullptr)
                {
                    errorMessage = std::format("{}: '{}.player_personal_variables' must be a list of names", PathText(filePath),
                                               levelKey.str());
                    return false;
                }
                for (const toml::node& name : *names)
                {
                    const std::optional<std::string> text = name.value<std::string>();
                    if (!text || text->empty())
                    {
                        errorMessage = std::format("{}: '{}.player_personal_variables' must be a list of names",
                                                   PathText(filePath), levelKey.str());
                        return false;
                    }
                    levelRead.playerVariables.push_back(*text);
                }
                continue;
            }
            TriggerOptions options;
            if (!ReadOptions(triggerNode, std::format("{}.{}", levelKey.str(), triggerKey.str()), options, errorMessage))
            {
                errorMessage = std::format("{}: {}", PathText(filePath), errorMessage);
                return false;
            }
            levelRead.triggers.emplace(std::string(triggerKey.str()), options);
        }
    }
    levels = std::move(read);
    return true;
}

void TriggersMap::SetLevel(std::string_view levelName)
{
    const auto found = levels.find(levelName);
    level = found != levels.end() ? &found->second : nullptr;
}

TriggerOptions TriggersMap::Find(std::string_view triggerName)
{
    if (level == nullptr)
    {
        return {};
    }
    const auto found = level->triggers.find(triggerName);
    return found != level->triggers.end() ? found->second : TriggerOptions{};
}

std::vector<std::string> TriggersMap::GetPersonalTriggers()
{
    std::vector<std::string> names;
    for (const auto& [name, options] : level != nullptr ? level->triggers : decltype(level->triggers){})
    {
        if (options.personal)
        {
            names.push_back(name);
        }
    }
    return names;
}

const std::vector<std::string>& TriggersMap::GetPlayerVariables()
{
    static const std::vector<std::string> none;
    return level != nullptr ? level->playerVariables : none;
}

bool TriggersMap::IsPlayerVariable(std::string_view name)
{
    const std::vector<std::string>& names = GetPlayerVariables();
    return std::ranges::find(names, name) != names.end();
}
