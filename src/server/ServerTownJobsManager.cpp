// ServerTownJobsManager.cpp

#include "server/ServerTownJobsManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineClass.h"
#include "objects/EngineDynamicQuests.h"
#include "objects/EngineGame.h"
#include "objects/EngineObject.h"

#include <algorithm>
#include <format>
#include <string>
#include <utility>

namespace
{
    std::string GetObjectName(int objectId)
    {
        const EngineObject* const object = objectId >= 0 ? EngineObject::Find(objectId) : nullptr;
        return object != nullptr ? std::string(object->GetName()) : std::string();
    }
}

void ServerTownJobsManager::StartRole()
{
    scheduler->RunEvery(HuntClockSeconds, [this] { SendHuntClocks(); });
}

void ServerTownJobsManager::ForgetAll()
{
    serverJobs.clear();
    changedJobs.clear();
    removedJobs.clear();
    takingPlayerId = NetworkProtocol::UnassignedPlayerId;
    rewardStories.clear();
    scheduler->Cancel(sendTask);
}

bool ServerTownJobsManager::DecideStatusRole(int questId, [[maybe_unused]] std::int32_t oldStatus, std::int32_t newStatus,
                                             bool before)
{
    // a status that pays (a peace job when taken, any job done) is a story script of the walker that took it:
    // every member gets a copy
    if (before)
    {
        const bool pays =
            newStatus == ToInt(DynamicQuest::Status::Taken) || newStatus == ToInt(DynamicQuest::Status::Done);
        if (pays && rewardsManager != nullptr)
        {
            ServerJob& job = NoteServerJob(questId);
            if (newStatus == ToInt(DynamicQuest::Status::Taken))
            {
                job.takerId = takingPlayerId;  // (none: the level's scripts gave it, the caravan's)
            }
            rewardsManager->BeginStory(job.takerId);
        }
        rewardStories.push_back(pays && rewardsManager != nullptr);
        return true;
    }
    if (!rewardStories.empty())
    {
        if (rewardStories.back())
        {
            rewardsManager->EndStory();
        }
        rewardStories.pop_back();
    }
    ServerJob& job = NoteServerJob(questId);
    job.status = newStatus;
    if (newStatus == ToInt(DynamicQuest::Status::Removed))
    {
        // the object leaves the game now: the clients' copies go
        SceneTownJob removed;
        removed.serverQuestId = questId;
        removed.type = static_cast<std::int8_t>(job.type);
        removed.status = static_cast<std::uint8_t>(newStatus);
        removedJobs.push_back(std::move(removed));
        changedJobs.erase(questId);
        serverJobs.erase(questId);
        ScheduleSend();
        return true;
    }
    changedJobs.insert(questId);
    ScheduleSend();
    return true;
}

bool ServerTownJobsManager::DecideCreateRole(int type, int questId, bool before)
{
    if (!before && questId >= 0)
    {
        ServerJob& job = NoteServerJob(questId);
        job.type = type;
        changedJobs.insert(questId);
        ScheduleSend();
    }
    return true;
}

// what the hunt pays at its end goes to the walker that took it
bool ServerTownJobsManager::DecideFinishRole(int questId, bool before)
{
    if (rewardsManager == nullptr)
    {
        return true;
    }
    if (before)
    {
        rewardsManager->BeginStory(NoteServerJob(questId).takerId);
    }
    else
    {
        rewardsManager->EndStory();
    }
    return true;
}

ServerTownJobsManager::ServerJob& ServerTownJobsManager::NoteServerJob(int questId)
{
    const auto [entry, added] = serverJobs.try_emplace(questId);
    if (added)
    {
        // one made before the session (or a saved game's): its type and status as the game has them
        if (const std::optional<DynamicQuest> quest = EngineDynamicQuests::Find(questId))
        {
            entry->second.type = quest->type;
            entry->second.status = ToInt(quest->status);
        }
    }
    return entry->second;
}

std::optional<SceneTownJob> ServerTownJobsManager::MakeSceneJob(const DynamicQuest& quest, const ServerJob& job) const
{
    if (quest.type < 0 || quest.type > INT8_MAX)
    {
        return std::nullopt;  // not a type CreateDynamicQuest knows: no copy can be made of it
    }
    SceneTownJob sceneJob;
    sceneJob.serverQuestId = quest.id;
    sceneJob.type = static_cast<std::int8_t>(quest.type);
    sceneJob.status = static_cast<std::uint8_t>(quest.status);
    sceneJob.reward = quest.reward;
    sceneJob.hirerName = GetObjectName(quest.hirerId);
    // the game's player truck, in each client's game its own: on the server the level's own truck, or the player's truck
    // that stood in for it as the job was made (the story teller's puppet). A hunt is always about it - the towns make a
    // hunt about the game's player truck - also when that truck is gone: a saved game's hunt names a puppet the save
    // does not have.
    const EngineObject* const questObject = EngineObject::Find(quest.id);
    sceneJob.targetPlayerTruck = (questObject != nullptr && questObject->IsKindOf(EngineClasses::DynamicQuestHunt)) ||
                                 (quest.targetId >= 0 && quest.targetId == EngineGame::GetOwnPlayerVehicleId());
    sceneJob.targetVehicle = !sceneJob.targetPlayerTruck && shareVehicle ? shareVehicle(quest.targetId)
                                                                         : SharedVehicleReference();
    if (!sceneJob.targetPlayerTruck && sceneJob.targetVehicle.kind == SharedVehicleReference::Kind::None)
    {
        sceneJob.targetName = GetObjectName(quest.targetId);
    }
    sceneJob.takerId = job.takerId != NetworkProtocol::UnassignedPlayerId ? static_cast<std::uint8_t>(job.takerId)
                                                                           : std::uint8_t{0xFF};
    sceneJob.huntTime = EngineDynamicQuests::GetHuntTime(quest.id).value_or(-1.0f);
    return sceneJob;
}

