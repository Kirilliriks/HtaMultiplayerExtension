// ClientModeServerFollow.cpp - ClientMode's what the server's game decides, followed by this game: its time, weather, radar, caravan, message boxes and the trucks it drives (ClientMode.h)

#include "client/modes/ClientMode.h"

#include "client/ClientSession.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineRadar.h"
#include "objects/EngineWindow.h"
#include <cstdint>
#include <cstdlib>
#include <optional>
#include <set>
#include <string>
#include <utility>

namespace
{
    constexpr double RadarRetrySeconds = 0.5;  // the server's radar settings, while this game's radar cannot take them
    // a game time this far from the server's is set to the server's (the engine's own SetGameTime is as coarse: a
    // minute)
    constexpr std::int64_t GameTimeToleranceMilliseconds = 60000;
}

// client (the story teller): the host's script waits for this player's answer: the game's own
// message box (the scripts' own Lua SpawnMessageBox), at the start of the next frame.
void ClientMode::AnswerMessageBox(const ClientSession::MessageBoxQuestion& question)
{
    scheduler.RunNextFrame(
        [this, question]
        {
            std::int32_t answer = SceneListener::NoAnswer;
            if (levelTicking && LuaScript::IsAvailable())
            {
                // its modal loop runs inside the call (the game and the session go on)
                const LuaValue result = LuaScript::CallFunction("SpawnMessageBox", {LuaValue(question.messageId), LuaValue(question.pause)});
                if (result.IsNumber())
                {
                    answer = static_cast<std::int32_t>(result.AsNumber());
                }
                else
                {
                    Log::Write("scene: the host's message box {} not shown here: {}", question.messageId, LuaScript::GetLastError());
                }
            }
            Log::Write("scene: the host's message box {} answered {}", question.messageId, answer);
            clientSession.AnswerMessageBox(question.question, answer);
        });
}

// client: the game time the host has (the level's clock: the time of day). Both clocks run on
// their own between two of the host's; only a clock that went too far off is set.
void ClientMode::FollowServerGameTime(std::int64_t serverGameTime)
{
    const std::int64_t gameTime = EngineGame::GetGameTime();
    if (serverGameTime >= 0 && gameTime >= 0 && std::abs(serverGameTime - gameTime) > GameTimeToleranceMilliseconds &&
        EngineGame::SetGameTime(serverGameTime))
    {
        Log::Write("game time: {} min off the host's, set to the host's", (serverGameTime - gameTime) / 60000);
    }
}

// client: the radar shows what the host's does (this game's scripts do not run, the host's set it);
// a radar that cannot take it yet (none in this level so far) is tried again a moment later.
void ClientMode::FollowServerRadar()
{
    scheduler.Cancel(radarRetry);
    if (!pendingServerRadar)
    {
        return;
    }
    const RadarSettings& radar = *pendingServerRadar;
    if (EngineRadar::SetState({radar.showNavPoints, radar.showVehicles, radar.showTurrets, radar.showDistances,
                               radar.scanRadius}))
    {
        Log::Write("radar as the host's: nav points {}, vehicles {}, turrets {}, distances {}, scan radius {:.0f} m",
                   radar.showNavPoints, radar.showVehicles, radar.showTurrets, radar.showDistances, radar.scanRadius);
        pendingServerRadar.reset();
        return;
    }
    radarRetry = scheduler.RunAfter(RadarRetrySeconds, [this] { FollowServerRadar(); });
}

// client: the host's caravan (as it arrives): its members, leader and story teller.
void ClientMode::FollowServerCaravan(const CaravanState& serverCaravan)
{
    if (serverCaravan != GetCaravan().GetState())
    {
        GetCaravan().SetState(serverCaravan);
        Log::Write("caravan (the host's): {}",
                   GetCaravan().Describe([this](PlayerId playerId) { return session.GetPlayerName(playerId); }));
        RequestRefresh();  // its story teller
    }
}

void ClientMode::FollowServerDrivenTruck(const VehicleSnapshot& vehicle) const
{
    const WrappedPlayerVehicle truck = WrappedPlayerVehicle::Find();
    if (!clientPlayerControls.IsOwnTruckServerDriven() || !truck.IsValid())
    {
        return;  // a State that came after the host gave the control back moves nothing
    }
    truck.SetPosition(vehicle.position);
    truck.SetRotation(vehicle.rotation);
    truck.SetLinearVelocity(vehicle.linearVelocity);
    truck.SetAngularVelocity(vehicle.angularVelocity);
}

void ClientMode::PlaceOwnTruckUnstuck(const NetworkProtocol::GetUnstuckResultPacket& result)
{
    const EnginePhysicObject* const own = EnginePhysicObject::Find(WrappedPlayerVehicle::Find().GetObjectId());
    if (own == nullptr || !own->Place(result.position, result.rotation, false))
    {
        Log::Write("get unstuck: the own truck cannot be placed where the host's routine left it");
    }
}

