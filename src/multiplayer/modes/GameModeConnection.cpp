// GameModeConnection.cpp - GameMode: hosting, connecting, leaving a server and the connection's window.

#include "multiplayer/modes/GameMode.h"
#include "ui/ProfileCharacterView.h"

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

namespace
{
    constexpr double SteamUpdateSeconds = 0.1;  // Steam's callbacks (a friend's join)
}


void GameMode::StartNetwork()
{
    const VehiclePuppetController::Settings driveSettings{.driveMode = configuration.puppetDriveMode,
                                                   .gunsEnabled = configuration.puppetGunsEnabled,
                                                   .detailedLogs = configuration.detailedLogs};
    vehiclesManager.SetDriveSettings(driveSettings);
    worldVehiclesManager.SetDriveSettings(driveSettings);
    session.SetLocalPlayerName(configuration.playerName);
    // Steam, when the game runs under it: P2P connections besides IP, and the friends' Join game
    if (steam.Start(EngineProtocol::GetDataDirectory() / "libs" / "steam_api.dll",
                    [](const std::string& message) { Log::Write("{}", message); }))
    {
        scheduler.RunEvery(SteamUpdateSeconds, [this] { steam.Update(); });
    }
    StartNetworkRole();
}

// The name the others see: the game's profile name (chosen before the main menu, renamed in the server
// list window), else the settings' player-name.
void GameMode::UseProfileName()
{
    const std::string profileName = EngineGame::GetProfileName();
    const std::string& name = profileName.empty() ? configuration.playerName : profileName;
    session.SetLocalPlayerName(name);
    const ProfileCharacterView::Character character = ProfileCharacterView::Load(profileName);
    session.SetLocalCharacter({character.model, character.skin, character.cfg});
    Log::Write("player name: '{}'{}", name, profileName.empty() ? " (no profile: the settings' player-name)" : "");
}

// The session's end as the game goes on alone: what the others' games and the session gave this one is forgotten.
void GameMode::ForgetSession()
{
    steam.SetJoinAddress("");
    ForgetRemoteGame();
    DisbandCaravan();
    SetStoryVehicle(-1);
    menu.SetStatus("");
    RequestRefresh();
}

// The other players' trucks and the host's world of the session before.
void GameMode::ForgetRemoteGame()
{
    vehiclesManager.ForgetAll();
    worldVehiclesManager.ForgetAll();
    shotsManager.ForgetAll();
    staticAutoGunsManager.ForgetAll();
    bossesManager.ForgetAll();
    sceneManager.ForgetAll();
    inventoryManager.ForgetAll();
    townDealsManager.ForgetAll();
    dialogsManager.ForgetAll();
    rewardsManager.ForgetAll();
    townJobsManager.ForgetAll();
    votingManager.ForgetAll();
    cinematicsManager.ForgetAll();
    playerControls.ForgetAll();
    townHiddenTruckIds.clear();
    townHiddenPlayerIds.clear();
    townGhostTruckIds.clear();
    townGhostPlayerIds.clear();
    immortalGhostTruckIds.clear();
    aiIgnoredTruckIds.clear();
    damageLines.clear();  // (by object ids, which start again with every level)
    PuppetListener::AcceptAll();
    ForgetRemoteGameRole();
}

