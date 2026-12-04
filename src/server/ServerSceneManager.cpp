// ServerSceneManager.cpp

#include "server/ServerSceneManager.h"

#include "multiplayer/SceneObjects.h"
#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"

#include <format>
#include <string_view>
#include <utility>

// what a breakable object's change makes move is debris too: its game's follow (the clients' are copies of them)
void ServerSceneManager::StartRole()
{
    serverWorldObjects.SetBrokenFunction([this](const std::string& objectName, const BreakablePieces& pieces)
                                         { serverDebris.AddBreakable(objectName, pieces); });
}

void ServerSceneManager::SendStoryChanges()
{
    if (!started)
    {
        return;
    }
    UpdateServer();
    // after the scripts that ran (a script's changes follow its run)
    quests.Update();
    story.Update();
    relations.Update();
}

void ServerSceneManager::UpdateServer()
{
    SceneListener::SetRecording(session.IsConnected());
    // A trigger that runs every frame would send an event every frame: one per tick is enough
    // unless the script created vehicles.
    std::set<std::string> sentThisTick;
    SceneListener::Events events = SceneListener::TakeEvents();
    for (const SceneListener::Events::ObservedFire& fire : events.personalObserved)
    {
        if (personalObservedHandler)
        {
            personalObservedHandler(fire);
        }
    }
    for (const std::string& triggerName : events.levelActivations)
    {
        if (levelActivationHandler)
        {
            levelActivationHandler(triggerName);
        }
    }
    for (const auto& [triggerName, eventId] : events.personalFired)
    {
        if (loggedTriggers.insert(triggerName).second)
        {
            Log::Write("scene: '{}' fired here: personal, it runs only for a player whose game fires it", triggerName);
        }
    }
    for (ScriptRun& run : events.runs)
    {
        if (run.personalPlayer >= 0)
        {
            serverTowns.EndPersonalScript(static_cast<PlayerId>(run.personalPlayer), run.movedPlayerTruck);
            if (personalRunHandler)
            {
                personalRunHandler(run);
            }
        }
        if (!run.ran || (run.createdVehicles.empty() && run.messageBoxAnswers.empty() && run.personalPlayer < 0 &&
                         !sentThisTick.insert(run.triggerName).second))
        {
            continue;
        }
        SceneEvents::Script sceneEvent;
        sceneEvent.triggerName = run.triggerName;
        for (const WorldVehiclesListener::ScriptVehicle& vehicle : run.createdVehicles)
        {
            sceneEvent.vehicles.push_back(vehicle.objectName);
        }
        sceneEvent.messageBoxAnswers = std::move(run.messageBoxAnswers);
        if (sceneEvent.vehicles.size() > NetworkProtocol::MaximumSceneVehicles)
        {
            Log::Write("scene: '{}' created {} vehicles; only the first {} can be created by the clients' script",
                       run.triggerName, sceneEvent.vehicles.size(), NetworkProtocol::MaximumSceneVehicles);
        }
        if (run.personalPlayer >= 0)
        {
            // one player's own: its money as the script left it, the script in its game alone
            const auto playerId = static_cast<PlayerId>(run.personalPlayer);
            if (run.personalMoney >= 0)
            {
                serverSession.SetPlayerMoney(playerId, run.personalMoney);
            }
            sceneEvent.personalRun = true;
            const bool sent = serverSession.SendSceneEventTo(playerId, sceneEvent);
            sentCount += sent ? 1 : 0;
            Log::Write("scene: '{}' ran for player {} alone{} (its money {})", run.triggerName, playerId,
                       sent ? ", sent to it" : ", which does not play any more", run.personalMoney);
            continue;
        }
        serverSession.SendSceneEvent(sceneEvent);
        ++sentCount;
        if (loggedTriggers.insert(run.triggerName).second || !run.createdVehicles.empty() ||
            !sceneEvent.messageBoxAnswers.empty())
        {
            Log::Write("scene: '{}' ran, sent to the clients{}{}", run.triggerName, DescribeVehicles(run.createdVehicles),
                       sceneEvent.messageBoxAnswers.empty()
                           ? std::string()
                           : std::format(" ({} message box answer(s))", sceneEvent.messageBoxAnswers.size()));
        }
    }
}
