// CoopMode.cpp

#include "server/modes/CoopMode.h"

#include "EngineProtocol.h"
#include "configuration/TriggersMap.h"
#include "data/VehiclePrototypes.h"
#include "debug/DesyncReport.h"
#include "debug/MultiplayerExtensionOverlay.h"
#include "listeners/PausedScripts.h"
#include "listeners/PersonalScriptRuns.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "multiplayer/AdminCommands.h"
#include "multiplayer/objects/VehiclePuppetController.h"
#include "multiplayer/objects/WrappedTrigger.h"
#include "objects/EngineGame.h"
#include "objects/EngineGun.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"
#include "objects/GameDataOverrideSystem.h"
#include "server/ServerConsole.h"
#include "server/ServerSession.h"
#include <cmath>
#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <format>
#include <initializer_list>
#include <iterator>
#include <map>
#include <numbers>
#include <pugixml.hpp>
#include <regex>
#include <set>
#include <string>
#include <string_view>
#include <thread>
#include <vector>

#include "multiplayer/SceneObjects.h"
#include "objects/EngineRadar.h"

#include <algorithm>
#include <optional>

namespace
{
    // the time of day an autosave's title names
    std::string FormatClock()
    {
        std::tm local{};
        const std::time_t clock = std::time(nullptr);
        localtime_s(&local, &clock);
        return std::format("{:02}:{:02}", local.tm_hour, local.tm_min);
    }

    // a new chest this close to a player's truck (its centre) goes this far behind it
    constexpr float ChestTruckClearance = 4.0f;  // m
    constexpr float ChestBehindTruckDistance = 6.0f;  // m
    constexpr float FreePlaceTolerance = 1.0f;  // m: a truck the free place check puts closer stays
    // What the radar shows now (none: no radar), as the protocol has it.
    std::optional<RadarSettings> ReadRadar()
    {
        const std::optional<RadarState> state = EngineRadar::GetState();
        if (!state)
        {
            return std::nullopt;
        }
        return RadarSettings{state->showNavPoints, state->showVehicles, state->showTurrets, state->showDistances,
                             state->scanRadius};
    }
}

// The server's systems of the co-op, wired to each other and to its session (each SetUp... one system's).
void CoopMode::StartRole([[maybe_unused]] const Context& context)
{
    ServerConsole::SetCloseAction(&scheduler, [this] { CloseCoopServer("the server's console was closed"); });
    SetUpWorldCleanup();
    if (dialogsStarted)
    {
        SetUpDialogs();
    }
    SetUpPlayerControls();
    SetUpTowns();
    SetUpCinematics();
    SetUpJoinQueue();
    locationTravel.Start(serverSession, vehiclesManager, serverVotingManager, scheduler,
                         [this]() -> StoryWalker& { return GetCaravan(); },
                         {configuration.locationTravel == MultiplayerExtensionConfiguration::LocationTravel::VotingTogetherAtGate,
                          static_cast<float>(configuration.locationTravelRadius),
                          configuration.locationTravelVoting == MultiplayerExtensionConfiguration::LocationTravelVoting::VotingAll
                              ? VoteThreshold::All
                              : VoteThreshold::Half});
    SetUpPersonalTriggers();
    SetUpSession();
    if (sceneStarted)
    {
        SetUpSceneSources();
    }
    if (townJobsStarted)
    {
        serverSession.AddSceneSource("the towns' jobs", [this](PlayerId) { return serverTownJobsManager.CollectJobs(); });
    }
    SetUpScriptQuestions();
    autosaves.SetMaximum(configuration.maxAutosaves);
    serverGunReloadsManager.Start(vehiclesManager);
    RegisterRoleListeners();
}

// What keeps a wreck, debris and a new chest where the players are: they stay near a player's truck, a chest
// goes behind one it would fall on.
void CoopMode::SetUpWorldCleanup()
{
    serverWorldVehiclesManager.SetWreckKeepFunction(keepNearPlayers);
    serverSceneManager.GetServerDebris().SetKeepFunction(keepNearPlayers);
    serverSceneManager.GetServerChests().SetClearPlaceFunction([this](const Vector3& position) -> std::optional<Vector3> {
        for (const PlayerId playerId : session.GetPlayerIds())
        {
            const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
            Vector3 truck;
            if (puppet != nullptr && puppet->GetPosition(truck) && (truck - position).Length() < ChestTruckClearance)
            {
                return AdminCommands::FindPlaceAhead(*puppet, -ChestBehindTruckDistance);
            }
        }
        return std::nullopt;
    });
}

// The talks with npcs: the server takes the jobs, sends a talk's lines as they come, and asks about the
// talking player's truck and money.
void CoopMode::SetUpDialogs()
{
    // a job is taken in its talk, by this game, for the speaker's walker (a client has copies only)
    serverDialogsManager.SetJobTakeFunction([this](PlayerId playerId, std::int32_t serverQuestId)
                                            { return serverTownJobsManager.TakeJobFor(playerId, serverQuestId); });
    // as they come, after the story's changes they made
    serverDialogsManager.SetLinesChangedHandler(
        [this]
        {
            serverSceneManager.SendStoryChanges();
            serverDialogsManager.SendLines();
        });
    // the conditions about the talking player ask about its truck and money
    serverDialogsManager.SetPlayerStateFunction(
        [this](PlayerId playerId)
        {
            EngineNpc::DialogPlayer player;
            player.vehicleObjectId = vehiclesManager.FindPuppetObjectId(playerId);
            player.money = serverSession.GetPlayerMoney(playerId).value_or(-1);
            return player;
        });
    // a town's npc talks with the trucks in its town
    serverDialogsManager.SetInTownFunction([this](PlayerId playerId, const std::string& townName)
                                           { return serverSceneManager.GetServerTowns().IsInTown(playerId, townName); });
}

// Who controls each player's truck, and what a truck still a ghost after a gate may do.
void CoopMode::SetUpPlayerControls()
{
    // a player without control fires nothing either
    serverPlayerControls.SetChangedHandler([this](const std::set<PlayerId>& withoutControl)
    {
        serverVehiclesManager.SetPlayersWithoutControl(withoutControl);
        serverShotsManager.SetPlayersWithoutControl(withoutControl);
    });
    // its health report says up to which of its shots the shells are counted
    serverVehiclesManager.SetLastShotFunction([this](PlayerId playerId) { return serverShotsManager.GetLastShot(playerId); });
    // a truck still a ghost after a gate's passage: no guns, no inventory, its popup; moved to a
    // free place when it stays one
    serverPlayerControls.SetGhostsChangedHandler([this](const std::set<PlayerId>& ghostPlayers)
    {
        serverVehiclesManager.SetPlayersWithoutGuns(ghostPlayers);
        serverShotsManager.SetPlayersWithoutGuns(ghostPlayers);
        serverInventoryManager.SetPlayersWithoutInventory(ghostPlayers);
    });
    serverSceneManager.GetServerTowns().SetLingeringHandler([this](PlayerId playerId, bool lingering)
                                                            { serverPlayerControls.SetGhost(playerId, lingering); });
    serverDialogsManager.SetTalkHandler([this](PlayerId speakerId, bool talking)
                                  { serverPlayerControls.SetTalk(speakerId, talking); });
    serverSceneManager.GetServerTowns().SetPuppets(
        [this](PlayerId playerId) { return vehiclesManager.FindPuppetObjectId(playerId); },
        [this](int objectId) { return vehiclesManager.FindPlayerOfPuppet(objectId).has_value(); });
    serverSceneManager.GetServerTowns().SetInTownHandler([this](PlayerId playerId, bool inTown)
                                                         { serverPlayerControls.SetInTown(playerId, inTown); });
}

// The towns' gates and passages: their ghosts, their line, a truck put out of a town, a talk's eject.
void CoopMode::SetUpTowns()
{
    // A story talk's result that takes its speaker out of a town (LeaveTown in the town's script: the bandits of
    // TheBase throw the player out to fight them) is the caravan's: its members in that town leave it too.
    serverSceneManager.GetServerTowns().SetLeavingHandler(
        [this](PlayerId playerId, const std::string& townName)
        {
            if (!serverDialogsManager.OnTownLeft(playerId) || !GetCaravan().IsMember(playerId))
            {
                return;
            }
            SceneEvents::TownEject sceneEvent;
            for (const PlayerId memberId : GetCaravan().GetMembers())
            {
                if (memberId != playerId && serverSceneManager.GetServerTowns().GetTownInside(memberId) == townName)
                {
                    sceneEvent.townWaits.push_back({memberId, townName, true, true});
                }
            }
            if (!sceneEvent.townWaits.empty())
            {
                Log::Write("towns: player {}'s story talk took it out of '{}': {} other member(s) there leave too",
                           playerId, townName, sceneEvent.townWaits.size());
                serverSession.SendSceneEvent(sceneEvent);
            }
        });
    serverSceneManager.GetServerTowns().SetGhosts(configuration.gateBlocking ==
                                                  MultiplayerExtensionConfiguration::GateBlocking::Ghost);
    serverSceneManager.GetServerTowns().SetQueued(configuration.townGateMode ==
                                                  MultiplayerExtensionConfiguration::TownGateMode::Queued);
    serverSceneManager.GetServerTowns().SetGhostTimeoutHandler([this](PlayerId playerId) { PlaceStuckGhost(playerId); });
    // a client's passage through a town's gate: the host's town drives its truck, every game moves
    // it as the host's snapshot says (relayed in place of the client's own States), the client
    // follows it exactly while the host marks it (PlayerControls ServerDriven)
    serverSceneManager.GetServerTowns().SetPassageHandler([this](PlayerId playerId, bool passing)
    {
        OnTownPassage(playerId, passing);
    });
    // a truck put out of a town that does not take it: moved in its own game as an admin's teleport
    serverSceneManager.GetServerTowns().SetMoveTruckHandler(
        [this](PlayerId playerId, const Vector3& place)
        {
            TeleportPlayer(playerId, place);
        });
    // a town's deals are the trucks' in that town
    serverTownDealsManager.SetInTownFunction([this](PlayerId playerId, const std::string& townName)
                                             { return serverSceneManager.GetServerTowns().IsInTown(playerId, townName); });
}

// The shared cutscenes: the trucks they hide, who tells them, the trucks put back after them.
void CoopMode::SetUpCinematics()
{
    serverCinematicsManager.SetHideOthers(configuration.cinematicOtherTrucks ==
                                          MultiplayerExtensionConfiguration::CinematicOtherTrucks::Hide);
    serverCinematicsManager.SetCutsceneHandler([this](const StoryWalker& walker, PlayerId tellerId, bool playing)
                                         { serverPlayerControls.SetCutscene(walker, tellerId, playing); });
    serverCinematicsManager.SetCutsceneTellers(
        // the clients' puppets
        [this](int objectId) { return vehiclesManager.FindPlayerOfPuppet(objectId).value_or(NetworkProtocol::UnassignedPlayerId); },
        // at once: the trigger's script runs next, with the new story teller's truck
        [this](StoryWalker& walker)
        {
            if (&walker == caravan)
            {
                SendCaravan();
            }
            UpdateStoryTeller();
        });
    // a cutscene may put a vehicle or a building where a hidden truck stood (Lisa's car): it comes
    // back on the nearest free place, as a building's placement moves it (OnScriptObjectPlaced)
    serverCinematicsManager.SetTrucksShownHandler([this](const std::vector<PlayerId>& playerIds) {
        for (const PlayerId playerId : playerIds)
        {
            const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
            Vector3 position;
            if (puppet == nullptr || !puppet->GetPosition(position))
            {
                continue;
            }
            const std::optional<Vector3> place = AdminCommands::FindFreeTruckPlace(position, puppet->GetObjectId());
            if (!place || (*place - position).Length() < FreePlaceTolerance)
            {
                continue;
            }
            Log::Write("cinematic: player {}'s truck stood where the cutscene put something: moved to ({:.1f}, {:.1f}, {:.1f})",
                       playerId, place->x, place->y, place->z);
            TeleportPlayer(playerId, *place);
        }
    });
}

