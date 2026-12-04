// GameModeServerFollow.cpp - GameMode: what a client takes from the host (its level, clock, weather, radar) and the caravan.

#include "multiplayer/modes/GameMode.h"

#include "EngineProtocol.h"
#include "data/VehiclePrototypes.h"
#include "multiplayer/AdminCommands.h"
#include "multiplayer/SceneObjects.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRadar.h"

#include "debug/MultiplayerExtensionOverlay.h"

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <format>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// The game's clock jumped: a script or a load set it, or it runs again after standing still (a
// cinematic, a pause). host: its game time goes to the clients; client: its clock differs from
// the host's, so it asks for the host's.
void GameMode::OnGameTimeChanged(const GameTimeChangedEvent& event)
{
    const bool resumed = event.change == EngineProtocolGameTimeChange_Resumed;
    Log::Write("game time: {} ({} min{})", resumed ? "runs again" : "set", (event.after - event.before) / 60000,
               resumed ? std::format(", stood {:.1f} s", event.stoodMilliseconds / 1000.0) : std::string());
    FollowGameTimeChange(event.after);
}

// The weather was applied (the level's set-up, leaving a town, a script's SetWeather, ours): what
// the world shows from now on. host: what it sends; client: checked against the host's.
void GameMode::OnWeatherApplied(const WeatherAppliedEvent& event)
{
    appliedWeather = event.weather;
    appliedDayTime = event.dayTime;
    OnWeatherAppliedRole();
}

Caravan& GameMode::GetCaravan()
{
    if (!storyManager.HasCaravan(caravan))
    {
        caravan = &storyManager.AddCaravan(StoryWalker::PlayerSide);  // the game's scripts know only the player's side
        // a co-op game's story is the caravan's
        sceneManager.GetQuests().SetBook(&caravan->GetBook());
        sceneManager.GetStory().SetBook(&caravan->GetBook());
    }
    return *caravan;
}

// The caravan ends; a new empty one at once (the scene's quests keep its book, never a gone one).
void GameMode::DisbandCaravan()
{
    if (storyManager.HasCaravan(caravan) && !caravan->Exists() && storyManager.GetCaravans().size() == 1 &&
        storyManager.GetLoners().empty())
    {
        caravan->GetBook().Clear();  // ended already (e.g. a lost host, every tick until the player leaves)
        return;
    }
    storyManager.Disband();
    GetCaravan();
}

// The game here takes this truck as the player's (-1: the own again). Set once per change: when
// the game gives the player another truck by itself, that one stays until the next change.
void GameMode::SetStoryVehicle(int objectId)
{
    if (objectId == storyVehicleId)
    {
        return;
    }
    if (objectId < 0)
    {
        EngineGame::SetPlayerVehicleStandIn(-1);
        Log::Write("the game's player truck is the own one again");
    }
    else if (!EngineGame::SetPlayerVehicleStandIn(objectId))
    {
        Log::Write("the story teller's truck (object {}) cannot be the game's player truck: the level's "
                   "scripts keep the own one",
                   objectId);
    }
    else
    {
        Log::Write("the game's player truck (scripts, cutscenes) is the story teller's (object {})", objectId);
    }
    storyVehicleId = objectId;
}
