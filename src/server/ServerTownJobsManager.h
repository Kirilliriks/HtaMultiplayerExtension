// ServerTownJobsManager.h
//
// The server's town jobs (TownJobsManager): its towns make them and its game decides them; each one made or changed
// goes to the clients (SceneEvent TownJobs), all of them to a client whose truck spawns (CollectJobs), the taken
// hunts' clocks every HuntClockSeconds. A job taken in a talk is taken for the speaker's walker (TakeJobFor), and the
// trucks of the walker that took it count for it (UpdateServerVehicles).

#pragma once

#include "multiplayer/TownJobsManager.h"
#include "server/ServerSession.h"

#include <map>
#include <optional>
#include <set>

struct DynamicQuest;

class ServerTownJobsManager final : public TownJobsManager
{
public:
    explicit ServerTownJobsManager(ServerSession& session) : TownJobsManager(session), serverSession(session) {}

    // The trucks that count for the taken jobs, again when its walkers' trucks may have changed (GameMode's
    // refresh: the puppets, the lives, the caravan) and when a job did.
    void UpdateServerVehicles();
    // Every job not taken or taken, for a client whose truck spawns (all, in parts).
    std::vector<SceneEvent> CollectJobs();
    // Its game takes the job (its object id) for that player's walker if nobody took it; false: not taken (no such
    // job, taken already, no walker).
    bool TakeJobFor(PlayerId playerId, std::int32_t serverQuestId);
    // That player left the session: the jobs it took are the caravan's (its player id goes to the next who joins).
    void ForgetPlayer(PlayerId playerId);

    void ForgetAll() override;

private:
    // a job of its game as it knows it
    struct ServerJob
    {
        std::int32_t type = -1;
        std::int32_t status = 0;
        // the reward's speaker for RewardsManager: the player that took it (none known: a quest
        // script of the caravan)
        PlayerId takerId = NetworkProtocol::UnassignedPlayerId;
        std::vector<std::int32_t> vehicles;  // the trucks that count for it now (taken ones)
    };

    static constexpr double HuntClockSeconds = 10.0;

    void StartRole() override;
    bool DecideStatusRole(int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before) override;
    bool DecideCreateRole(int type, int questId, bool before) override;
    bool DecideFinishRole(int questId, bool before) override;
    ServerJob& NoteServerJob(int questId);
    std::optional<SceneTownJob> MakeSceneJob(const DynamicQuest& quest, const ServerJob& job) const;
    // the jobs made, changed or gone (a burst: one status change makes others), to every client at the start of
    // the next frame
    void ScheduleSend();
    void SendJobs();
    // the taken hunts' clocks to every client, as their window shows them
    void SendHuntClocks();

    ServerSession& serverSession;
    EngineProtocolScheduler::Handle sendTask = 0;  // SendJobs
    // game thread
    std::map<int, ServerJob> serverJobs;  // by object id
    std::set<int> changedJobs;        // made or changed, for SendJobs
    std::vector<SceneTownJob> removedJobs;  // gone from the game, for SendJobs
    PlayerId takingPlayerId = NetworkProtocol::UnassignedPlayerId;  // a player's take runs now
    std::vector<bool> rewardStories;  // a status change's story began (one inside another)
};