// Where a joining or respawning player's truck comes: the explored map and the towns' prices it gets, the
// places no truck is put on, the truck a destroyed player gets back.
void CoopMode::SetUpJoinQueue()
{
    serverExploredMapManager.SetUp(storyManager, coopSave, configuration.exploredMap);
    serverTownPricesManager.SetUp(storyManager);
    joinQueue.SetChangedHandler([this] { RequestRefresh(); });
    joinQueue.SetSpawnedInTownHandler([this](PlayerId playerId, const std::string& townName)
    {
        serverSceneManager.GetServerTowns().PutInside(townName, playerId);
    });
    // no truck comes into a level's exit, a location a trigger that can fire listens to (its script would run for
    // a truck nobody drove there) or the box of a building a script placed. A player's own saved place may be in
    // any of those locations: its truck stood there at the save, as the game's own truck stands in them when a save
    // loads (their triggers fire for it then); an exit's prompt is the location travel's (LocationTravelManager).
    joinQueue.SetBlockedPlaceFunction([this](const Vector3& place, bool savedPlace)
    {
        if (triggerZonesTick != tickCount)
        {
            triggerZones = TriggerZones::Read();
            triggerZonesTick = tickCount;
        }
        const bool zone = !savedPlace && (locationTravel.IsInExitZone(place) || triggerZones.Contains(place));
        return zone ||
               std::ranges::any_of(scriptBuildings, [&place](int buildingId)
                                   { return AdminCommands::IsTruckPlaceTakenBy(place, buildingId); });
    });
    // a player's truck dies with its guns on it (only its trunk can drop into the chest); as it dies, still whole, it is
    // the truck of its player's respawn (OnVehicleDropChest)
    serverSceneManager.GetServerChests().SetKeepsGunsFunction([this](int vehicleId)
                                                              { return vehiclesManager.FindPlayerOfPuppet(vehicleId).has_value(); });
    joinQueue.SetBreakableNearFunction([this](const Vector3& place, float distance)
                                       { return sceneManager.GetWorldObjects().IsStandingBreakableNear(place, distance); });
}

// A level's personal triggers (configuration/TriggersMap): each run by the server for its own player, with
// that player's truck and money.
void CoopMode::SetUpPersonalTriggers()
{
    // a client's game reports its personal trigger with the game event that fired it: run only as that player's
    // context allows (ServerPersonalTriggers)
    serverSession.SetPersonalTriggerHandler(
        [this](PlayerId playerId, const std::string& triggerName, std::int32_t eventId)
        {
            if (personalTriggers.Accept(playerId, triggerName, eventId))
            {
                RequestPersonalTrigger(playerId, triggerName);
            }
        });
    personalTriggers.SetRunHandler([this](PlayerId playerId, const std::string& triggerName)
                                   { RequestPersonalTrigger(playerId, triggerName); });
    personalTriggers.SetTownInside([this](PlayerId playerId)
                                   { return serverSceneManager.GetServerTowns().GetTownInside(playerId); });
    personalTriggers.SetGhostHandler([this](PlayerId playerId, bool ghost)
                                     { serverSceneManager.GetServerTowns().SetScriptGhost(playerId, ghost); });
    personalTriggers.SetCutsceneHandlers(
        [this](PlayerId playerId, bool playing) { serverPlayerControls.SetPersonalCutscene(playerId, playing); },
        [this](PlayerId playerId, std::uint32_t number) { serverSession.SendPersonalCutsceneEnd(playerId, number); });
    serverSession.SetPersonalCutsceneEndHandler([this](PlayerId playerId, std::uint32_t number, bool skipped)
                                                { personalTriggers.OnCutsceneEnded(playerId, number, skipped); });
    PersonalScriptRuns::SetVariablesSwap([this](int playerId, bool start)
                                            { personalTriggers.SwapVariables(static_cast<PlayerId>(playerId), start); });
    // the host's own fire of a personal trigger by a player's truck (its location's event): that player's, believed
    serverSceneManager.SetPersonalObservedHandler(
        [this](const SceneListener::Events::ObservedFire& fire)
        {
            const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(fire.eventObjectId);
            if (playerId && personalTriggers.AcceptObserved(*playerId, fire.triggerName, fire.eventId))
            {
                RequestPersonalTrigger(*playerId, fire.triggerName);
            }
        });
    serverSceneManager.SetPersonalRunHandler([this](const ScriptRun& run) { personalTriggers.OnRun(run); });
    serverSceneManager.SetLevelActivationHandler([this](const std::string& triggerName)
                                                 { personalTriggers.OnLevelActivation(triggerName); });
    // a personal trigger runs with its player's truck and its money (the host's record)
    PersonalScriptRuns::SetPlayerMainReader(
        [this](int playerId) -> std::optional<PersonalScriptRuns::PlayerMain>
        {
            const auto player = static_cast<PlayerId>(playerId);
            const int truckId = vehiclesManager.FindPuppetObjectId(player);
            const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(player);
            if (truckId < 0 || !money)
            {
                return std::nullopt;
            }
            return PersonalScriptRuns::PlayerMain{truckId, *money};
        });
    PersonalScriptRuns::SetMoneyWriter([this](int playerId, std::int32_t money)
                                          { serverSession.SetPlayerMoney(static_cast<PlayerId>(playerId), money); });
}

// The server session's settings and what its clients' requests and changes do here.
void CoopMode::SetUpSession()
{
    serverSession.SetAllPlayersAdmins(configuration.allPlayersAdmins);
    serverSession.SetCinematicSkipMode(configuration.cinematicSkip);
    serverSession.SetVoiceChat(configuration.voiceChatMode, static_cast<float>(configuration.localVoiceDistance));
    serverSession.SetSyncInspector(configuration.syncInspector);
    serverSession.SetGetUnstuckRequestHandler([this](PlayerId playerId) { GetPlayerUnstuck(playerId); });
    serverSession.SetClientJoinedHandler([this](PlayerId playerId) { OnClientJoined(playerId); });
    serverSession.SetPlayerRemovedHandler([this](const RemovedPlayer& removed) { OnPlayerRemoved(removed); });
    serverSession.SetPlayerLeftHandler([this](const LeftPlayer& left) { OnPlayerLeft(left); });
    serverSession.SetLeaderChangeHandler([this](const LeaderChangeRequest& request) { HandOverLeadershipFor(request); });
    serverSession.SetServerDrivenTruckReader([this](PlayerId playerId) -> std::optional<VehicleSnapshot>
    {
        VehicleSnapshot snapshot;
        std::string failure;
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        if (puppet == nullptr || !puppet->IsValid() || !puppet->ReadSnapshot(snapshot, failure))
        {
            return std::nullopt;
        }
        return snapshot;
    });
    serverSession.SetServerTruckReader([this](PlayerId playerId) -> std::optional<ServerSession::ServerTruck>
    {
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        const EngineVehicle* const vehicle = puppet != nullptr ? puppet->GetEngineVehicle() : nullptr;
        Vector3 position;
        if (vehicle == nullptr || !puppet->GetPosition(position))
        {
            return std::nullopt;
        }
        return ServerSession::ServerTruck{position, vehicle->GetTopSpeed().value_or(0.0f)};
    });
    serverSession.SetHostRoleCommandHandler([this](const Session::HostRoleCommand& command) { RunHostRoleCommand(command); });
    serverSession.SetChatCommandHandler([this](PlayerId playerId, const std::string& text) { RunChatCommand(playerId, text); });
    serverSession.SetBanCheck([this](std::string_view name, const NetworkAddress& address)
                              { return banList.IsBanned(name, address.steamId); });
    // A client's game makes a quest change only in a script of the story it runs: the story teller's (the level's
    // scripts' talks and message boxes are its) and a talk's speaker's (its replies' results; any client's while the
    // talks are not the server's). Every other client replays the host's scripts, whose changes this game made first.
    serverSession.SetQuestChangeHandler(
        [this](PlayerId playerId, const std::string& questName, std::uint8_t action)
        {
            const StoryWalker* const story = storyManager.FindStory(playerId);
            const bool mayChange = (story != nullptr && story->GetStoryTeller() == playerId) || !dialogsStarted ||
                                   serverDialogsManager.HasTalk(playerId);
            serverSceneManager.GetServerQuests().ApplyPlayerChange(playerId, questName, action, mayChange);
        });
    serverSession.SetAfkSettings(configuration.afkMinutes * 60.0, configuration.afkKickMinutes * 60.0, configuration.afkProtection);
    serverSession.SetRadarSource(&ReadRadar);
    serverSession.SetGameTimeChangesReported(gameTimeEventKnown);
    // the money itself comes as rewards: the receiver's private line names the giver
    serverSession.SetMoneyTransferredHandler(
        [this](PlayerId fromPlayerId, PlayerId toPlayerId, std::int32_t amount)
        {
            SendPrivateNotice(toPlayerId, {"ep_mp_MoneyReceived", {session.GetPlayerName(fromPlayerId), std::to_string(amount)}, {}});
        });
}

// What a client entering the level gets of the server's world: its scene, its towns, its story.
void CoopMode::SetUpSceneSources()
{
    // a player that joins a walker gets its story (a caravan's quests, in its quest log)
    storyManager.SetMemberAddedHandler(
        [this](StoryWalker& walker, PlayerId playerId) { walker.ShareStory(playerId, serverSceneManager.GetServerQuests()); });
    // a client's fresh level gets the buildings and effects the server's scripts made, its trees, fences, ...
    // broken and removed as the server's, and the rest of the server's scene
    using namespace NetworkProtocol;
    serverSession.AddSceneSource("scene objects", [](PlayerId) { return SplitSceneObjects(SceneObjects::Collect()); });
    serverSession.AddSceneSource("breakable objects", [this](PlayerId)
                                 { return SplitSceneBreakables(serverSceneManager.GetServerWorldObjects().CollectBreakables()); });
    serverSession.AddSceneSource("loot chests", [this](PlayerId)
                                 { return SplitPresentChests(serverSceneManager.GetServerChests().CollectChests()); });
    serverSession.AddSceneSource("town gates", [](PlayerId) { return SplitTownGates(ServerTownsManager::CollectGates()); });
    serverSession.AddSceneSource("the towns whose leave asks the level's scripts", [this](PlayerId)
                                 { return std::vector<SceneEvent>{ServerTownsManager::CollectLeaveQuestions(levelName)}; });
    serverSession.AddSceneSource("the players inside the towns",
                                 [this](PlayerId)
                                 {
                                     SceneEvents::TownPlayers townPlayers;
                                     townPlayers.townWaits = serverSceneManager.GetServerTowns().CollectTownPlayers();
                                     return std::vector<SceneEvent>{std::move(townPlayers)};
                                 });
    serverSession.AddSceneSource("turrets", [this](PlayerId)
                                 { return SplitStaticAutoGuns(serverStaticAutoGunsManager.CollectAll(worldVehiclesManager, vehiclesManager)); });
    serverSession.AddSceneSource("bosses", [this](PlayerId) {
        std::vector<SceneEvent> parts = SplitBossObjects(serverBossesManager.CollectAll());
        std::ranges::move(SplitBossProgress(serverBossesManager.CollectProgress()), std::back_inserter(parts));
        return parts;
    });
    serverSession.AddSceneSource("the towns' shops", [](PlayerId) { return SplitTownArticles(ServerTownShopsManager::CollectArticles()); });
    serverSession.AddSceneSource("the towns' storages", [](PlayerId) { return ServerTownStoragesManager::CollectStorages(); });
    serverSession.AddSceneSource("quest states (shared: for a joined member's quest log)", [this](PlayerId playerId)
                                 { return serverSceneManager.GetServerQuests().CollectQuestParts(playerId); });
    serverSession.AddSceneSource("the story (quest items, spoken counts, variables, records)", [this](PlayerId)
                                 { return serverSceneManager.GetServerStory().CollectStory(); });
    serverSession.AddSceneSource("the sides' relationships", [](PlayerId) { return ServerRelationsManager::CollectRelations(); });
    serverSession.AddSceneSource("the vehicles' part damage", [this](PlayerId)
                                 { return SplitVehicleDamages(serverSceneManager.GetServerPartDamage().CollectDamages()); });
    serverSession.AddSceneSource("the kept hits on vehicles", [this](PlayerId)
                                 { return SplitVehicleHits(serverSceneManager.GetServerPartDamage().CollectHits()); });
}