std::vector<SceneEvent> ServerTownJobsManager::CollectJobs()
{
    std::vector<SceneTownJob> jobs;
    if (started)
    {
        for (const DynamicQuest& quest : EngineDynamicQuests::GetAll())
        {
            if (quest.status != DynamicQuest::Status::NotTaken && quest.status != DynamicQuest::Status::Taken)
            {
                continue;  // over: nothing to offer or to do
            }
            if (const std::optional<SceneTownJob> sceneJob = MakeSceneJob(quest, NoteServerJob(quest.id)))
            {
                jobs.push_back(*sceneJob);
            }
        }
    }
    return NetworkProtocol::SplitTownJobs(jobs, true);
}

bool ServerTownJobsManager::TakeJobFor(PlayerId playerId, std::int32_t serverQuestId)
{
    const std::optional<DynamicQuest> quest = EngineDynamicQuests::Find(serverQuestId);
    const bool walker = storyManager->FindStory(playerId) != nullptr;
    bool allowed = quest && quest->status == DynamicQuest::Status::NotTaken && walker;
    if (allowed)
    {
        takingPlayerId = playerId;
        allowed = EngineDynamicQuests::SetStatus(serverQuestId, DynamicQuest::Status::Taken);
        takingPlayerId = NetworkProtocol::UnassignedPlayerId;
    }
    Log::Write("town jobs: player {} {} job {}{}", playerId, allowed ? "took" : "may not take", serverQuestId,
               allowed  ? std::string()
               : !quest ? std::string(" (no such job)")
               : !walker ? std::string(" (no story walker)")
               : quest->status != DynamicQuest::Status::NotTaken ? std::string(" (taken already)")
                                                                 : std::string(" (the game did not take it)"));
    return allowed;
}

void ServerTownJobsManager::ForgetPlayer(PlayerId playerId)
{
    for (auto& [questId, job] : serverJobs)
    {
        if (job.takerId == playerId)
        {
            job.takerId = NetworkProtocol::UnassignedPlayerId;
            changedJobs.insert(questId);  // the clients' copies name no taker either
            Log::Write("town jobs: job {}'s taker, player {}, left: the job is the caravan's", questId, playerId);
        }
    }
    if (!changedJobs.empty())
    {
        ScheduleSend();  // (its trucks no longer count: SendJobs counts the caravan's)
    }
}

void ServerTownJobsManager::ScheduleSend()
{
    if (!scheduler->IsScheduled(sendTask))
    {
        sendTask = scheduler->RunNextFrame([this] { SendJobs(); });
    }
}

// A game stands while its window is deactivated, and with it a copy's clock, which only its window reads.
void ServerTownJobsManager::SendHuntClocks()
{
    if (!session.IsStarted())
    {
        return;
    }
    for (const auto& [questId, job] : serverJobs)
    {
        if (job.status == ToInt(DynamicQuest::Status::Taken) && EngineDynamicQuests::GetHuntTime(questId))
        {
            changedJobs.insert(questId);
            ScheduleSend();
        }
    }
}

void ServerTownJobsManager::SendJobs()
{
    std::vector<SceneTownJob> jobs = std::exchange(removedJobs, {});
    for (const int questId : std::exchange(changedJobs, {}))
    {
        const auto job = serverJobs.find(questId);
        const std::optional<DynamicQuest> quest = EngineDynamicQuests::Find(questId);
        if (job == serverJobs.end() || !quest)
        {
            continue;
        }
        if (const std::optional<SceneTownJob> sceneJob = MakeSceneJob(*quest, job->second))
        {
            jobs.push_back(*sceneJob);
        }
        else
        {
            Log::Write("town jobs: job {} ({}) has no known type: the clients get no copy", questId, quest->className);
        }
    }
    if (!session.IsStarted())
    {
        return;
    }
    for (const SceneEvent& part : NetworkProtocol::SplitTownJobs(jobs, false))
    {
        serverSession.SendSceneEvent(part);
    }
    UpdateServerVehicles();
}

// The taken jobs count the trucks of the walker that took them (the mod's own state: its members,
// their puppets, the own truck it read).
void ServerTownJobsManager::UpdateServerVehicles()
{
    if (!walkerVehicles)
    {
        return;
    }
    for (auto& [questId, job] : serverJobs)
    {
        std::vector<std::int32_t> vehicles;
        if (job.status == ToInt(DynamicQuest::Status::Taken))
        {
            const StoryWalker* const walker =
                job.takerId != NetworkProtocol::UnassignedPlayerId ? storyManager->FindStory(job.takerId)
                : storyManager->GetCaravans().empty()              ? nullptr
                                                                   : storyManager->GetCaravans().front().get();
            if (walker != nullptr)
            {
                vehicles = walkerVehicles(*walker);
            }
        }
        if (vehicles == job.vehicles)
        {
            continue;
        }
        if (EngineDynamicQuests::SetVehicles(questId, vehicles))
        {
            Log::Write("town jobs: job {} counts {} truck(s) of its walker", questId, vehicles.size());
        }
        job.vehicles = std::move(vehicles);  // (not again when it cannot)
    }
}
