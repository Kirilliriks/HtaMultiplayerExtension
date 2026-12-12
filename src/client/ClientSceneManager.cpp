// ClientSceneManager.cpp

#include "client/ClientSceneManager.h"

#include "multiplayer/SceneObjects.h"
#include "network/Overloaded.h"
#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineTrigger.h"

#include <format>
#include <string_view>
#include <utility>

namespace
{
    // a requested script that did not run by then is given up (its trigger is never updated)
    constexpr double AwaitedRunTimeoutSeconds = 3.0;
    // an own personal trigger fired again is asked of the host again after this long without its run (a trigger
    // of a timer fires every update until it runs)
    constexpr double PersonalAskSeconds = 5.0;

    // After the host's scripts before it: its scripts may have changed the story, and a cutscene's
    // news follows the script that started it.
    bool WaitsForScripts(const SceneEvent& sceneEvent)
    {
        return std::visit([](const auto& event)
                          {
                              using Event = std::decay_t<decltype(event)>;
                              return std::is_same_v<Event, SceneEvents::Quests> || std::is_same_v<Event, SceneEvents::PresentQuests> ||
                                     std::is_same_v<Event, SceneEvents::ShareQuests> || std::is_same_v<Event, SceneEvents::QuestItems> ||
                                     std::is_same_v<Event, SceneEvents::SpokenCounts> || std::is_same_v<Event, SceneEvents::StoryVariables> ||
                                     std::is_same_v<Event, SceneEvents::StoryRecords> || std::is_same_v<Event, SceneEvents::Journal> ||
                                     std::is_same_v<Event, SceneEvents::Relations> ||
                                     std::is_same_v<Event, SceneEvents::DialogLine> || std::is_same_v<Event, SceneEvents::TownJobs> ||
                                     std::is_same_v<Event, SceneEvents::CinematicSkipped> || std::is_same_v<Event, SceneEvents::CinematicTrucks> ||
                                     std::is_same_v<Event, SceneEvents::PlayerControls>;
                          }, sceneEvent);
    }

    // a trigger's script whose earlier run here has not started yet holds up what follows it
    const std::string* GetTriggerName(const SceneEvent& sceneEvent)
    {
        const auto* const script = std::get_if<SceneEvents::Script>(&sceneEvent);
        return script != nullptr ? &script->triggerName : nullptr;
    }

}

// what the server's breakable object's change made move here is kept for the server's debris (its copies of the
// server's pieces)
void ClientSceneManager::StartRole()
{
    clientDebris.SetOwnPiecesFunction([this](const std::string& objectName) { return clientWorldObjects.TakeOwnPieces(objectName); });
    if (!clientDebris.StartDeathWatch())
    {
        Log::Write("debris: no VehicleHealthLostEvent, a destroyed copy's chassis is not lost as on the host");
    }
}

void ClientSceneManager::ForgetAll()
{
    serverEvents.clear();
    serverObjects.clear();
    awaitedRuns.clear();
    askedPersonalRuns.clear();
    SceneManager::ForgetAll();
}

void ClientSceneManager::UpdateRole(double now)
{
    UpdateClient(now);
    quests.Update();
    story.Update();
    relations.Update();
}

void ClientSceneManager::StartServerLevel()
{
    if (!started)
    {
        return;
    }
    SceneListener::SetRecording(false);
    SceneListener::SetBlocking(true);
    Log::Write("scene: the host's level: its own scripts wait for the host's");
}

std::set<std::string> ClientSceneManager::GetAwaitedVehicleNames() const
{
    std::set<std::string> names;
    for (const auto& [triggerName, awaited] : awaitedRuns)
    {
        names.insert(awaited.vehicleNames.begin(), awaited.vehicleNames.end());
    }
    return names;
}

