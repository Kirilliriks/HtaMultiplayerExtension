// ClientTownJobsManager.cpp

#include "client/ClientTownJobsManager.h"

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
    // The object of this name in this game; -1: none.
    int FindObjectId(const std::string& objectName)
    {
        int objectId = -1;
        if (objectName.empty())
        {
            return -1;
        }
        const LuaGameObject object = LuaGame::GetObjectByName(objectName);
        return object.IsValid() && object.GetId(objectId) ? objectId : -1;
    }
}

void ClientTownJobsManager::ForgetAll()
{
    applying = false;
    for (const auto& [hostId, localId] : localByServer)
    {
        EngineDynamicQuests::SetLogicDisabled(localId, false);
        EngineDynamicQuests::SetConvoyTeamKept(localId, false);
    }
    localByServer.clear();
    pending.clear();
    allServerIds.clear();
    loggedBlocked.clear();
    scheduler->Cancel(retryTask);
}

bool ClientTownJobsManager::DecideStatusRole(int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before)
{
    if (applying || !before)
    {
        return true;
    }
    if (oldStatus == ToInt(DynamicQuest::Status::NotTaken) && newStatus == ToInt(DynamicQuest::Status::Taken))
    {
        Log::Write("town jobs: job {} is taken by the host's game (its talk), not here", questId);
        return false;
    }
    if (loggedBlocked.insert(questId).second)
    {
        Log::Write("town jobs: job {}'s own change {} -> {} blocked (the host's game decides it)", questId, oldStatus,
                   newStatus);
    }
    return false;
}

bool ClientTownJobsManager::DecideCreateRole([[maybe_unused]] int type, [[maybe_unused]] int questId, bool before)
{
    if (applying)
    {
        return true;
    }
    if (before && loggedBlocked.insert(-1).second)
    {
        Log::Write("town jobs: the towns here make no jobs of their own (the host's come)");
    }
    return false;
}

bool ClientTownJobsManager::DecideFinishRole(int questId, bool before)
{
    if (applying || !before)
    {
        return true;
    }
    if (loggedBlocked.insert(questId).second)
    {
        Log::Write("town jobs: hunt {}'s own end blocked (the host's game decides it)", questId);
    }
    return false;
}

int ClientTownJobsManager::FindLocalJob(std::int32_t serverQuestId) const
{
    const auto local = localByServer.find(serverQuestId);
    return local != localByServer.end() ? local->second : -1;
}

void ClientTownJobsManager::RetryPending()
{
    const double now = scheduler->Now();
    for (auto entry = pending.begin(); entry != pending.end();)
    {
        if (ApplyJob(entry->second.job))
        {
            entry = pending.erase(entry);
        }
        else if (now - entry->second.receivedTime > PendingTimeoutSeconds)
        {
            const SceneTownJob& job = entry->second.job;
            Log::Write("town jobs: the host's job {} given up (type {}: its town '{}' or its target {} is not here)",
                       job.serverQuestId, job.type, job.hirerName,
                       job.targetPlayerTruck ? std::string("(its own truck)")
                       : job.targetVehicle.kind != SharedVehicleReference::Kind::None
                           ? std::format("vehicle ({} {})", static_cast<int>(job.targetVehicle.kind), job.targetVehicle.id)
                           : std::format("'{}'", job.targetName));
            entry = pending.erase(entry);
        }
        else
        {
            ++entry;
        }
    }
    if (pending.empty())
    {
        scheduler->Cancel(retryTask);
    }
}

void ClientTownJobsManager::Apply(const SceneEvents::TownJobs& sceneEvent)
{
    if (!started)
    {
        return;
    }
    for (const SceneTownJob& job : sceneEvent.townJobs)
    {
        if (sceneEvent.townJobsAll)
        {
            allServerIds.insert(job.serverQuestId);
        }
        if (ApplyJob(job))
        {
            pending.erase(job.serverQuestId);
        }
        else
        {
            pending.insert_or_assign(job.serverQuestId, Pending{job, scheduler->Now()});
            if (!scheduler->IsScheduled(retryTask))
            {
                retryTask = scheduler->RunEvery(PendingRetrySeconds, [this] { RetryPending(); });
            }
        }
    }
    if (sceneEvent.townJobsAll && sceneEvent.townJobsComplete)
    {
        RemoveJobsNotIn(std::exchange(allServerIds, {}));
    }
}