// A level script's message box: the story teller (a personal trigger's: its player) answers it, the location
// travel takes an exit's prompt.
void CoopMode::SetUpScriptQuestions()
{
    SceneListener::SetMessageBoxAsker(
        [this](const SceneListener::ScriptMessageBox& box)
        {
            if (box.personalPlayer < 0 &&
                locationTravel.TakesPrompt(box, cinematicsManager.IsPlaying(), joinQueue.GetLastPlacedTime(), GetSecondsSinceStart()))
            {
                return SceneListener::EndScriptAnswer;
            }
            return scriptQuestions.Ask(box);
        });
    // a script's message box pauses the script while its player answers it: the server's game goes on
    EngineGame::SetScriptPausing(true);
    scriptQuestions.SetStoryTellerReader(
        [this] { return GetCaravan().Exists() ? GetCaravan().GetStoryTeller() : NetworkProtocol::UnassignedPlayerId; });
    scriptQuestions.SetPersonalRerun([this](PlayerId playerId, std::string triggerName, std::vector<std::int8_t> answers)
                                     { personalTriggerRequests.push_back({playerId, std::move(triggerName), std::move(answers)}); });
    serverSession.SetMessageBoxAnswerHandler([this](std::uint32_t question, std::int32_t answer)
                                             { scriptQuestions.Answer(question, answer); });
}

// The game's events only the server follows.
void CoopMode::RegisterRoleListeners()
{
    if (!RegisterListener<&CoopMode::OnRadarChanged>())
    {
        Log::Write("radar upgrades NOT synchronized while playing (only when a player's truck spawns)");
    }
    if (!RegisterListener<&CoopMode::OnScriptObjectPlaced>())
    {
        Log::Write("a building a script places on a player's truck is NOT moved off it first (no ScriptObjectPlacedEvent)");
    }
    if (!RegisterListener<&CoopMode::OnHelpShow>())
    {
        Log::Write("the dedicated server may show a help window nobody closes (no HelpShowEvent)");
    }
    if (!RegisterListener<&CoopMode::OnVehicleDropChest>())
    {
        Log::Write("a destroyed player's respawn is NOT its truck as it died (no VehicleDropChestEvent)");
    }
    if (!RegisterListener<&CoopMode::OnGameLoading>())
    {
        Log::Write("a loaded game's co-op save is NOT read: its players start next to the story teller (no GameLoadingEvent)");
    }
    if (!RegisterListener<&CoopMode::OnCollisionDamage>())
    {
        Log::Write("a client's ram does the damage of the speed its puppet comes in with (no CollisionDamageEvent)");
    }
}

// A contact's damage is the speed the two bodies meet with. A client's truck's puppet follows the truck's States, and
// the truck's own game resolves its contacts first: its States after a ram carry the truck as it came out of it, so the
// puppet meets the other here behind the truck and nearly as slow as it bounced off (a ram of nothing). Its damage here
// takes the puppet's velocity as the truck came in, from its States; the physics keeps the puppet's own.
void CoopMode::OnCollisionDamage(CollisionDamageEvent& event)
{
    if (FindImpactVelocity(event.objectId, event.otherObjectId, event.point, event.linearVelocity))
    {
        event.setVelocity = 1;
    }
    if (event.otherObjectId >= 0 && FindImpactVelocity(event.otherObjectId, event.objectId, event.point, event.otherLinearVelocity))
    {
        event.setOtherVelocity = 1;
    }
}

// The newest velocity of the truck's States before a contact of its own game stopped it: the speed toward the contact's
// point falls between two States by more than driving can lose in a State's time (a contact's shock; braking loses well
// under it). None in the last RecentVelocitySeconds: the puppet's own velocity is its truck's. Taken once for a pair:
// the next steps of the same contact (up to RecentVelocitySeconds later) are the bounce, as in the truck's game.
bool CoopMode::FindImpactVelocity(int puppetObjectId, int otherObjectId, const float* point, float* velocity)
{
    constexpr float ImpactSpeedDrop = 3.0f;  // m/s between two States
    const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(puppetObjectId);
    if (!playerId || serverSession.IsServerDriven(*playerId))
    {
        return false;
    }
    const double now = GetSecondsSinceStart();
    std::erase_if(impacts, [now](const auto& entry) { return now - entry.second > ServerSession::RecentVelocitySeconds; });
    if (impacts.contains({puppetObjectId, otherObjectId}))
    {
        return false;
    }
    const EnginePhysicObject* const puppet = EnginePhysicObject::Find(puppetObjectId);
    const std::optional<Vector3> position = puppet != nullptr ? puppet->GetPosition() : std::nullopt;
    if (!position)
    {
        return false;
    }
    Vector3 direction = Vector3(point[0], point[1], point[2]) - *position;
    const float length = direction.Length();
    if (length < 0.001f)
    {
        return false;
    }
    direction = direction * (1.0f / length);
    const std::deque<ServerSession::TimedVelocity> states = serverSession.GetRecentVelocities(*playerId);
    for (std::size_t index = states.size(); index >= 2; --index)
    {
        const Vector3& before = states[index - 2].velocity;
        if (before.Dot(direction) - states[index - 1].velocity.Dot(direction) > ImpactSpeedDrop)
        {
            velocity[0] = before.x;
            velocity[1] = before.y;
            velocity[2] = before.z;
            impacts[{puppetObjectId, otherObjectId}] = now;
            if (configuration.detailedLogs)
            {
                Log::Write("collision: player {}'s puppet {} meets {} with its States' {:.1f} m/s toward it (not {:.1f})",
                           *playerId, puppetObjectId, otherObjectId, before.Dot(direction), states.back().velocity.Dot(direction));
            }
            return true;
        }
    }
    return false;
}

void CoopMode::OnGameLoading(const GameLoadingEvent& event)
{
    savedGameLoading = true;
    coopSave.Load(CoopSave::GetFile(event.mapsFolder));
}

// Inside a vehicle's death, before any part breaks off: a player's truck as it dies, whole, is the truck of its
// player's respawn (UserJoinQueue).
void CoopMode::OnVehicleDropChest(const VehicleDropChestEvent& event)
{
    const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(event.objectId);
    const EngineVehicle* const vehicle = playerId ? EngineVehicle::Find(event.objectId) : nullptr;
    if (std::optional<std::string> truck = vehicle != nullptr ? vehicle->SaveXml() : std::nullopt)
    {
        joinQueue.SetLastTruck(*playerId, std::move(*truck));
    }
}

// A client left the session (whatever its truck was: a destroyed one's player too): what was kept for its player id
// goes, as the next who joins gets that id.
void CoopMode::OnPlayerLeft(const LeftPlayer& left)
{
    SendNotice({left.timedOut ? "ep_mp_ChatTimedOut" : "ep_mp_ChatLeft", {left.name}, {}});
    joinQueue.ForgetPlayer(left.playerId);
    serverTownJobsManager.ForgetPlayer(left.playerId);
    serverInventoryManager.Forget(left.playerId);
}

// What a player's Host Cooperative and New Game / Load do, from the main menu once it is shown.
void CoopMode::StartNetworkRole()
{
    std::string status;
    if (!StartHosting(status))
    {
        return;  // (logged)
    }
    menu.SetUnattended(configuration.serverDifficulty);
    menu.RequestMainMenuProfile(configuration.serverProfile);
    if (configuration.serverSave.empty())
    {
        menu.RequestMainMenuGame(true);
    }
    else
    {
        menu.RequestMainMenuSave(configuration.serverSave);
    }
}

// A played level left for the main menu without a new game pending: the server ends its session.
void CoopMode::PlayAlone()
{
    if (!session.IsStarted())
    {
        return;
    }
    Log::Write("no longer hosting: playing alone now");
    session.Stop();
    EngineGame::SetTownStoragesFilledByGame(true);  // the next level's towns are its own
    transport.Close();
    ForgetSession();
}

std::string CoopMode::DescribeHosting() const
{
    if (!session.IsStarted())
    {
        return "";
    }
    const std::size_t players = session.GetRemotePlayers().size();
    const std::string port = std::to_string(configuration.port);
    std::string text = players == 0 ? EngineTexts::Format("ep_mp_HostingOnPort", {port})
                                    : EngineTexts::Format("ep_mp_HostingOnPortPlayers", {port, std::to_string(players)});
    if (joinQueue.GetWaitingCount() > 0)
    {
        text += EngineTexts::Format(joinQueue.GetState() == UserJoinQueue::State::Cinematic ? "ep_mp_JoinWaitingCinematic"
                                    : joinQueue.GetState() == UserJoinQueue::State::InTown  ? "ep_mp_JoinWaitingInTown"
                                                                                            : "ep_mp_JoinWaiting",
                                    {std::to_string(joinQueue.GetWaitingCount())});
    }
    return text;
}

// The game's save must not have the other players' trucks (their puppets): they go to the co-op save.
void CoopMode::PrepareSave()
{
    // the save keeps the level's own player truck as the player's, not the story teller's puppet
    if (storyVehicleId >= 0)
    {
        saveTruck.emplace(-1);
    }
    if (!session.IsStarted())
    {
        return;
    }
    coopSave.ForgetPlaces();  // only the players online now keep a place in this save
    RecordPlayers();
    // the save's player truck as a player's (not hidden: loaded alone, it would stay so)
    if (EngineVehicle* const level = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId()))
    {
        level->SetHidden(false);
    }
}

void CoopMode::AfterSave(const GameSavedEvent& event)
{
    if (event.saved != 0)
    {
        lastSaveTime = GetSecondsSinceStart();
    }
    saveTruck.reset();
    if (storyVehicleId >= 0 && EngineGame::GetPlayerVehicleStandIn() != storyVehicleId)
    {
        storyVehicleId = -1;  // chosen again next tick
    }
    if (!session.IsStarted())
    {
        return;
    }
    HideLevelTruck();
    if (event.saved != 0)
    {
        coopSave.Save(CoopSave::GetFile(event.mapsFolder));
    }
}

// Its game time goes to the clients.
void CoopMode::FollowGameTimeChange(std::int64_t after)
{
    serverSession.ReportGameTimeChange(after);
}

void CoopMode::OnWeatherAppliedRole()
{
    serverSession.SetWeather(appliedWeather, appliedDayTime);  // to the clients
}