// client: the trucks of the other members of this player's caravan in caravan-color on the HUD
// (EngineVehicle::SetHudColor); a truck not one of them, or gone, in the game's colours again.
void ClientMode::UpdateCaravanColors()
{
    std::set<int> truckIds;
    const StoryWalker* const story = configuration.caravanColor != 0 && session.IsStarted()
                                         ? storyManager.FindStory(session.GetLocalPlayerId())
                                         : nullptr;
    if (story != nullptr)
    {
        for (const PlayerId memberId : story->GetMembers())
        {
            const int truckId = memberId != session.GetLocalPlayerId() ? vehiclesManager.FindPuppetObjectId(memberId) : -1;
            if (truckId >= 0)
            {
                truckIds.insert(truckId);
            }
        }
    }
    for (const int truckId : caravanColoredTruckIds)
    {
        if (!truckIds.contains(truckId))
        {
            EngineVehicle::SetHudColor(truckId, 0);
        }
    }
    for (const int truckId : truckIds)
    {
        if (!caravanColoredTruckIds.contains(truckId) && !EngineVehicle::SetHudColor(truckId, configuration.caravanColor))
        {
            Log::Write("caravan colours: truck {} keeps the game's colours", truckId);
        }
    }
    caravanColoredTruckIds = std::move(truckIds);
}

// client: loads the host's level, says when the player is ready in it and takes the place the host
// gives (its states are sent from then on). From the refresh: the host's Join and Spawn, the
// level's first tick, a cutscene's end and a vehicle's spawn (the own truck) bring it here. True
// when it loaded a level.
bool ClientMode::FollowServer()
{
    if (const std::optional<std::string> serverLevel = clientSession.TakeLevelToLoad())
    {
        // its towns' storages are the host's: the level's file loads them empty, no guns are made
        if (!EngineGame::SetTownStoragesFilledByGame(false))
        {
            Log::Write("storages: this game's towns fill their own storages (the host's are mirrored on top)");
        }
        // the Esc menu turns the HUD off while it is open and on as it closes: a level loaded
        // under it would leave the HUD off
        if (!EngineUserInterface::CloseGameMenu())
        {
            Log::Write("Esc menu: not closed before the host's level loads");
        }
        // the town's panel is one of the windows a level's load keeps: it would stay, empty, over the new level
        if (const int panelId = EngineUserInterface::GetWindowId(EngineWindows::MotherPanelName);
            panelId >= 0 && EngineUserInterface::IsWindowShown(panelId))
        {
            const bool closed = EngineUserInterface::HideWindow(panelId);
            Log::Write("towns: the panel {} before the host's level loads", closed ? "closed" : "could NOT be closed");
        }
        levelLoadFailed = !EngineGame::LoadLevel(*serverLevel);
        if (levelLoadFailed)
        {
            Log::Write("cannot load the host's level '{}'", *serverLevel);
            RequestRefresh();
        }
        return true;
    }
    // a new truck after the own was destroyed comes without one (the wreck may be gone)
    const bool hasLocalVehicle = levelTicking && WrappedPlayerVehicle::Find().IsValid();
    if (!levelTicking || (!hasLocalVehicle && !clientSession.IsRespawnRequested()) || cinematicsManager.IsPlaying())
    {
        return false;
    }
    clientSession.SetLocalReady();
    if (const std::optional<SpawnOrder> spawn = clientSession.GetSpawn())
    {
        // a failed try's own truck was loaded and removed, which raises a refresh (OnVehicleSpawned): only the retry
        // tries again
        if (scheduler.IsScheduled(spawnRetry))
        {
            return false;
        }
        if (!TakePlace(*spawn))
        {
            constexpr double SpawnRetrySeconds = 1.0;  // the truck could not be made there: again later
            spawnRetry = scheduler.RunAfter(SpawnRetrySeconds, [this] { RequestRefresh(); });
            return false;
        }
        clientSession.SetSpawned();
        cinematicsManager.OnTruckAdded();  // hidden in the cutscene when another player tells it
        ownLastHealth = -1.0f;
        caravanDestroyedSeen = false;
        EnterGameMode();
        if (!spawn->townName.empty())
        {
            // the frame after: EnterGameMode's change of mode would cut the cutscene and its entry
            scheduler.RunNextFrame([this, townName = spawn->townName]
            {
                clientSceneManager.GetClientTowns().EnterAtSpawn(townName);
            });
        }
    }
    return false;
}

// client: the weather the host has (a level starts with a random one, scripts change it) and the
// part of the day its world shows (the engine picks it only when the weather is applied, at other
// moments in each game). The host's part of the day is kept on every apply here (leaving a town,
// this game's scripts); a weather this game picks itself is undone once it is applied.
void ClientMode::FollowServerWeather()
{
    const int serverWeather = clientSession.GetServerWeather();
    const int serverDayTime = clientSession.GetServerDayTime();
    const bool serverChanged = serverWeather != followedServerWeather || serverDayTime != followedServerDayTime;
    if (serverWeather < 0 || (!serverChanged && weatherEventKnown && !weatherApplied))
    {
        return;
    }
    weatherApplied = false;
    followedServerWeather = serverWeather;
    followedServerDayTime = serverDayTime;
    if (serverDayTime >= 0 && serverDayTime != keptDayTime)
    {
        const int dayTime = EngineGame::GetDayTime();
        if (EngineGame::SetDayTime(serverDayTime))
        {
            keptDayTime = serverDayTime;
            Log::Write("part of the day: {} as the host's (was {})", serverDayTime, dayTime);
        }
    }
    const int weather = EngineGame::GetWeather();
    if (weather >= 0 && weather != serverWeather && EngineGame::SetWeather(serverWeather))
    {
        Log::Write("weather: {} as the host's (was {})", serverWeather, weather);
    }
}

void ClientMode::ReleaseServerDayTime()
{
    if (keptDayTime >= 0 && EngineGame::SetDayTime(-1))
    {
        Log::Write("part of the day: from this game's clock again");
    }
    keptDayTime = -1;
    followedServerWeather = -1;
    followedServerDayTime = -1;
}
