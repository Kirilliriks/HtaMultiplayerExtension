// CoopSave.h
//
// host: the co-op part of a saved game, in multiplayer-extension.toml next to the game's own save
// (saves\NNNNNNNN\multiplayer-extension.toml, beside saves\NNNNNNNN\maps\currentmap.xml): every
// player that was in the session - still playing or left - by player name, with the level, the
// place and the camera (the aim) they had last, their money (each player has their own), and their
// truck as the game itself saves it (its puppet's EngineObject::SaveXml: every part, gun and trunk
// item with its affixes and damage, its health, fuel and shells), which a rejoin or a load makes
// the player's truck of (UserJoinQueue). Nothing else of the truck is recorded: the serialized truck
// is the one record of it. The game's own save never has the players' trucks (their puppets are left
// out of it). The host is no player: the game's save has the level's own player truck, which the
// first player's truck comes next to (UserJoinQueue).
//
// The host keeps these records while it plays (a player who leaves and joins again comes back to
// where their truck was), writes them when the game is saved, reads them when a save is loaded
// and forgets them when a level starts any other way (a new game). When the story passes to its next
// map they are replaced by each player's truck as it leaves, without a place (the host's
// RecordPlayersForMap): the players take their own trucks there.
// Every save carries every record over (each save knows every player's truck), but a place only of
// the players online at that save (an older place does not move on to a newer save): a player
// without one joins next to the story teller.

#pragma once

#include "math/MathTypes.h"
#include "network/CameraAngles.h"
#include "network/VehicleAppearance.h"
#include "network/VehicleSnapshot.h"

#include <cstddef>
#include <cstdint>
#include <filesystem>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// A story variable's value (what the scripts' SetVar keeps: a number or a text).
struct SavedVariable
{
    bool text = false;
    float number = 0.0f;
    std::string textValue;

    bool operator==(const SavedVariable&) const = default;
};

// A player's own state of a level's personal triggers (ServerPersonalTriggers): the triggers its runs activated
// (true) or deactivated, and its own values of the level's player personal variables. Empty: the level's.
struct SavedPersonalState
{
    std::map<std::string, bool, std::less<>> triggers;
    std::map<std::string, SavedVariable, std::less<>> variables;

    bool operator==(const SavedPersonalState&) const = default;
};

// A kind of item in a saved trunk.
struct SavedItem
{
    std::string prototypeName;
    std::int32_t amount = 0;

    bool operator==(const SavedItem&) const = default;
};

struct SavedPlayer
{
    std::string name;
    std::string levelName;
    Vector3 position;
    Quaternion rotation;
    bool placeKnown = false;  // position and rotation: online at the save (or left since it)
    std::string townName;     // the town it was inside then, with its place (empty: none)
    CameraAngles camera;  // not known: absent from a save by an older version of the mod
    std::int32_t money = -1;  // -1: not known (a save by an older version of the mod, the host's record)
    // the truck as the game saved it (EngineObject::SaveXml of its puppet, or of the level's own
    // truck); empty: not known (a save by an older version of the mod): the player gets a copy of the story teller's
    std::string truckSave;
    SavedPersonalState personal;  // in that level
};

class CoopSave
{
public:
    // The co-op file of the save whose maps folder the game names (GameSavingEvent ...).
    static std::filesystem::path GetFile(std::string_view mapsFolder);

    // Replaces the records with the file's (none when it does not exist). False when it cannot be read.
    bool Load(const std::filesystem::path& file);
    bool Save(const std::filesystem::path& file) const;
    void Clear() { players.clear(); }

    void Remember(SavedPlayer player);
    // The record of that player in that level; null when there is none.
    const SavedPlayer* Find(std::string_view name, std::string_view levelName) const;
    void Forget(std::string_view name);
    // A profile was renamed: its player's records in every save in that folder (each save's own folder: the co-op
    // games this profile hosted) go by the new name, so it finds its truck again. A record of the new name stays: it
    // is another player's. A server of another PC knows the player by its old name: there it plays as a new one.
    static void RenamePlayerInSaves(const std::filesystem::path& savesFolder, const std::string& oldName,
                                    const std::string& newName);
    // A save starts: the places of the players not online at it are not written.
    void ForgetPlaces()
    {
        for (auto& [name, player] : players)
        {
            player.placeKnown = false;
            player.townName.clear();
        }
    }
    std::size_t GetCount() const { return players.size(); }

    // Each player's own explored map (the host's map-visibility-sharing "personal"): per level the squares of
    // its map shown, by player name. Kept over the levels of a game (Clear keeps them); a load
    // replaces them, a new game forgets them.
    using ExploredLevels = std::map<std::string, std::set<std::uint16_t>, std::less<>>;
    // true: a square new for the player
    bool AddExplored(std::string_view name, std::string_view levelName, std::uint16_t cell);
    const ExploredLevels* FindExplored(std::string_view name) const;
    void ForgetExplored() { explored.clear(); }

private:
    std::map<std::string, SavedPlayer, std::less<>> players;
    std::map<std::string, ExploredLevels, std::less<>> explored;
};