// every player of the server is a member of its caravan (new ones join, the ones gone leave),
// founded by the player with the host role, who leads it; a change goes to the clients. client: the
// host's caravan.
void CoopMode::UpdateCaravan()
{
    const auto getName = [this](PlayerId playerId) { return session.GetPlayerName(playerId); };
    {
        const bool founded = !GetCaravan().Exists() &&
                             serverSession.GetHostRolePlayerId() != NetworkProtocol::UnassignedPlayerId;
        if (founded)
        {
            GetCaravan().Found(serverSession.GetHostRolePlayerId());
        }
        if (storyManager.UpdateMembers(GetCaravan(), session.GetPlayerIds()) || founded)
        {
            serverSession.SetCaravan(GetCaravan().GetState());
            Log::Write("caravan: {}", GetCaravan().Describe(getName));
        }
    }
}

// The players' trucks go to the next map as records (RecordPlayersForMap).
EventResult CoopMode::OnPassToMap(const PassToMapEvent& event)
{
    if (session.IsStarted() && levelPlayed)
    {
        // the location as the caravan leaves it, its players' places with it: saved here, while the exit's script
        // runs (the game's own autosave is a script's call too), as the level changes right after
        if (configuration.autosaveLocationExit)
        {
            Autosave(Autosaves::Kind::LocationExit,
                     EngineTexts::Format("ep_mp_AutosaveLocationExit", {Autosaves::GetLevelShownName(levelName),
                                                                        Autosaves::GetLevelShownName(event.mapName)}));
        }
        RecordPlayersForMap(event.mapName);
    }
    return EventResult::Continue;
}

// Its game runs the scripts first: that player's game, which runs the same script later, sent its States before the
// move; they wait until it has the scene events.
void CoopMode::OnScriptMovedTruck(PlayerId playerId, double now, bool personal, const Vector3& from)
{
    serverSession.HoldStatesUntilSceneSeen(playerId, now);
    // A level's script moves the game's player truck: the story teller's, the caravan's (a personal trigger's run
    // moves its own player's only). A cutscene's move counts at its end (OnOwnCinematicEnded); a direct one now.
    if (personal || !GetCaravan().Exists() || playerId != GetCaravan().GetStoryTeller())
    {
        return;
    }
    if (cinematicsManager.IsPlaying())
    {
        // the script that started the cutscene (this frame) may have moved the truck before its start
        if (!cutsceneTellerPlace || cutsceneJustStarted)
        {
            cutsceneTellerPlace = from;
        }
        return;
    }
    scheduler.RunNextFrame([this] { FollowStoryTeller("a script moved the story teller's truck"); });
}

void CoopMode::OnOwnCinematicStarted(bool storyCutscene)
{
    const WrappedPlayerVehicle* const teller =
        GetCaravan().Exists() ? vehiclesManager.FindPuppet(GetCaravan().GetStoryTeller()) : nullptr;
    Vector3 place;
    if (storyCutscene && !cutsceneTellerPlace && teller != nullptr && teller->GetPosition(place))
    {
        cutsceneTellerPlace = place;
        cutsceneJustStarted = true;
        scheduler.RunNextFrame([this] { cutsceneJustStarted = false; });
    }
}

// A story cutscene that took the story teller's truck far (a new region: more than FollowCutsceneDistance from where
// it began) takes the caravan along; a shorter one (a drive up to an npc) does not.
void CoopMode::OnOwnCinematicEnded(bool storyCutscene)
{
    constexpr float FollowCutsceneDistance = 100.0f;  // metres
    const std::optional<Vector3> from = std::exchange(cutsceneTellerPlace, std::nullopt);
    const WrappedPlayerVehicle* const teller =
        GetCaravan().Exists() ? vehiclesManager.FindPuppet(GetCaravan().GetStoryTeller()) : nullptr;
    Vector3 place;
    if (storyCutscene && from && teller != nullptr && teller->GetPosition(place) &&
        (place - *from).Length() > FollowCutsceneDistance)
    {
        scheduler.RunNextFrame([this] { FollowStoryTeller("a cutscene took the story teller's truck far"); });
    }
}

void CoopMode::FollowStoryTeller(std::string_view why)
{
    if (!session.IsStarted() || !levelPlayed || !GetCaravan().Exists())
    {
        return;
    }
    const PlayerId tellerId = GetCaravan().GetStoryTeller();
    const WrappedPlayerVehicle* const teller = vehiclesManager.FindPuppet(tellerId);
    if (teller == nullptr || !teller->IsValid() || session.IsPlayerDestroyed(tellerId))
    {
        return;
    }
    ServerTownsManager& towns = serverSceneManager.GetServerTowns();
    if (towns.IsInTown(tellerId))
    {
        Log::Write("caravan: {}: nobody follows: the story teller is in a town (or its gate)", why);
        return;
    }
    for (const PlayerId memberId : GetCaravan().GetMembers())
    {
        const WrappedPlayerVehicle* const puppet = memberId != tellerId ? vehiclesManager.FindPuppet(memberId) : nullptr;
        if (puppet == nullptr || !puppet->IsValid() || session.IsPlayerDestroyed(memberId))
        {
            continue;  // the story teller, or no living truck (a wreck stays one)
        }
        // shortcut: a truck in a town, inside or in its gate's passage, stays (moving it would break the town's
        // state); take it out first (TownEject) when the caravan should leave the town too
        if (towns.IsInTown(memberId))
        {
            Log::Write("caravan: {}: player {} stays in its town (or its gate)", why, memberId);
            continue;
        }
        const double now = GetSecondsSinceStart();
        const std::optional<SpawnOrder> place = joinQueue.FindPlaceNear(*teller, serverSession, now);
        if (!place)
        {
            Log::Write("caravan: {}: no free place next to it for player {}", why, memberId);
            continue;
        }
        joinQueue.NotePlaceGiven(place->position, now);  // the next member's search does not take it
        towns.LeaveLines(memberId);  // far from the gate it waited at
        Log::Write("caravan: {}: player {} follows to ({:.1f}, {:.1f}, {:.1f})", why, memberId, place->position.x,
                   place->position.y, place->position.z);
        TeleportPlayer(memberId, place->position);
    }
}

void CoopMode::OnTownPassage(PlayerId playerId, bool passing)
{
    serverSession.SetServerDriven(playerId, passing);
    serverPlayerControls.SetServerDriven(playerId, passing);
}

void CoopMode::SendCaravan()
{
    serverSession.SetCaravan(GetCaravan().GetState());
}

// The server view (a dedicated server's shown window): whose truck its camera follows; with the caravan destroyed,
// none (the waiting text). The server has no player of its own: no truck destroyed, no caravan window.
void CoopMode::ShowLives()
{
    const bool playing = levelPlayed && session.IsStarted();
    const std::string text =
        spectatedPlayerId >= 0
            ? EngineTexts::Format("ep_mp_Watching", {session.GetPlayerName(static_cast<PlayerId>(spectatedPlayerId))})
            : EngineTexts::Get("ep_mp_WaitingForTeammateTruck");
    menu.SetSpectating(playing && IsServerViewShown() ? MultiplayerMenu::SpectatorWindow::ServerView
                                                      : MultiplayerMenu::SpectatorWindow::None,
                       text, true, std::string(), spectatorFollowsView);
    menu.SetCaravanDestroyed(MultiplayerMenu::CaravanWindow::None);
}

void CoopMode::SetServerSoundVolume(float amount)
{
    if (!EngineGame::SetSoundVolumeScale(amount))
    {
        Log::Write("the server's sound volume cannot be set (no sound system)");
    }
}

void CoopMode::DescribeOverlayRole(MultiplayerExtensionOverlay::Status& status) const
{
    status.host = status.sessionStarted;
    status.dedicatedServer = true;
    status.serverName = std::format("hosting on port {}", configuration.port);
}

#ifdef MULTIPLAYER_EXTENSION_DEBUG
void CoopMode::AddOverlayBots(MultiplayerExtensionOverlay::Status& status, const OverlayVehicleReader& readWorldVehicle) const
{
    for (const DebugBotsManager::BotInfo& bot : botsManager.GetBots())
    {
        status.bots.push_back({bot.objectId, bot.name, static_cast<int>(bot.behaviour), bot.destroyed,
                               readWorldVehicle(bot.objectId)});
    }
}
#endif

void CoopMode::SetGhostImmortal(int truckId, bool ghost)
{
    LuaGame::GetVehicleById(truckId).SetImmortalMode(ghost);
}

// A player's truck in a town takes no hit at all, whatever the town (with a gate or without) and gate-blocking: a
// game played alone stops the world behind the town's windows, in co-op the world goes on around a truck whose player
// is in them. The immortal mode of a ghost only keeps a truck from dying: its health still goes down. An admin's
// invincible truck (SetInvincible) takes no hit either; the players' own games take none of their own.
EventResult CoopMode::FilterDamage(VehicleDamageEvent& event)
{
    const std::optional<PlayerId> playerId = vehiclesManager.FindPlayerOfPuppet(event.objectId);
    const bool protectedTruck =
        playerId && (serverSceneManager.GetServerTowns().IsInTown(*playerId) || session.IsPlayerInvincible(*playerId));
    return protectedTruck ? EventResult::Block : EventResult::Continue;
}

void CoopMode::ForgetRemoteGameRole()
{
    locationTravel.Forget();
}