bool ClientTownJobsManager::ApplyJob(const SceneTownJob& job)
{
    const auto local = localByServer.find(job.serverQuestId);
    if (job.status == ToInt(DynamicQuest::Status::Removed))
    {
        if (local != localByServer.end())
        {
            // A taken convoy the host removed has failed: its truck was lost or left behind. The game's message
            // for it is posted by the kind's own code, which runs only in the host's game. Another kind
            // removed while taken (its target gone) has no message in the game either.
            const EngineObject* const object = EngineObject::Find(local->second);
            const std::optional<DynamicQuest> quest = EngineDynamicQuests::Find(local->second);
            if (object != nullptr && object->IsKindOf(EngineClasses::DynamicQuestConvoy) && quest &&
                quest->status == DynamicQuest::Status::Taken)
            {
                EngineGame::AddFadingMessageById("fm_convoy_failed", {});
            }
            EngineDynamicQuests::SetConvoyTeamKept(local->second, false);
            SetLocalStatus(local->second, job.status);
            localByServer.erase(local);
        }
        return true;
    }
    int localId = local != localByServer.end() ? local->second : -1;
    if (localId < 0)
    {
        const int hirerId = FindObjectId(job.hirerName);
        int targetId = -1;
        if (job.targetPlayerTruck)
        {
            targetId = findVehicle ? findVehicle({SharedVehicleReference::Kind::Player, session.GetLocalPlayerId()}) : -1;
            if (targetId < 0)
            {
                return false;  // its own truck is not here yet
            }
        }
        else if (job.targetVehicle.kind != SharedVehicleReference::Kind::None)
        {
            targetId = findVehicle ? findVehicle(job.targetVehicle) : -1;
            if (targetId < 0)
            {
                return false;  // its vehicle is not here yet
            }
        }
        else if (!job.targetName.empty() && (targetId = FindObjectId(job.targetName)) < 0)
        {
            return false;
        }
        if (hirerId < 0)
        {
            return false;
        }
        applying = true;
        localId = EngineDynamicQuests::Create(job.type, targetId, hirerId, job.reward);
        applying = false;
        if (localId < 0)
        {
            Log::Write("town jobs: the host's job {} (type {}, '{}') could not be made here", job.serverQuestId, job.type,
                       job.hirerName);
            return true;
        }
        localByServer[job.serverQuestId] = localId;
        if (!EngineDynamicQuests::SetLogicDisabled(localId, true))
        {
            Log::Write("town jobs: job {} here could not be made a copy", localId);
        }
        Log::Write("town jobs: the host's job {} is job {} here (type {}, from '{}')", job.serverQuestId, localId,
                   job.type, job.hirerName);
    }
    const std::optional<DynamicQuest> quest = EngineDynamicQuests::Find(localId);
    if (!quest)
    {
        localByServer.erase(job.serverQuestId);
        return true;
    }
    // a taken job the host failed: the hirer turned enemy, the only failure the game has; its message comes with it
    bool failed = false;
    if (job.status == ToInt(DynamicQuest::Status::Failed) && quest->status == DynamicQuest::Status::Taken)
    {
        applying = true;
        failed = EngineDynamicQuests::Fail(localId);
        applying = false;
    }
    if (!failed && ToInt(quest->status) != job.status && !SetLocalStatus(localId, job.status))
    {
        Log::Write("town jobs: job {} here cannot have the host's status {} (it has {})", localId, job.status,
                   ToInt(quest->status));
    }
    // A taken convoy's team has no truck until the host's comes; it goes by the game's rule once the job has ended.
    EngineDynamicQuests::SetConvoyTeamKept(localId, job.status == ToInt(DynamicQuest::Status::Taken));
    // a hunt's clock is the host's: a copy made or taken later (a joining player, a loaded save's
    // hunt) would start it anew; it runs on here from the host's time (the end is the host's)
    if (job.huntTime >= 0.0f && job.status == ToInt(DynamicQuest::Status::Taken))
    {
        EngineDynamicQuests::SetHuntTime(localId, job.huntTime);
    }
    return true;
}

// The host's status for a copy: what it would pay here does not count (RewardsManager: the
// host's reward comes instead).
bool ClientTownJobsManager::SetLocalStatus(int localId, std::int32_t status)
{
    if (rewardsManager != nullptr)
    {
        rewardsManager->BeginStory(session.GetLocalPlayerId());
    }
    applying = true;
    const bool changed = EngineDynamicQuests::SetStatus(localId, static_cast<DynamicQuest::Status>(status));
    applying = false;
    if (rewardsManager != nullptr)
    {
        rewardsManager->EndStory();
    }
    return changed;
}

// The host's jobs came complete: copies of jobs it has no more go, and so do the ones this game
// made before (its level's, its own towns' before the session).
void ClientTownJobsManager::RemoveJobsNotIn(const std::set<std::int32_t>& serverIds)
{
    std::set<int> kept;
    for (auto entry = localByServer.begin(); entry != localByServer.end();)
    {
        if (serverIds.contains(entry->first))
        {
            kept.insert(entry->second);
            ++entry;
        }
        else
        {
            SetLocalStatus(entry->second, ToInt(DynamicQuest::Status::Removed));
            entry = localByServer.erase(entry);
        }
    }
    std::erase_if(pending, [&serverIds](const auto& entry) { return !serverIds.contains(entry.first); });
    unsigned removed = 0;
    for (const DynamicQuest& quest : EngineDynamicQuests::GetAll())
    {
        if (!kept.contains(quest.id) &&
            (quest.status == DynamicQuest::Status::NotTaken || quest.status == DynamicQuest::Status::Taken) &&
            SetLocalStatus(quest.id, ToInt(DynamicQuest::Status::Removed)))
        {
            ++removed;
        }
    }
    Log::Write("town jobs: {} of the host's jobs here{}", kept.size(),
               removed > 0 ? ", " + std::to_string(removed) + " own removed" : std::string());
}
