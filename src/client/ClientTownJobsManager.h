// ClientTownJobsManager.h
//
// A client's town jobs (TownJobsManager): while its session runs its towns make none of their own
// (DynamicQuestCreateEvent blocked): its jobs are copies of the server's (SceneEvent TownJobs: each one made or
// changed, all of them when its truck spawns), made and changed here only by this manager; its game changes none by
// itself (its truck reaching a town, a hunt's time: DynamicQuestStatusEvent / DynamicQuestFinishEvent blocked).
// A blocked change does not stop what the game does around it, so the job logic of the copies is disabled
// (EngineDynamicQuests::SetLogicDisabled): their kinds' updates and messages do nothing here and a done job shows no
// money line (the server's reward shows it). What a client still needs comes from the server:
//  - every kind: its status, and with it the game's text: done, or failed because the hirer turned enemy
//    (EngineDynamicQuests::Fail); a taken convoy removed has failed (fm_convoy_failed);
//  - a hunt: its clock, read by its window. It runs on here, and the server corrects it every HuntClockSeconds;
//    its kills are shown nowhere, what they pay comes as the reward;
//  - a destroy job: its target;
//  - a convoy: its "taken" still runs here, as a job's description reads the team it makes. Its truck is the
//    server's (a connected client's settlements spawn none, WorldVehiclesListener), so that team stays while it
//    waits empty for the truck, and until the job ends (EngineDynamicQuests::SetConvoyTeamKept).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/TownJobsManager.h"

#include <map>
#include <set>

class ClientTownJobsManager final : public TownJobsManager
{
public:
    explicit ClientTownJobsManager(ClientSession& session) : TownJobsManager(session) {}

    // A scene event of the server's jobs (TownJobs).
    void Apply(const SceneEvents::TownJobs& sceneEvent);
    // This game's copy of the server's job (-1: none here).
    int FindLocalJob(std::int32_t serverQuestId) const;

    void ForgetAll() override;

private:
    // a server's job that waits for its town or vehicle here
    struct Pending
    {
        SceneTownJob job;
        double receivedTime = 0.0;  // EngineProtocolScheduler::Now
    };

    static constexpr double PendingRetrySeconds = 1.0;
    static constexpr double PendingTimeoutSeconds = 30.0;

    bool DecideStatusRole(int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before) override;
    bool DecideCreateRole(int type, int questId, bool before) override;
    bool DecideFinishRole(int questId, bool before) override;
    // the server's jobs that wait for their town or vehicle here, tried again every PendingRetrySeconds while any
    // waits
    void RetryPending();
    // false: its town or vehicle is not here (yet)
    bool ApplyJob(const SceneTownJob& job);
    bool SetLocalStatus(int localId, std::int32_t status);
    void RemoveJobsNotIn(const std::set<std::int32_t>& serverIds);

    EngineProtocolScheduler::Handle retryTask = 0;  // RetryPending
    // game thread
    bool applying = false;  // the server's change is made now (not blocked)
    std::map<std::int32_t, int> localByServer;  // the server's job id -> its copy here
    std::map<std::int32_t, Pending> pending;  // by the server's job id
    std::set<std::int32_t> allServerIds;        // the server's every job, while its parts come
    std::set<int> loggedBlocked;              // the own changes of a job blocked, logged once
};