bool CoopMode::RunRoleAdminCommand(const NetworkProtocol::AdminCommand& command)
{
    if (command.action == NetworkProtocol::AdminAction::ResetInfectionZones)
    {
        AdminCommands::ResetInfectionZones(command, session);
        return true;
    }
    if (command.action == NetworkProtocol::AdminAction::CaravanTeleport)
    {
        FollowStoryTeller("an admin's caravan teleport");
        return true;
    }
    if (command.action == NetworkProtocol::AdminAction::Kick || command.action == NetworkProtocol::AdminAction::Ban)
    {
        const PlayerId target = command.GetTargetPlayerId();
        const bool ban = command.action == NetworkProtocol::AdminAction::Ban;
        if (target == serverSession.GetHostRolePlayerId())
        {
            Log::Write("admin {}: the host-role player is not {} (its leave ends the server)", command.adminPlayerId,
                       ban ? "banned" : "kicked");
            return true;
        }
        RemovePlayer(target, session.GetPlayerName(target), ban,
                     std::format("by admin {} ('{}')", command.adminPlayerId, session.GetPlayerName(command.adminPlayerId)));
        return true;
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (DebugBotsManager::IsBotAction(command.action))
    {
        botsManager.Run(command);
        return true;
    }
#endif
    return false;
}

namespace
{
    // the first word of text and the text after it, without the spaces around them
    std::pair<std::string_view, std::string_view> SplitFirstWord(std::string_view text)
    {
        const auto trimFront = [](std::string_view part)
        {
            const std::size_t first = part.find_first_not_of(' ');
            return first == std::string_view::npos ? std::string_view() : part.substr(first);
        };
        text = trimFront(text);
        const std::size_t end = text.find(' ');
        if (end == std::string_view::npos)
        {
            return {text, {}};
        }
        return {text.substr(0, end), trimFront(text.substr(end))};
    }
}

void CoopMode::RunChatCommand(PlayerId playerId, std::string_view text)
{
    Log::Write("chat command of player {}: '{}'", playerId, text);
    const auto [command, rest] = SplitFirstWord(text);
    if (command == "/vote")
    {
        const auto [kind, argument] = SplitFirstWord(rest);
        StartChatVote(playerId, kind, argument);
        return;
    }
    SendPrivateNotice(playerId, {"ep_mp_ChatCommandUnknown", {std::string(command)}, {}});
}

// /vote caravan-teleport: the caravan's other members next to the story teller's truck (a lifeline for one that
// cannot reach it); /vote kick <name>: that player out of the session (a punishment, or a fresh start for a player
// whose game went wrong). The caravan votes (more than half of its members agree; the player to kick does not vote).
void CoopMode::StartChatVote(PlayerId playerId, std::string_view kind, std::string_view argument)
{
    if (kind != "caravan-teleport" && kind != "kick")
    {
        SendPrivateNotice(playerId, {"ep_mp_ChatVoteUsage", {}, {}});
        return;
    }
    if (chatVoteOpen)
    {
        SendPrivateNotice(playerId, {"ep_mp_ChatVoteBusy", {}, {}});
        return;
    }
    std::string reasonId = "ep_mp_VoteCaravanTeleport";
    std::vector<std::string> reasonArguments;
    std::vector<PlayerId> nonVoters;
    std::function<void()> onPassed = [this] { FollowStoryTeller("the caravan's vote"); };
    if (kind == "kick")
    {
        if (argument.empty())
        {
            SendPrivateNotice(playerId, {"ep_mp_ChatVoteUsage", {}, {}});  // no vote to kick nobody
            return;
        }
        const std::optional<PlayerId> target = serverSession.FindPlayerByName(argument);
        if (!target)
        {
            SendPrivateNotice(playerId, {"ep_mp_ChatKickNoPlayer", {std::string(argument)}, {}});
            return;
        }
        const std::string targetName = session.GetPlayerName(*target);
        if (*target == serverSession.GetHostRolePlayerId())
        {
            SendPrivateNotice(playerId, {"ep_mp_ChatKickHostRole", {targetName}, {}});
            return;
        }
        reasonId = "ep_mp_VoteKick";
        reasonArguments = {targetName};
        nonVoters = {*target};
        onPassed = [this, targetId = *target, targetName]
        { RemovePlayer(targetId, targetName, false, "by the caravan's vote"); };
    }
    // set before: a vote its starter alone decides ends inside StartVote
    chatVoteOpen = true;
    const std::uint32_t voteId = serverVotingManager.StartVote(
        GetCaravan(), reasonId, std::move(reasonArguments), VoteThreshold::Half, playerId,
        [this, onPassed](std::uint32_t, VoteResult result)
        {
            chatVoteOpen = false;
            if (result == VoteResult::Passed)
            {
                onPassed();
            }
        },
        std::move(nonVoters));
    if (voteId == 0)
    {
        chatVoteOpen = false;
        SendPrivateNotice(playerId, {"ep_mp_ChatVoteNotStarted", {}, {}});
    }
}

void CoopMode::RemovePlayer(PlayerId playerId, std::string name, bool ban, std::string why)
{
    // not inside the session's handling of a message (a chat line, an admin's command, a vote's choice): the kick
    // ends a client's connection
    scheduler.RunNextFrame([this, playerId, name, ban, why]
    {
        // a player that left meanwhile: its id may be a new player's
        if (name.empty() || Session::FoldNickname(session.GetPlayerName(playerId)) != Session::FoldNickname(name))
        {
            Log::Write("player {} ('{}') is not {}: it is not here", playerId, name, ban ? "banned" : "kicked");
            return;
        }
        if (ban && !banList.Add(name, serverSession.GetPlayerSteamId(playerId)))
        {
            Log::Write("bans: '{}' is banned while this server runs (banned.toml could not be written)", name);
        }
        Log::Write("player {} ('{}') is {} {}", playerId, name, ban ? "banned" : "kicked", why);
        SendNotice({ban ? "ep_mp_ChatBanned" : "ep_mp_ChatKicked", {name}, {}});
        serverSession.KickPlayer(playerId, ban ? NetworkProtocol::JoinRefusal::Banned : NetworkProtocol::JoinRefusal::Kicked,
                                 std::string(ban ? "banned " : "kicked ") + why);
    });
}

bool CoopMode::StartTestVote(VoteThreshold threshold)
{
    // nobody agrees at the start: every member votes in the popup
    return serverVotingManager.StartVote(GetCaravan(), "ep_mp_VoteTest", {}, threshold, NetworkProtocol::UnassignedPlayerId,
                                         {}) != 0;
}

void CoopMode::StopRole()
{
    ServerConsole::SetCloseAction(nullptr, {});
    EngineGame::SetScriptPausing(false);
    session.Stop();
    transport.Close();
}

void CoopMode::OnLevelLoadedEarly()
{
    cutsceneTellerPlace.reset();
    cutsceneJustStarted = false;
    lastSaveTime = GetSecondsSinceStart();
    autosaves.ForgetPending();
    personalTriggerRequests.clear();
    scriptQuestions.Forget(std::nullopt);
    personalTriggers.ForgetAll();
    SetLevelHeld(levelPlayed);  // the lobby: from the load (before the level's first update) to Start
    if (levelPlayed && session.IsStarted())
    {
        ServerConsole::WriteReady();
    }
    // what its triggers fire (a start cutscene among them) waits until the lobby's players have their trucks: they
    // watch it together
    SceneListener::SetDeferring(levelPlayed);
}

void CoopMode::OnLevelLoadedRole(bool leftLevel)
{
    lobbyEnding = false;
    scriptBuildings.clear();  // (object ids start again with every level)
    // a new game: everybody starts next to the host; the story's next map: the records made as the
    // story left the map before (each player's own truck)
    if (!savedGameLoading && levelName != passedToMap)
    {
        coopSave.Clear();
    }
    savedGameLoading = false;
    passedToMap.clear();
    serverSession.SetWeather(appliedWeather, appliedDayTime);  // to the clients
    // A played level left for the main menu: the server goes there for a caravan restart (its new game pending);
    // else it closes (its players: "Host closed the server").
    if (leftLevel && !levelPlayed && session.IsStarted() && !menu.IsMainMenuGamePending())
    {
        PlayAlone();
    }
    serverSession.SetLevel(levelPlayed ? levelName : std::string());
    joinQueue.Reset();
    // every client loads the new level fresh, its quest log empty: the caravan's quests go into it with its truck's
    // spawn there, as for a member that joined (a quest's state alone fills no quest log)
    if (levelPlayed && storyManager.HasCaravan(caravan))
    {
        for (const PlayerId memberId : caravan->GetMembers())
        {
            if (memberId != session.GetLocalPlayerId())
            {
                caravan->ShareStory(memberId, serverSceneManager.GetServerQuests());
            }
        }
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    botsManager.Forget();
#endif
}

bool CoopMode::RefreshSession()
{
    EngineGame::SetPlayerFuelBurn(true);  // its own game counts the fuel
    if (serverSession.HasHostRoleLeft())
    {
        RunPendingAutosave(true);  // its progress, and the others', before the server's game ends
        CloseCoopServer("the player with the host role left");
        return false;
    }
    playerControls.OnSessionChanged();
    return true;
}

void CoopMode::RefreshLevel()
{
    if (!session.IsStarted())
    {
        return;
    }
    SendSpawnWaits();
    serverTownJobsManager.UpdateServerVehicles();
    if (lobbyEnding && !levelHeld && !serverSession.IsAnyTruckComing())
    {
        lobbyEnding = false;  // every truck of the lobby is there: the level's start scripts
        FireDeferredScripts();
    }
}

void CoopMode::OnLevelTicking()
{
    if (session.IsStarted())
    {
        HideLevelTruck();
    }
}

// The game spawns an infection zone's gang or a wanderer only where its last drawn frame did not show, and the server
// draws no frame: each player's view is marked here, every tick, from its truck's place (the checked one of its last
// State: the camera stays near it) and its camera's yaw. A client's word on what it shows is not taken: it could
// claim the whole map. The half angle is wider than the game's view on any screen shape and covers the camera's turn
// between two states; a truck whose camera is not known yet sees all around.
void CoopMode::MarkCellsOnScreen()
{
    constexpr float ViewHalfAngle = std::numbers::pi_v<float> / 3.0f;  // 60 degrees to either side
    std::vector<EngineProtocolCameraView> views;
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        if (player.hasVehicle)
        {
            views.push_back({player.vehicle.position.x, player.vehicle.position.z, player.camera.yaw,
                             player.camera.known ? ViewHalfAngle : std::numbers::pi_v<float>});
        }
    }
    EngineGame::SetCellsOnScreen(views);
}

// Not hosting yet (the main menu's scene before its game): no lobby, joining or travel vote (the vote's Lua wrapper
// of the game's message box is not installed).
void CoopMode::TickAfterSession([[maybe_unused]] bool hasLocalVehicle, double now)
{
    if (!session.IsStarted())
    {
        return;
    }
    if (levelPlayed)
    {
        MarkCellsOnScreen();
    }
    const PlayerId tellerId = GetCaravan().GetStoryTeller();
    // the lobby: the players load the level, nobody gets a truck
    joinQueue.Update(serverSession, coopSave, vehiclesManager, levelName, tellerId,
                     serverPlayerControls.HasReason(tellerId, PlayerControls::Town),
                     serverSceneManager.GetServerTowns().GetTownInside(tellerId), cinematicsManager.IsPlaying(), levelHeld, now);
    locationTravel.Update(cinematicsManager.IsPlaying(), now);
    RunPersonalTriggers();
    if (configuration.autosaveTimed && levelPlayed && !levelHeld && !autosaves.IsPending() &&
        now - lastSaveTime >= configuration.autosaveMinutes * 60.0)
    {
        autosaves.Request(Autosaves::Kind::Timed,
                          EngineTexts::Format("ep_mp_AutosaveTimed", {Autosaves::GetLevelShownName(levelName), FormatClock()}));
    }
    // at the start of the next frame, as the host-role player's saves (RunHostRoleCommand): not inside the level's tick
    if (autosaves.IsPending() && !cinematicsManager.IsPlaying() && !scheduler.IsScheduled(autosaveTask))
    {
        autosaveTask = scheduler.RunNextFrame([this] { RunPendingAutosave(false); });
    }
    serverCinematicsManager.AfterLevelTick();
    serverSession.SendGameTime(EngineGame::GetGameTime(), now);
    if (!weatherEventKnown)  // no WeatherAppliedEvent: read every tick
    {
        appliedWeather = EngineGame::GetWeather();
        appliedDayTime = EngineGame::GetDayTime();
        serverSession.SetWeather(appliedWeather, appliedDayTime);
    }
}

void CoopMode::TickAfterTrucks()
{
    ReportDestroyedPuppets();
}

void CoopMode::TickEnd([[maybe_unused]] const VehicleSnapshot* localVehicle, [[maybe_unused]] double now)
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    if (session.IsStarted())  // the server's bots reach the clients as world vehicles
    {
        botsManager.Update(serverSession, now);
    }
#endif
}

void CoopMode::OnAfkChanged(PlayerId playerId, bool afk)
{
    SendNotice({afk ? "ep_mp_ChatAfk" : "ep_mp_ChatBack", {session.GetPlayerName(playerId)}, {}});
    RequestRefresh();  // an AFK player tells no story
    GameMode::OnAfkChanged(playerId, afk);
}

// a client starts getting the world: the others hear of it, it gets every player's control
// and the world vehicles.
void CoopMode::OnClientJoined(PlayerId playerId)
{
    SendNotice({"ep_mp_ChatJoined", {session.GetPlayerName(playerId)}, {}});
    serverPlayerControls.ResendAll();
    serverNavPointsManager.SendAll(playerId);
    serverExploredMapManager.SendAll(playerId);
    serverTownPricesManager.SendAll(playerId);
    // its own state of the level's personal triggers as the co-op save keeps it (a rejoin, a load)
    if (const SavedPlayer* const saved = coopSave.Find(session.GetPlayerName(playerId), levelName))
    {
        personalTriggers.Restore(playerId, saved->personal);
    }
    if (worldVehiclesRunning)
    {
        serverWorldVehiclesManager.OnClientJoined();
    }
}

