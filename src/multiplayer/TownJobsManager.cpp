// TownJobsManager.cpp

#include "multiplayer/TownJobsManager.h"

#include "logging/Log.h"

bool TownJobsManager::Start(const StoryManager& newStoryManager, RewardsManager& newRewardsManager,
                            EngineProtocolScheduler& newScheduler)
{
    storyManager = &newStoryManager;
    rewardsManager = &newRewardsManager;
    scheduler = &newScheduler;
    listener.SetStatusDecision([this](int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before)
                               { return !session.IsStarted() || DecideStatusRole(questId, oldStatus, newStatus, before); });
    listener.SetCreateDecision([this](int type, int, int, int questId, bool before)
                               { return !session.IsStarted() || DecideCreateRole(type, questId, before); });
    listener.SetFinishDecision([this](int questId, bool before)
                               { return !session.IsStarted() || DecideFinishRole(questId, before); });
    StartRole();
    started = listener.Start();
    if (!started)
    {
        Log::Write("town jobs: the job events are not available: every game has its own jobs");
    }
    return started;
}

void TownJobsManager::SetVehicles(ShareVehicleFunction share, FindVehicleFunction find,
                                  WalkerVehiclesFunction newWalkerVehicles)
{
    shareVehicle = std::move(share);
    findVehicle = std::move(find);
    walkerVehicles = std::move(newWalkerVehicles);
}
