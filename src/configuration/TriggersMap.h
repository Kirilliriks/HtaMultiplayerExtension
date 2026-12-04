// TriggersMap.h
//
// The game levels' triggers the co-op handles its own way: data\extensions\multiplayer-extension\override\
// triggers_map.toml (src/game_files/override), a table per level (its name, as data\maps\<level>) and a key per
// trigger (its Name in the level's triggers.xml) with its options:
//
//     [r1m3]
//     tr_LeavePesht = { personal = true }
//
//   personal: the trigger is one player's own, the player whose game fired it (as the game's own town gate drive
//   is): the host runs it for that player alone and only that player's game runs it after the host; a cutscene
//   it starts is that player's own (SceneListener, CinematicsManager). Fired in the host's own game it does
//   nothing. Each player has its own state of the level's personal triggers on the host (ServerPersonalTriggers):
//   what a player's runs activate or deactivate is that player's, a time period the host times per player, and a
//   client's report runs only when the trigger waits in that player's state for the game event that fired it and
//   that event could have happened in that player's game.
//   player_ghost (personal only): from the host's run of it, the player's truck is a ghost in every game, as one
//   passing a town's gate (ServerTownsManager::SetScriptGhost): through the cutscene its script starts, until a
//   personal trigger of that player runs that starts none (the one the cutscene's end fires, or this one when its
//   script starts no cutscene); then it stays a ghost until it touches no other truck. Two players' runs that put
//   their trucks at the same place (a town's exit) do not collide.
//
// A level's key player_personal_variables (a list of names) names the story variables (Lua SetVar / GetVar) that
// are each player's own: the host keeps each player's value and a personal run of a player reads and writes its own
// (ServerPersonalTriggers), and the host's changes of them go to no client (each player's game runs the same
// personal scripts on its own value).
//
// An option left out is off; a trigger left out has none. Read once (Load); the level that plays is set as it
// loads (SetLevel). Game thread.

#pragma once

#include <filesystem>
#include <functional>
#include <map>
#include <string>
#include <string_view>
#include <vector>

struct TriggerOptions
{
    bool personal = false;
    bool playerGhost = false;
};

class TriggersMap
{
public:
    TriggersMap() = delete;

    static constexpr const char* FileName = "triggers_map.toml";

    // Reads the file (missing: no trigger has options). False when it cannot be read (errorMessage): then no
    // trigger has options.
    static bool Load(const std::filesystem::path& filePath, std::string& errorMessage);
    // The level that plays now: Find gives its triggers' options.
    static void SetLevel(std::string_view levelName);
    // The options of the playing level's trigger of this name (none: it is not in the map).
    static TriggerOptions Find(std::string_view triggerName);
    // The playing level's personal triggers' names.
    static std::vector<std::string> GetPersonalTriggers();
    // The playing level's player variables.
    static const std::vector<std::string>& GetPlayerVariables();
    static bool IsPlayerVariable(std::string_view name);

private:
    struct Level
    {
        std::map<std::string, TriggerOptions, std::less<>> triggers;
        std::vector<std::string> playerVariables;
    };
    static inline std::map<std::string, Level, std::less<>> levels;
    static inline const Level* level = nullptr;  // the playing level's (null: none in the map)
};