// a player's truck left the session: where it was, what it carried (the co-op save).
void CoopMode::OnPlayerRemoved(const RemovedPlayer& removed)
{
    // first: a truck saved in the middle of an exchange lacks the parts moved to the try-on truck
    serverTownDealsManager.EndTradeSession(removed.playerId, false);
    // ... and what its open inventory window put down
    serverInventoryManager.TakeBackWindowGround(removed.playerId, vehiclesManager, false);
    serverCinematicsManager.OnPlayerLeft(removed.playerId);  // the shared cutscene does not wait for its copy
    RecordPlayer(removed.name, removed.player, serverSceneManager.GetServerTowns().GetTownInside(removed.playerId), removed.money,
                 SavePuppetTruck(removed.playerId), personalTriggers.GetState(removed.playerId));
    // its progress since the last save is only in memory now: a save that has it (the host-role player's leave closes
    // the server: Refresh saves first). A truck that only left the level (its player plays on) is no leave.
    const bool quit = removed.leave == RemovedPlayer::Leave::Quit && configuration.autosavePlayerLeave;
    const bool lost = removed.leave == RemovedPlayer::Leave::LostConnection && configuration.autosavePlayerLost;
    if ((quit || lost) && levelPlayed && !levelHeld && !removed.name.empty())
    {
        autosaves.Request(lost ? Autosaves::Kind::PlayerLost : Autosaves::Kind::PlayerLeft,
                          EngineTexts::Format(lost ? "ep_mp_AutosavePlayerLost" : "ep_mp_AutosavePlayerLeft",
                                              {removed.name, Autosaves::GetLevelShownName(levelName), FormatClock()}));
    }
    serverInventoryManager.Forget(removed.playerId);
    serverShotsManager.ForgetPlayer(removed.playerId);
    serverPlayerControls.Forget(removed.playerId);
    serverSceneManager.GetServerTowns().ForgetPlayer(removed.playerId);
    serverDialogsManager.ForgetPlayer(removed.playerId);
    scriptQuestions.Forget(removed.playerId);
    personalTriggers.ForgetPlayer(removed.playerId);
}

// a new game (the caravan was destroyed): the server stays, the game goes to the main menu
// and does what its New Game does there (the players join the new level as ever).
void CoopMode::StartNewGame()
{
    caravanChoiceMade = true;
    serverNavPointsManager.Forget();  // the new game's map has none
    coopSave.ForgetExplored();  // ... nor any explored square
    if (!EngineGame::QuitToMainMenu())
    {
        Log::Write("cannot go to the main menu for a new game");
        return;
    }
    menu.RequestMainMenuGame(true);
    Log::Write("a new game on this server");
    RequestRefresh();
}

// what the player with the host role has it do - the game's save and load (as its own
// windows' and quick keys' would, at the start of the next frame: not inside the level's tick),
// a new game, the server closed.
void CoopMode::RunHostRoleCommand(const Session::HostRoleCommand& command)
{
    using Kind = NetworkProtocol::HostRoleCommandKind;
    switch (command.kind)
    {
    case Kind::Save:
        scheduler.RunNextFrame(
            [this, command]
            {
                if (!levelPlayed)
                {
                    Log::Write("save: no level to save");
                    return;
                }
                MakeLevelTruckTheHosts();
                const bool saved = EngineGame::SaveGame(command.saveDescription, command.saveName, command.quickSave);
                Log::Write("save: the host-role player's save '{}' ('{}'){}", command.saveName, command.saveDescription,
                           saved ? "" : " NOT written");
            });
        return;
    case Kind::Load:
        scheduler.RunNextFrame(
            [this, command]
            {
                caravanChoiceMade = true;
                const bool loaded = EngineGame::LoadSavedGame(command.saveName);
                Log::Write("load: the host-role player's saved game '{}'{}", command.saveName,
                           loaded ? "" : " NOT loaded (not a save of this game's current profile?)");
            });
        return;
    case Kind::NewGame:
        StartNewGame();
        return;
    case Kind::CloseServer:
        CloseCoopServer("the player with the host role closed it");
        return;
    case Kind::StartAdventure:
        if (!levelHeld)
        {
            Log::Write("lobby: the host-role player's start, but no lobby");
            return;
        }
        Log::Write("lobby: the host-role player starts the caravan adventure ({} player(s) in the lobby)",
                   serverSession.GetPlayersWaitingForPlace().size());
        SetLevelHeld(false);
        // as the level's start in a game alone, where its truck is there from its load: the lobby's
        // trucks first (the level's own truck place), its scripts once they are all there (Refresh)
        lobbyEnding = true;
        return;
    }
}

// a client that leads the caravan gives the leadership to another member (as it arrives).
void CoopMode::HandOverLeadershipFor(const LeaderChangeRequest& request)
{
    if (!GetCaravan().HandOverLeadership(request.fromPlayerId, request.toPlayerId))
    {
        Log::Write("caravan: player {} cannot give the leadership to player {} (not the leader, or no other member)",
                   request.fromPlayerId, request.toPlayerId);
        return;
    }
    Log::Write("caravan: player {} gave the leadership to player {}", request.fromPlayerId, request.toPlayerId);
    serverSession.SetCaravan(GetCaravan().GetState());
    SendNotice({"ep_mp_ChatNewLeader", {session.GetPlayerName(request.toPlayerId)}, {}});
    Log::Write("caravan: {}", GetCaravan().Describe([this](PlayerId playerId) { return session.GetPlayerName(playerId); }));
}

// The routine judges the place in the host's world, whose vehicles and objects are the shared ones. The puppet
// follows the client's states again until the client's truck has moved there too.
void CoopMode::GetPlayerUnstuck(PlayerId playerId)
{
    const int objectId = vehiclesManager.FindPuppetObjectId(playerId);
    EngineVehicle* const puppet = objectId >= 0 ? EngineVehicle::Find(objectId) : nullptr;
    if (puppet == nullptr || session.IsPlayerDestroyed(playerId) || !puppet->GetUnstuck())
    {
        Log::Write("get unstuck: player {}'s truck cannot be moved here (no living truck, or no physics body)", playerId);
        return;
    }
    const EnginePhysicObject* const body = EnginePhysicObject::Find(objectId);
    const std::optional<Vector3> position = body != nullptr ? body->GetPosition() : std::nullopt;
    const std::optional<Quaternion> rotation = body != nullptr ? body->GetRotation() : std::nullopt;
    if (!position || !rotation)
    {
        Log::Write("get unstuck: player {}'s truck has no place to read", playerId);
        return;
    }
    NetworkProtocol::GetUnstuckResultPacket result;
    result.position = *position;
    result.rotation = *rotation;
    serverSession.SendGetUnstuckResultTo(playerId, result);
    Log::Write("get unstuck: player {}'s truck at ({:.1f}, {:.1f}, {:.1f})", playerId, position->x, position->y, position->z);
}

// dedicated server, the lobby's end: the triggers that fired meanwhile run their scripts (each
// fired again: on its next update).
void CoopMode::FireDeferredScripts()
{
    SceneListener::SetDeferring(false);
    for (const int triggerId : SceneListener::TakeDeferred())
    {
        if (EngineTrigger* const trigger = EngineTrigger::Find(triggerId))
        {
            trigger->Fire();
            Log::Write("scene: the lobby is over: trigger {} fired again", triggerId);
        }
    }
}

void CoopMode::SetLevelHeld(bool held)
{
    if (held == levelHeld)
    {
        return;
    }
    if (!EngineGame::SetLevelHeld(held))
    {
        Log::Write("lobby: the level cannot be held; it runs at once");
        held = false;
    }
    levelHeld = held;
    serverSession.SetLevelHeld(held);
    Log::Write("{}", held ? "lobby: the level held until the host-role player starts the caravan adventure"
                    : "lobby: the level runs");
    RequestRefresh();
}

// the game's help windows (its profile's auto help, a level script's ShowHelp) are modals that wait for a
// player to close them; the dedicated server has no player, so it shows none. The players' games show theirs.
EventResult CoopMode::OnHelpShow(const HelpShowEvent& event)
{
    if (configuration.detailedLogs)
    {
        Log::Write("help window '{}' not shown (the server has no player)", event.helpId);
    }
    return EventResult::Block;
}

// A dedicated server hosts at once: the players connect to it on the co-op port.
bool CoopMode::StartHosting(std::string& status)
{
    session.Stop();
    EngineGame::SetTownStoragesFilledByGame(true);  // a host's towns are its own
    UseProfileName();
    ForgetRemoteGame();
    std::string errorMessage;
    if (!transport.Open(configuration.port, &steam, [](const std::string& message) { Log::Write("{}", message); },
                        errorMessage))
    {
        Log::Write("not hosting: cannot listen on UDP port {}: {}", configuration.port, errorMessage);
        status = EngineTexts::Format("ep_mp_CannotHost", {std::to_string(configuration.port), errorMessage});
        return false;
    }
    serverSession.SetHostRoleKey(configuration.hostRoleKey);
    banList.Load(EngineProtocol::GetDataDirectory() / "banned.toml");
    if (configuration.hostRoleKey.empty())
    {
        Log::Write("no -host-key: no player gets the host role (a co-op server is started by Host Cooperative)");
    }
    serverSession.Start(static_cast<std::size_t>(configuration.maximumPlayers), transport,
                      [](const std::string& message) { Log::Write("{}", message); });
    serverSession.SetLevel(levelPlayed ? levelName : std::string());
    joinQueue.Reset();
    Log::Write("hosting on UDP port {}{}; the first player founds the caravan", configuration.port,
               steam.IsStarted() ? " and through Steam" : "");
    // a friend's Join game reaches this host through Steam
    steam.SetJoinAddress(steam.IsStarted() ? NetworkAddress::FromSteamId(steam.GetSteamId()).ToString() : std::string());
    status = DescribeHosting();
    RequestRefresh();
    return true;
}

// a script placed an object (a building of CreateNewDummyObject, ...), before the game's next
// physics step: a player's truck whose place it takes is moved next to the story teller first - its
// puppet here at once (its damage is this game's), its own truck by the teleport, which reaches its
// game before this script's run does. The level's designers keep the player's truck's places free,
// not the places of the other players' trucks.
void CoopMode::OnScriptObjectPlaced(const ScriptObjectPlacedEvent& event)
{
    const EngineObject* const placed = EngineObject::Find(event.objectId);
    if (!session.IsStarted() || placed == nullptr)
    {
        return;
    }
    if (placed->IsKindOf(EngineClasses::Vehicle))
    {
        BringCaravanToStoryTeller(event.objectId);
        return;
    }
    if (!placed->IsKindOf(EngineClasses::DummyObject))
    {
        return;
    }
    if (std::ranges::find(scriptBuildings, event.objectId) == scriptBuildings.end())
    {
        scriptBuildings.push_back(event.objectId);  // no truck is put there later either (UserJoinQueue)
    }
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        Vector3 position;
        if (puppet == nullptr || !puppet->GetPosition(position) ||
            !AdminCommands::IsTruckPlaceTakenBy(position, event.objectId))
        {
            continue;
        }
        // next to the story teller's truck (its own: around it), where no building stands
        const WrappedPlayerVehicle* const teller = vehiclesManager.FindPuppet(GetCaravan().GetStoryTeller());
        const double now = GetSecondsSinceStart();
        const std::optional<SpawnOrder> place =
            joinQueue.FindPlaceNear(teller != nullptr ? *teller : *puppet, serverSession, now);
        if (!place)
        {
            Log::Write("scene: object {} is placed on player {}'s truck; no free place for it", event.objectId, playerId);
            continue;
        }
        joinQueue.NotePlaceGiven(place->position, now);
        Log::Write("scene: object {} is placed on player {}'s truck: it is moved to ({:.1f}, {:.1f}, {:.1f}) near {}",
                   event.objectId, playerId, place->position.x, place->position.y, place->position.z,
                   teller != nullptr && teller != puppet ? "the story teller" : "itself");
        TeleportPlayer(playerId, place->position);
    }
}

