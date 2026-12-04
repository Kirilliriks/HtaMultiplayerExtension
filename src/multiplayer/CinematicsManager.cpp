// CinematicsManager.cpp

#include "multiplayer/CinematicsManager.h"

#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <utility>

bool CinematicsManager::Start(StoryManager& newStoryManager, VotingManager& newVotingManager,
                              EngineProtocolScheduler& newScheduler)
{
    storyManager = &newStoryManager;
    votingManager = &newVotingManager;
    scheduler = &newScheduler;
    // the skip key agrees in the skip vote: the popup names it on Agree
    votingManager->SetAgreeKeyName(SkipVoteTextId, "Esc");
    StartRole();
    if (!RegisterListener<&CinematicsManager::OnCinematic>())
    {
        Log::Write("cinematic: the cinematic event is not available: every game skips its cutscenes alone");
        return false;
    }
    return true;
}

void CinematicsManager::ForgetAll()
{
    SetHiddenTrucks({});
    playing = false;
    personalCutscene = false;
    personalCutscenes = 0;
    ReleaseEnd();
}

// A cutscene (not a town's drive) from its start to its end or skip: a sequence of camera paths,
// between which the cinematic's own "playing" field reads 0 for a moment ([cinematic] playing:
// while a camera path plays), so it is what the co-op waits for. Noted alone or with players
// connected (one may join while it plays).
void CinematicsManager::NoteCutscene(EngineProtocolCinematicStage stage)
{
    if (stage == EngineProtocolCinematicStage_Started && !playing)
    {
        playing = true;
        OnCutsceneStarted();
    }
    else if (stage == EngineProtocolCinematicStage_Skipped || stage == EngineProtocolCinematicStage_Ended)
    {
        playing = false;
        OnCutsceneEnded();
    }
}

bool CinematicsManager::IsShared(const CinematicEvent& event) const
{
    return event.townCinematic == 0 && session.IsStarted() && session.IsConnected();
}

EventResult CinematicsManager::OnCinematic(const CinematicEvent& event)
{
    if (event.townCinematic == 0 && event.stage == EngineProtocolCinematicStage_Started && !playing &&
        !personalCutscene && SceneListener::IsPersonalScriptRunning())
    {
        personalCutscene = true;
        ++personalCutscenes;
        Log::Write("cinematic: a personal trigger's cutscene ({}): this game's own", personalCutscenes);
    }
    if (personalCutscene)
    {
        if (event.stage == EngineProtocolCinematicStage_Skipped || event.stage == EngineProtocolCinematicStage_Ended)
        {
            personalCutscene = false;
            OnPersonalCutsceneEnded(personalCutscenes, event.stage == EngineProtocolCinematicStage_Skipped);
        }
        return EventResult::Continue;
    }
    if (event.townCinematic == 0)
    {
        NoteCutscene(event.stage);
        if (event.stage == EngineProtocolCinematicStage_Skipped || event.stage == EngineProtocolCinematicStage_Ended)
        {
            ReleaseEnd();
        }
    }
    if (!IsShared(event))
    {
        return EventResult::Continue;
    }
    if (event.stage == EngineProtocolCinematicStage_EndHeld)
    {
        OnCopyEnded();
        return EventResult::Continue;
    }
    return OnSharedCinematic(event.stage);
}

void CinematicsManager::LimitEndHold()
{
    scheduler->Cancel(endHoldTimeout);
    endHoldTimeout = scheduler->RunAfter(EndHoldSeconds, [this] {
        Log::Write("cinematic: no word from the host for {} s: this game's copy ends alone", EndHoldSeconds);
        ReleaseEnd();
    });
}

void CinematicsManager::ReleaseEnd()
{
    EngineGame::SetCinematicEndHeld(false);
    if (scheduler != nullptr)
    {
        scheduler->Cancel(endHoldTimeout);
    }
}

void CinematicsManager::OnTruckAdded()
{
    if (!hiddenPlayerIds.empty())
    {
        SetHiddenTrucks(std::vector<PlayerId>(hiddenPlayerIds));
    }
}

void CinematicsManager::SetHiddenTrucks(const std::vector<PlayerId>& playerIds)
{
    hiddenPlayerIds = playerIds;
    std::vector<int> truckIds;
    for (const PlayerId playerId : playerIds)
    {
        const int truckId = findPlayerTruck ? findPlayerTruck(playerId) : -1;
        if (truckId >= 0)
        {
            truckIds.push_back(truckId);
        }
    }
    for (const int truckId : hiddenTruckIds)
    {
        if (std::ranges::find(truckIds, truckId) == truckIds.end() && !(keepHidden && keepHidden(truckId)))
        {
            if (EngineVehicle* const truck = EngineVehicle::Find(truckId))
            {
                truck->SetHidden(false);
                if (!(keepGhost && keepGhost(truckId)))
                {
                    truck->SetGhost(false);
                }
            }
        }
    }
    for (const int truckId : truckIds)
    {
        // a ghost too: a vehicle the cutscene puts where it stands passes through it (a hidden
        // puppet still gets its velocity set every tick)
        EngineVehicle* const truck = EngineVehicle::Find(truckId);
        if (truck == nullptr || !truck->SetHidden(true) || !truck->SetGhost(true))
        {
            Log::Write("cinematic: truck {} not hidden", truckId);
        }
    }
    hiddenTruckIds = std::move(truckIds);
}
