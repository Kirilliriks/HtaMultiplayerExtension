// PlayerCard.h
//
// A player as the mod's windows show one: the name and the profile's character (ProfileCharacterView),
// in the game's npc portrait window.

#pragma once

#include "logging/Log.h"
#include "network/packets/PacketBase.h"
#include "objects/EngineGame.h"
#include "objects/EngineWindow.h"

#include <set>
#include <string>

struct PlayerCard
{
    PlayerId playerId = 0;
    std::string name;
    std::string characterModel;  // empty: none known
    int characterSkin = 0;
    int characterCfg = 0;

    bool operator==(const PlayerCard&) const = default;
};

// The model of a character, loaded. A build without it (its id or files) shows the first character
// instead, every build has that; a model found missing is not tried again (each try reads the whole
// definitions file). A load that could not run (the models' server busy or not there) says nothing
// of the model: it is tried again at the next show.
inline const char* LoadCharacterModel(const std::string& model)
{
    static std::set<std::string> missing;
    if (!missing.contains(model))
    {
        const char* const name = model.c_str();
        const int loaded = EngineGame::LoadAnimatedModels({&name, 1});
        if (loaded < 0 || EngineGame::IsAnimatedModelLoaded(name))
        {
            return name;
        }
        missing.insert(model);
        Log::Write("characters: model '{}' is not in this game: showing '{}'", model, EngineCharacterModels::All.front());
    }
    const char* const fallback = EngineCharacterModels::All.front();
    EngineGame::LoadAnimatedModels({&fallback, 1});
    return fallback;
}

// The player's character in a portrait, its model loaded first (a level loads only the models its
// map names); none without a known character.
inline void ShowPlayerCharacter(EngineModelWindow* portrait, const PlayerCard& player)
{
    if (portrait == nullptr)
    {
        return;
    }
    const char* const model = !player.characterModel.empty() ? LoadCharacterModel(player.characterModel) : "";
    portrait->ShowCharacter(model, player.characterSkin, player.characterCfg);
}