// A level's script moves the game's player truck where the story goes on (r2m1's cutscene puts it into the ParisBoss's
// arena, closed behind it): a single player's game moves the whole party so. Every other member's truck comes next to
// the story teller's, as a building placed on a truck moves it (a cutscene hides them meanwhile; one a later placement
// stands on is moved off it as the cutscene ends).
void CoopMode::BringCaravanToStoryTeller(int placedTruckId)
{
    const PlayerId tellerId = GetCaravan().GetStoryTeller();
    const WrappedPlayerVehicle* const teller = vehiclesManager.FindPuppet(tellerId);
    if (teller == nullptr || teller->GetObjectId() != placedTruckId)
    {
        return;  // not the story teller's truck: another vehicle of the scene
    }
    const double now = GetSecondsSinceStart();
    for (const PlayerId playerId : GetCaravan().GetMembers())
    {
        if (playerId == tellerId || vehiclesManager.FindPuppet(playerId) == nullptr)
        {
            continue;
        }
        const std::optional<SpawnOrder> place = joinQueue.FindPlaceNear(*teller, serverSession, now);
        if (!place)
        {
            Log::Write("scene: the story teller's truck was placed by a script; no free place near it for player {}",
                       playerId);
            continue;
        }
        joinQueue.NotePlaceGiven(place->position, now);
        Log::Write("scene: the story teller's truck was placed by a script: player {}'s truck follows to ({:.1f}, {:.1f}, {:.1f})",
                   playerId, place->position.x, place->position.y, place->position.z);
        TeleportPlayer(playerId, place->position);
    }
}

// its scripts changed the radar (an upgrade): every player's radar is the same.
void CoopMode::OnRadarChanged([[maybe_unused]] const RadarChangedEvent& event)
{
    if (session.IsStarted())
    {
        if (const std::optional<RadarSettings> radar = ReadRadar())
        {
            serverSession.SetRadar(*radar);
        }
    }
}

// the caravan's story teller is the host while its truck lives, else a random member whose
// truck lives (it stays while it lives; multiplayer/Caravan.h); a change goes to the clients. While a
// teammate tells the story, its puppet is the game's player truck here (LuaGame::GetPlayerVehicle),
// so the level's scripts and cutscenes, the locations and the target info take it, and the
// quests go on with it (the level's Lua is not changed). The host's keys still drive its own
// truck (EngineGame::SetPlayerVehicleStandIn). A client runs the host's scripts (the scene events)
// on its copy of the story teller's truck (SceneListener::SetStoryVehicle): only the story teller's
// truck takes part in a cutscene, its moves come from its own game (a puppet's are its player's),
// and the others' trucks stay where they are (they were all put on the same spot before).
void CoopMode::UpdateStoryTeller()
{
    SceneListener::SetStoryVehicle(-1);
    int objectId = -1;
    if (session.IsStarted() && levelPlayed && GetCaravan().Exists())
    {
        std::vector<PlayerId> alivePlayerIds;
        // the destroyed players' trucks are not among them; a joining player has no truck yet
        for (const auto& [playerId, player] : session.GetRemotePlayers())
        {
            if (vehiclesManager.FindPuppetObjectId(playerId) >= 0)
            {
                alivePlayerIds.push_back(playerId);
            }
        }
        // an AFK member tells no story while another one can
        std::vector<PlayerId> activePlayerIds;
        std::ranges::copy_if(alivePlayerIds, std::back_inserter(activePlayerIds),
                             [this](PlayerId playerId) { return !session.IsPlayerAfk(playerId); });
        if (!activePlayerIds.empty())
        {
            alivePlayerIds = std::move(activePlayerIds);
        }
        if (GetCaravan().ChooseStoryTeller(GetCaravan().GetLeader(), alivePlayerIds, storyTellerRandom()))
        {
            serverSession.SetCaravan(GetCaravan().GetState());
            Log::Write("caravan: player {} ('{}') tells the story now", GetCaravan().GetStoryTeller(),
                       session.GetPlayerName(GetCaravan().GetStoryTeller()));
        }
        objectId = vehiclesManager.FindPuppetObjectId(GetCaravan().GetStoryTeller());
    }
    SetStoryVehicle(objectId);
}

// the co-op server closes at once (the player with the host role left or closed it): every
// player is told the host closed it (the session's Leave, the connections closed after what was
// sent); a dedicated server's game ends.
void CoopMode::CloseCoopServer(std::string_view why)
{
    Log::Write("{}: the co-op server closes", why);
    session.Stop();
    transport.Close();
    ForgetRemoteGame();
    DisbandCaravan();
    if (!EngineGame::QuitGame())
    {
        Log::Write("the dedicated server's game cannot end by itself");
    }
}

// once in line (a client asks again while the trigger keeps firing in its game and its run has not come), and not while
// its message box waits for the player's answer
void CoopMode::RequestPersonalTrigger(PlayerId playerId, const std::string& triggerName)
{
    if (std::ranges::none_of(personalTriggerRequests, [&](const PersonalTriggerRequest& request)
                             { return request.playerId == playerId && request.triggerName == triggerName; }) &&
        !scriptQuestions.IsAsking(playerId, triggerName))
    {
        personalTriggerRequests.push_back({playerId, triggerName});
    }
}

// in the order they came; a trigger whose run for another player has not happened yet waits for the next tick.
void CoopMode::RunPersonalTriggers()
{
    for (auto request = personalTriggerRequests.begin(); request != personalTriggerRequests.end();)
    {
        const WrappedTrigger trigger = WrappedTrigger::FindByName(request->triggerName);
        const char* const refusal = !trigger.IsValid()      ? "no such trigger here"
                                    : !trigger.IsPersonal() ? "it is not personal here"
                                    : vehiclesManager.FindPuppetObjectId(request->playerId) < 0 ? "its player has no truck here"
                                                                                                : nullptr;
        if (refusal != nullptr)
        {
            Log::Write("scene: player {}'s personal trigger '{}' not run: {}", request->playerId, request->triggerName,
                       refusal);
            request = personalTriggerRequests.erase(request);
            continue;
        }
        if (!PersonalScriptRuns::RunFor(trigger.GetId(), request->playerId, request->messageBoxAnswers))
        {
            ++request;
            continue;
        }
        ServerTownsManager& towns = serverSceneManager.GetServerTowns();
        towns.ShowForPersonalScript(request->playerId);
        if (trigger.MakesPlayerGhost())
        {
            towns.SetScriptGhost(request->playerId, true);  // before its script moves the truck; its end: ServerPersonalTriggers
        }
        Log::Write("scene: '{}' runs for player {} (its personal trigger{})", request->triggerName, request->playerId,
                   request->messageBoxAnswers.empty()
                       ? std::string()
                       : std::format(", {} message box answer(s) given", request->messageBoxAnswers.size()));
        request = personalTriggerRequests.erase(request);
    }
}

// before the host-role player's save, the level's own player truck becomes that player's
// truck (its place, truck, look, health, fuel and shells, trunk, money): the save's player truck,
// so the save loads with the host-role player as the main player (alone too); the other players
// go to the co-op save.
void CoopMode::MakeLevelTruckTheHosts()
{
    const PlayerId hostId = serverSession.GetHostRolePlayerId();
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(hostId);
    std::string prototypeName;
    Vector3 position;
    Quaternion rotation;
    VehicleAppearance appearance;
    float health = 0.0f;
    if (puppet == nullptr || !puppet->IsValid() || !puppet->GetPrototypeName(prototypeName) ||
        !puppet->GetPosition(position) || !puppet->GetRotation(rotation) || !puppet->ReadAppearance(appearance) ||
        !puppet->GetHealth(health))
    {
        Log::Write("save: the host-role player has no truck here: the level's own stays as it is");
        return;
    }
    // its place as its game reported it last, as the co-op save takes the other players': the puppet follows
    // the reports only within a margin (placed exactly beyond it), so standing it may be a metre or two off
    if (const auto remote = session.GetRemotePlayers().find(hostId);
        remote != session.GetRemotePlayers().end() && remote->second.hasVehicle)
    {
        position = remote->second.vehicle.position;
        rotation = remote->second.vehicle.rotation;
    }
    const TruckSupplies supplies = puppet->ReadSupplies();
    WrappedPlayerVehicle level = WrappedPlayerVehicle::Find();
    if (std::string levelPrototype; !level.GetPrototypeName(levelPrototype) || levelPrototype != prototypeName)
    {
        // The replaced truck must be deleted before the save writes the scene (below). Inside the objects' update (a
        // location exit's autosave runs in the exit trigger's script) the deletion pass is refused: the level's own
        // truck stays then. Outside it, this pass deletes what the server's next update would.
        if (!EngineGame::DeleteRemovedObjects())
        {
            Log::Write("save: the level's own truck stays a '{}' (inside the objects' update its replacement could not "
                       "be deleted before the save)", levelPrototype);
            return;
        }
        // the replacement removes the game's player truck: the level's own, not the story teller's puppet standing in
        const MainPlayerBorrower ownTruck(-1);
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        if (!LuaGame::ReplacePlayerVehicle(prototypeName).IsValid())
        {
            Log::Write("save: the level's own truck cannot become a '{}': {}", prototypeName, LuaScript::GetLastError());
            return;
        }
        level = WrappedPlayerVehicle::Find();  // (hidden as it spawned)
        // The truck it replaced is removed, deleted by the server's next update; the save that follows writes the scene
        // now, and with it the removed truck's wheels a second time ("is already saved to XML"; the game's next step
        // crashed). The game's own deletion pass first, as a level's load runs it (not refused: the one above ran).
        EngineGame::DeleteRemovedObjects();
    }
    // the parts, health and supplies of one model never go onto another (a truck of mixed parts does not load)
    if (std::string levelPrototype; !level.GetPrototypeName(levelPrototype) || levelPrototype != prototypeName)
    {
        Log::Write("save: the level's own truck is a '{}', not the host-role player's '{}': it stays as it is",
                   levelPrototype, prototypeName);
        return;
    }
    level.SetRotation(rotation);
    level.SetPositionOnGround(position);
    level.ApplyAppearance(appearance, "the level's own truck (the host-role player's)");
    level.SetHealth(health);
    level.ApplySupplies(supplies);
    if (const std::optional<std::vector<SavedItem>> trunk = serverInventoryManager.GetKnownInventory(hostId))
    {
        std::map<std::string, std::int32_t> wanted;
        for (const SavedItem& item : *trunk)
        {
            wanted[item.prototypeName] += item.amount;
        }
        unsigned changes = 0;
        InventoryManager::SetTrunk(level, wanted, changes);
    }
    if (const std::optional<std::int32_t> money = serverSession.GetPlayerMoney(hostId); money && *money >= 0)
    {
        LuaGame::SetPlayerMoney(*money);
    }
    Log::Write("save: the level's own truck is the host-role player's '{}'", prototypeName);
}