void ClientSceneManager::UpdateClient(double now)
{
    // while connected, the scene scripts are the host's (blocking starts with the host's level,
    // StartServerLevel, and ends with the level: the main menu's triggers run)
    SceneListener::SetRecording(false);
    SceneListener::SetBlocking(session.IsConnected());

    SceneListener::Events events = SceneListener::TakeEvents();
    for (const auto& [triggerName, count] : events.blocked)
    {
        blockedCount += count;
        if (loggedTriggers.insert(triggerName).second)
        {
            Log::Write("scene: '{}' fired here; its script runs only when the host's does", triggerName);
        }
    }
    for (const auto& [triggerName, eventId] : events.personalFired)
    {
        // this player's own: the host runs it for this player and sends it back (RunServerScript); a time period's
        // the host times itself, a location's it sees itself by this player's truck there, a cutscene's end or skip
        // comes as the cutscene's end (ServerPersonalTriggers)
        if (eventId == EngineTrigger::TimePeriodEvent || eventId == EngineTrigger::FramesPassedEvent ||
            eventId == EngineTrigger::EndCinematicEvent || eventId == EngineTrigger::SkipCinematicEvent ||
            eventId == EngineTrigger::ObjectEntersLocationEvent || eventId == EngineTrigger::ObjectLeavesLocationEvent ||
            eventId == EngineTrigger::ObjectInLocationEvent)
        {
            continue;
        }
        const auto asked = askedPersonalRuns.find(triggerName);
        if (asked != askedPersonalRuns.end() && now - asked->second < PersonalAskSeconds)
        {
            continue;
        }
        if (clientSession.RequestPersonalTrigger(triggerName, eventId))
        {
            askedPersonalRuns[triggerName] = now;
            Log::Write("scene: '{}' fired here, this player's own: the host runs it for this player", triggerName);
        }
    }
    for (const ScriptRun& run : events.runs)
    {
        awaitedRuns.erase(run.triggerName);
        if (run.ran)
        {
            ++runCount;
            Log::Write("scene: '{}' ran as on the host{}{}", run.triggerName, DescribeVehicles(run.createdVehicles),
                       DescribeVehicles(run.reusedVehicles, "got this game's copy of"));
        }
        else
        {
            Log::Write("scene: '{}' ran on the host but has no script here", run.triggerName);
        }
    }

    for (auto awaited = awaitedRuns.begin(); awaited != awaitedRuns.end();)
    {
        if (now - awaited->second.requestTime > AwaitedRunTimeoutSeconds)
        {
            Log::Write("scene: '{}' did not run here within {:.0f} s; given up", awaited->first, AwaitedRunTimeoutSeconds);
            awaited = awaitedRuns.erase(awaited);
        }
        else
        {
            ++awaited;
        }
    }

    for (SceneEvent& sceneEvent : clientSession.TakeSceneEvents())
    {
        serverEvents.push_back(std::move(sceneEvent));
    }
    RunServerEvents(now);
}

