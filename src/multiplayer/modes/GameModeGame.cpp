// GameModeGame.cpp - GameMode: saving, loading, the host's commands, message boxes, joins and leaves, cutscenes' ends.

#include "multiplayer/modes/GameMode.h"

#include "EngineProtocol.h"
#include "data/VehiclePrototypes.h"
#include "multiplayer/AdminCommands.h"
#include "multiplayer/SceneObjects.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "multiplayer/objects/WrappedTrigger.h"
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

#include <pugixml.hpp>

#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <format>
#include <map>
#include <optional>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

// The game's save must not have the other players' trucks (their puppets): they are left out
// of it and go to the co-op save (host) after it.
void GameMode::OnGameSaving([[maybe_unused]] const GameSavingEvent& event)
{
    PrepareSave();
    vehiclesManager.SetExcludedFromSave(true);
}

void GameMode::OnGameSaved(const GameSavedEvent& event)
{
    vehiclesManager.SetExcludedFromSave(false);
    AfterSave(event);
}

// A chat line as it comes (the own ones too): a fading message in a level (none in the main
// menu's scene, which shows none).
void GameMode::ShowChatLine(const ChatLine& line)
{
    std::string name = session.GetPlayerName(line.playerId);
    if (name.empty())
    {
        name = EngineTexts::Format("ep_mp_PlayerNumber", {std::to_string(line.playerId)});
    }
    Log::Write("chat: {}: {}", name, line.text);
    if (levelTicking)
    {
        ChatWindow::ShowLine(name, line.text);
    }
}

// client: a cutscene's end may let the place be taken (FollowServer), and the play mode come (a truck
// placed during it).
void GameMode::OnCinematic(const CinematicEvent& event)
{
    // this game's own cutscene (a story's, a town's drive): its guns stay quiet meanwhile
    if (event.stage == EngineProtocolCinematicStage_Started)
    {
        playerControls.SetOwnCutscene(true);
        OnOwnCinematicStarted(event.townCinematic == 0);
    }
    else if (event.stage == EngineProtocolCinematicStage_Ended || event.stage == EngineProtocolCinematicStage_Skipped)
    {
        playerControls.SetOwnCutscene(false);
    }
    if (event.stage == EngineProtocolCinematicStage_Ended || event.stage == EngineProtocolCinematicStage_Skipped)
    {
        OnOwnCinematicEnded(event.townCinematic == 0);
    }
}
