// Autosaves.cpp

#include "server/Autosaves.h"
#include "tools/PathText.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineTexts.h"

#include <algorithm>
#include <filesystem>
#include <functional>
#include <map>
#include <pugixml.hpp>
#include <regex>
#include <utility>
#include <vector>

bool Autosaves::Save(Kind kind, const std::string& description)
{
    const bool saved = EngineGame::SaveNewGame(description);
    Log::Write("autosave: '{}'{}", description, saved ? "" : " NOT written");
    if (saved)
    {
        DeleteOld(kind);
    }
    return saved;
}

void Autosaves::DeleteOld(Kind kind) const
{
    std::vector<EngineGame::SavedGame> saves = EngineGame::GetSavedGames();
    std::erase_if(saves, [kind](const EngineGame::SavedGame& save) { return GetKind(save.description) != kind; });
    std::ranges::sort(saves, std::ranges::greater{}, &EngineGame::SavedGame::written);  // the newest first
    for (std::size_t index = static_cast<std::size_t>(std::max(maximum, 0)); index < saves.size(); ++index)
    {
        const bool deleted = EngineGame::DeleteSavedGame(saves[index].saveName);
        Log::Write("autosave: the old '{}' ({}){}", saves[index].description, saves[index].saveName,
                   deleted ? " deleted" : " NOT deleted");
    }
}

std::optional<Autosaves::Kind> Autosaves::GetKind(const std::string& description)
{
    // each kind's title as a pattern: its text with every argument (%1s, ...) any text. The more particular titles are
    // tried first: a timed autosave's pattern ("... - %1s - %2s") matches a player's leave's title too.
    static const std::vector<std::pair<Kind, std::regex>> patterns = []
    {
        const std::regex special(R"([.^$|()\[\]{}*+?\\])");
        const std::regex argument(R"(%\d+s)");
        std::vector<std::pair<Kind, std::regex>> made;
        for (const auto& [kind, id] : {std::pair{Kind::PlayerLost, "ep_mp_AutosavePlayerLost"},
                                       std::pair{Kind::PlayerLeft, "ep_mp_AutosavePlayerLeft"},
                                       std::pair{Kind::LocationExit, "ep_mp_AutosaveLocationExit"},
                                       std::pair{Kind::Timed, "ep_mp_AutosaveTimed"}})
        {
            const std::string escaped = std::regex_replace(EngineTexts::Get(id), special, R"(\$&)");
            made.emplace_back(kind, std::regex(std::regex_replace(escaped, argument, "(.+)")));
        }
        return made;
    }();
    for (const auto& [kind, pattern] : patterns)
    {
        if (std::regex_match(description, pattern))
        {
            return kind;
        }
    }
    return std::nullopt;
}

std::string Autosaves::GetLevelShownName(const std::string& level)
{
    static const std::map<std::string, std::string> names = []
    {
        std::map<std::string, std::string> read;
        pugi::xml_document document;
        // the game's own text (its code page), as a save's description is
        const std::filesystem::path file = EngineProtocol::GetGameDirectory() / "data" / "if" / "diz" / "levelinfo.xml";
        if (!document.load_file(file.c_str()))
        {
            Log::Write("autosave: {} not read: the saves name the levels by their own names", PathText(file));
            return read;
        }
        for (const pugi::xml_node info : document.child("LevelInfoResource").children("LevelInfo"))
        {
            read.emplace(info.attribute("name").as_string(), info.attribute("fullName").as_string());
        }
        return read;
    }();
    const auto found = names.find(level);
    return found != names.end() && !found->second.empty() ? found->second : level;
}