void CoopMode::SendSpawnWaits()
{
    const SpawnWait wait = levelHeld                                                     ? SpawnWait::Lobby
                           : joinQueue.GetState() == UserJoinQueue::State::Cinematic     ? SpawnWait::Cinematic
                           : joinQueue.GetState() == UserJoinQueue::State::InTown        ? SpawnWait::InTown
                           : joinQueue.GetState() == UserJoinQueue::State::NoLivingTruck ? SpawnWait::NoTruck
                           : joinQueue.GetState() == UserJoinQueue::State::NoPlace       ? SpawnWait::NoPlace
                                                                                         : SpawnWait::Queue;
    std::vector<ScenePlayerControl> waits;
    for (const WaitingPlayer& player : serverSession.GetPlayersWaitingForPlace())
    {
        if (!player.respawn)
        {
            waits.push_back({player.playerId, static_cast<std::uint8_t>(wait)});
        }
    }
    if (waits == sentSpawnWaits)
    {
        return;
    }
    sentSpawnWaits = waits;
    SceneEvents::SpawnWaits sceneEvent;
    sceneEvent.playersWithoutControl = std::move(waits);
    serverSession.SendSceneEvent(sceneEvent);
}

void CoopMode::SendNotice(SceneNotice notice)
{
    SceneEvents::ChatNotice sceneEvent;
    sceneEvent.notice = notice;
    serverSession.SendSceneEvent(sceneEvent);
    ShowNotice(notice);
}

// where every playing player's truck is and what it is (on a save; a player that
// leaves is recorded then, see TakeRemovedPlayers).
void CoopMode::RecordPlayers()
{
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        serverInventoryManager.TakeBackWindowGround(playerId, vehiclesManager, true);
        RecordPlayer(session.GetPlayerName(playerId), player, serverSceneManager.GetServerTowns().GetTownInside(playerId),
                     serverSession.GetPlayerMoney(playerId).value_or(-1), SavePuppetTruck(playerId),
                     personalTriggers.GetState(playerId));
    }
}

// The game passes only its own player's truck to the next map: the host's, which is no player's. Each
// player's own truck goes there as a record without a place, so in the new level the join queue gives
// it next to the story teller's, with its parts, damage, trunk and money; a player without its truck there (destroyed,
// still waiting for its place) gets a copy of the story teller's, with its own money. The records of the map left go:
// their places are of that map.
void CoopMode::RecordPlayersForMap(const std::string& mapName)
{
    coopSave.Clear();
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        SavedPlayer record;
        record.name = session.GetPlayerName(playerId);
        if (record.name.empty())
        {
            continue;
        }
        if (const auto player = session.GetRemotePlayers().find(playerId);
            player != session.GetRemotePlayers().end() && player->second.hasVehicle)
        {
            serverInventoryManager.TakeBackWindowGround(playerId, vehiclesManager, false);
            record.truckSave = SavePuppetTruck(playerId);
        }
        record.levelName = mapName;
        record.money = serverSession.GetPlayerMoney(playerId).value_or(-1);
        coopSave.Remember(std::move(record));
    }
    passedToMap = mapName;
    Log::Write("location travel: {} player(s) recorded for '{}'", coopSave.GetCount(), mapName);
}

std::string CoopMode::SavePuppetTruck(PlayerId playerId) const
{
    const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
    const EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    return vehicle != nullptr ? vehicle->SaveXml().value_or(std::string()) : std::string();
}

// money: as the player reported it last (-1: not known, the record before keeps its own);
// truckSave: the truck as the game saves it (empty without a puppet: the record before keeps its
// own). The truck is recorded only so: its parts, health, fuel, shells and trunk are in it.
void CoopMode::RecordPlayer(const std::string& name, const RemotePlayer& player, std::string townName,
                                  std::int32_t money, std::string truckSave, SavedPersonalState personal)
{
    if (!levelPlayed || name.empty() || !player.hasVehicle)
    {
        return;
    }
    SavedPlayer record;
    if (const SavedPlayer* const before = coopSave.Find(name, levelName); before != nullptr)
    {
        record.camera = before->camera;
        record.money = before->money;
        record.truckSave = before->truckSave;
    }
    if (player.camera.known)
    {
        record.camera = player.camera;
    }
    if (money >= 0)
    {
        record.money = money;
    }
    if (!truckSave.empty())
    {
        record.truckSave = std::move(truckSave);
    }
    record.name = name;
    record.levelName = levelName;
    record.position = player.vehicle.position;
    record.rotation = player.vehicle.rotation;
    record.placeKnown = true;
    record.townName = std::move(townName);
    record.personal = std::move(personal);
    coopSave.Remember(std::move(record));
}

// the clients' trucks destroyed in this game (their puppets) are destroyed for everyone.
void CoopMode::ReportDestroyedPuppets()
{
    for (const ServerVehiclesManager::DestroyedPuppet& destroyed : serverVehiclesManager.TakeDestroyedPlayers())
    {
        const SharedVehicleReference by = worldVehiclesManager.ShareVehicle(destroyed.damageSourceObjectId, vehiclesManager);
        serverSession.SetPlayerDestroyed(destroyed.playerId, by, static_cast<std::uint8_t>(destroyed.deathKind));
        SendNotice({"ep_mp_ChatDestroyed", {session.GetPlayerName(destroyed.playerId)}, by});
    }
}

// Who may show a dedicated server's window: the host-role player when coop-mode.toml's
// server-view-expose allows it; a Debug build's any admin (the test setups look at it).
bool CoopMode::MayShowServerView(PlayerId playerId) const
{
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    static_cast<void>(playerId);
    return true;
#else
    return configuration.serverViewExposed && playerId == serverSession.GetHostRolePlayerId();
#endif
}

// A dedicated server's window shown to look at its world (an admin's ServerView): its frames, its
// input and its ImGui window again, the camera on a player's truck (UpdateSpectating: the one
// picked in the Players tab, else the story teller); hidden again: headless.
void CoopMode::SetServerViewShown(bool shown)
{
    if (shown == serverViewShown)
    {
        return;
    }
    if (!EngineGame::SetHeadless(!shown))
    {
        Log::Write("the server's window cannot be {}", shown ? "shown" : "hidden");
        return;
    }
    serverViewShown = shown;
    Log::Write("the server's window {}", shown ? "shown (an admin looks at its world)" : "hidden again");
    RequestRefresh();
}

// Every StatusLogIntervalSeconds (an EngineProtocolScheduler timer).
// the level ticks per second since the last call, to the admins.
void CoopMode::SendServerStats()
{
    const double now = GetSecondsSinceStart();
    if (session.IsStarted() && statsTime > 0.0 && now > statsTime)
    {
        serverSession.SendServerStats(static_cast<float>((tickCount - statsTickCount) / (now - statsTime)),
                                [this](PlayerId playerId) { return MayShowServerView(playerId); });
    }
    statsTime = now;
    statsTickCount = tickCount;
}

// The players' trucks as the damage here finds them (a client's health is its puppet's).
void CoopMode::WriteRoleStatus()
{
    std::string trucks;
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        const WrappedPlayerVehicle* const puppet = vehiclesManager.FindPuppet(playerId);
        const EngineVehicle* const truck = puppet != nullptr ? puppet->GetEngineVehicle() : nullptr;
        if (truck == nullptr)
        {
            continue;
        }
        trucks += std::format("{}player {} (object {}): health {:.0f} / {:.0f}{}{}{}", trucks.empty() ? "" : "; ",
                              playerId, truck->GetId(), truck->GetHealth().value_or(-1.0f),
                              truck->GetMaxHealth().value_or(-1.0f), truck->IsGodMode() ? ", god mode" : "",
                              truck->IsImmortal() ? ", immortal" : "",
                              truck->GetId() == EngineGame::GetPlayerVehicleStandIn() ? ", the game's player truck" : "");
    }
    if (!trucks.empty())
    {
        Log::Write("trucks: {}", trucks);
    }
}

void CoopMode::SendPrivateNotice(PlayerId playerId, SceneNotice notice)
{
    SceneEvents::PrivateNotice sceneEvent;
    sceneEvent.notice = std::move(notice);
    const bool sent = serverSession.SendSceneEventTo(playerId, sceneEvent);
    Log::Write("private notice {} to player {}{}", sceneEvent.notice.textId, playerId, sent ? "" : " NOT sent");
}

// The player's truck died in this game: in a co-op game the game's own death (the fly-around and
// the death menu) is not shown. The host decides what follows: its own truck is destroyed now; a
// client's when the host says so (it learns from the client's State, which has no health left).
EventResult CoopMode::OnPlayerVehicleDestroyed(const PlayerVehicleDestroyedEvent& event)
{
    if (!session.IsStarted() || !levelPlayed)
    {
        return EventResult::Continue;
    }
    Log::Write("the level's own truck destroyed (by object {}): no player's, no death screen", event.damageSourceObjectId);
    return EventResult::Block;
}

// The level's scripts gave the player another truck: hidden as the level's own (no player's).
void CoopMode::OnVehicleSpawned(const VehicleSpawnedEvent& event)
{
    if (session.IsStarted() && levelTicking && event.objectId == EngineGame::GetOwnPlayerVehicleId())
    {
        HideLevelTruck();
    }
}

// a new save written as the save window's (the level's truck the host-role player's first, as every save of the
// server's), the host-role player told in the chat (a failed one too; none when that player's leave closes the server)
void CoopMode::Autosave(Autosaves::Kind kind, const std::string& description)
{
    MakeLevelTruckTheHosts();
    const bool saved = autosaves.Save(kind, description);
    if (const PlayerId hostId = serverSession.GetHostRolePlayerId(); hostId != NetworkProtocol::UnassignedPlayerId)
    {
        SendPrivateNotice(hostId, {saved ? "ep_mp_ChatAutosaved" : "ep_mp_ChatAutosaveFailed", {}, {}});
    }
}

void CoopMode::RunPendingAutosave(bool closing)
{
    if (!autosaves.IsPending() || !session.IsStarted() || !levelPlayed || levelHeld ||
        (!closing && cinematicsManager.IsPlaying()))
    {
        return;
    }
    const std::optional<Autosaves::Pending> autosave = autosaves.TakePending();
    Autosave(autosave->kind, autosave->description);
}

void CoopMode::TeleportPlayer(PlayerId playerId, const Vector3& place)
{
    NetworkProtocol::AdminCommand command;
    command.action = NetworkProtocol::AdminAction::Teleport;
    command.target = {SharedVehicleReference::Kind::Player, playerId};
    command.position = place;
    AdminCommands::Run(command, session, vehiclesManager, worldVehiclesManager);
    session.SendAdminCommand(command);
}

// an admin's change of a player's truck (AdminTruckChanges)
void CoopMode::EditPlayerTruck(const NetworkProtocol::AdminCommand& command)
{
    adminTruckChanges.Run(command);
}

// the level's own player truck is no player's (the host is no player): hidden as the game's
// Lua SetInvisible does (not drawn, no collisions, no damage), where the level starts or the save
// left it; the first players' trucks come next to it (UserJoinQueue).
void CoopMode::HideLevelTruck()
{
    EngineVehicle* const truck = EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId());
    if (truck == nullptr || !truck->SetHidden(true))
    {
        Log::Write("the level's own truck is not hidden");
        return;
    }
    Log::Write("the level's own truck (object {}) hidden: the host is no player", EngineGame::GetOwnPlayerVehicleId());
}