// In the host's order; a trigger asked to run again before it ran the last time waits (with
// everything after it) for the next tick, so it runs as many times as on the host. The host's
// story waits for the host's scripts before it to run here (they may change it the same way).
void ClientSceneManager::RunServerEvents(double now)
{
    while (!serverEvents.empty())
    {
        const std::string* const triggerName = GetTriggerName(serverEvents.front());
        if (triggerName != nullptr && awaitedRuns.contains(*triggerName))
        {
            break;
        }
        if (WaitsForScripts(serverEvents.front()) && !awaitedRuns.empty())
        {
            break;  // after the host's scripts before it ran here (a cutscene's: the one that started it)
        }
        if (std::holds_alternative<SceneEvents::Script>(serverEvents.front()) && clientTowns.IsDriveSkipEnding())
        {
            break;  // a shared cutscene the script starts would end with this truck's skipped drive cutscene
        }
        const SceneEvent sceneEvent = std::move(serverEvents.front());
        serverEvents.pop_front();
        const auto call = [](const auto& handler, const auto&... values)
        {
            if (handler)
            {
                handler(values...);
            }
        };
        std::visit(Overloaded{
            [this, now](const SceneEvents::Script& event) { RunServerScript(event, now); },
            [this](const SceneEvents::Objects& event)
            {
                serverObjects.insert(serverObjects.end(), event.objects.begin(), event.objects.end());
                if (event.objectsComplete)
                {
                    SceneObjects::Mirror(serverObjects);
                    serverObjects.clear();
                }
            },
            [this](const SceneEvents::Breakables& event) { clientWorldObjects.Apply(event); },
            [this](const SceneEvents::PresentBreakables& event) { clientWorldObjects.Apply(event); },
            [this, &sceneEvent](const SceneEvents::Chests&) { clientChests.Apply(sceneEvent); },
            [this, &sceneEvent](const SceneEvents::PresentChests&) { clientChests.Apply(sceneEvent); },
            [this](const SceneEvents::Debris& event) { clientDebris.Apply(event); },
            [this](const SceneEvents::VehicleDamages& event) { clientPartDamage.Apply(event); },
            [this](const SceneEvents::VehicleHits& event) { clientPartDamage.Apply(event); },
            [this](const SceneEvents::TownGates& event) { clientTowns.Apply(event); },
            [this](const SceneEvents::TownLeaveQuestions& event) { clientTowns.Apply(event); },
            [this](const SceneEvents::TownEject& event) { clientTowns.Apply(event); },
            [this](const SceneEvents::TownQueue& event) { clientTowns.ApplyWaits(event); },
            [this](const SceneEvents::TownTurn& event) { clientTowns.ApplyWaits(event); },
            [this](const SceneEvents::TownSkip& event) { clientTowns.ApplyWaits(event); },
            [this](const SceneEvents::TownArticles& event) { clientShops.Apply(event); },
            [this](const SceneEvents::TownStorages& event) { clientStorages.Apply(event); },
            [this, &call](const SceneEvents::CinematicSkipped&) { call(cinematicSkipHandler); },
            [this, &call](const SceneEvents::CinematicTrucks& event) { call(cinematicTrucksHandler, event.hiddenTrucks); },
            [this, &call](const SceneEvents::TownGhosts& event) { call(townGhostsHandler, event.hiddenTrucks); },
            [this, &call](const SceneEvents::TownTrucks& event) { call(townTrucksHandler, event.hiddenTrucks); },
            [this, &call](const SceneEvents::TownPlayers& event) { call(townPlayersHandler, event.townWaits); },
            [this, &call](const SceneEvents::StaticAutoGuns& event) { call(staticAutoGunsHandler, event.staticAutoGuns); },
            [this, &call](const SceneEvents::BossObjects& event) { call(bossObjectsHandler, event); },
            [this, &call](const SceneEvents::BossDamages& event) { call(bossDamagesHandler, event); },
            [this, &call](const SceneEvents::BossActions& event) { call(bossActionsHandler, event); },
            [this, &call](const SceneEvents::BossProgress& event) { call(bossProgressHandler, event); },
            [this, &call](const SceneEvents::BossArmHold& event) { call(bossArmHoldHandler, event); },
            [this, &call](const SceneEvents::PlayerControls& event) { call(playerControlsHandler, event.playersWithoutControl); },
            [this, &call](const SceneEvents::ChatNotice& event) { call(chatNoticeHandler, event.notice); },
            [this, &call](const SceneEvents::PrivateNotice& event) { call(privateNoticeHandler, event.notice); },
            [this, &call](const SceneEvents::SpawnWaits& event) { call(spawnWaitsHandler, event.playersWithoutControl); },
            [this](const SceneEvents::Quests& event) { clientQuests.Apply(event.quests, true, false); },
            [this](const SceneEvents::PresentQuests& event) { clientQuests.Apply(event.quests, false, false); },
            [this](const SceneEvents::ShareQuests& event) { clientQuests.Apply(event.quests, false, true); },
            [this](const SceneEvents::Relations& event) { clientRelations.Apply(event); },
            [this, &call](const SceneEvents::DialogLine& event) { call(dialogLineHandler, event.dialogLine); },
            [this, &call, now](const SceneEvents::TownJobs& event) { call(townJobsHandler, event, now); },
            [this](const SceneEvents::QuestItems& event) { clientStory.Apply(event); },
            [this](const SceneEvents::SpokenCounts& event) { clientStory.Apply(event); },
            [this](const SceneEvents::StoryVariables& event) { clientStory.Apply(event); },
            [this](const SceneEvents::StoryRecords& event) { clientStory.Apply(event); },
            [this](const SceneEvents::Journal& event) { clientStory.Apply(event); },
        }, sceneEvent);
    }
}

void ClientSceneManager::RunServerScript(const SceneEvents::Script& sceneEvent, double now)
{
    const LuaGameObject trigger = LuaGame::GetObjectByName(sceneEvent.triggerName);
    int triggerObjectId = -1;
    AwaitedRun awaited{sceneEvent.vehicles, now};
    if (!trigger.IsValid() || !trigger.GetId(triggerObjectId) ||
        !SceneListener::Run(triggerObjectId, sceneEvent.vehicles, sceneEvent.messageBoxAnswers, sceneEvent.personalRun))
    {
        Log::Write("scene: the host ran '{}', which is not a trigger here (another level?)", sceneEvent.triggerName);
        return;
    }
    awaitedRuns.emplace(sceneEvent.triggerName, std::move(awaited));
    if (sceneEvent.personalRun)
    {
        askedPersonalRuns.erase(sceneEvent.triggerName);
    }
}
