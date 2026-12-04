// TownJobsManager.h
//
// The towns' jobs in co-op (EngineDynamicQuests: hunt, peace, convoy, reach, destroy):
// the caravan shares them, the story walker that took one does it (a loner would do its own).
// The server's game owns them (ServerTownJobsManager): its towns make them, its game decides when one
// is done or failed and pays it. A client's jobs are copies of the server's (ClientTownJobsManager).
//
// A job is taken in the talk that offers it, which the server decides (DialogsManager): its "yes"
// runs in the server's game, which takes the job for the speaker's walker if nobody took it
// (TakeJobFor); the new status comes as a scene event. A client's own take (status Taken in its
// game) is blocked. What a job pays when taken (peace) or done goes through
// RewardsManager as a story script of the walker that took it: every member gets a copy; a
// client's own copy pays nothing (the server's reward comes instead).
//
// The trucks of the walker that took a job count as the player's for it (EngineDynamicQuests::
// SetVehicles): any member's truck reaching the target, its kills for a hunt, the nearest one to a
// convoy.
//
// Both games hear every job's change as the game makes it (TownJobsListener, which asks whether it may
// be done); alone, every change is the game's own.

#pragma once

#include "multiplayer/StoryManager.h"
#include "listeners/TownJobsListener.h"
#include "multiplayer/RewardsManager.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"
#include "objects/EngineDynamicQuests.h"
#include "tools/EngineProtocolScheduler.h"

#include <cstdint>
#include <functional>
#include <vector>

class TownJobsManager
{
public:
    // A vehicle of this game as every game knows it (None: one the clients do not know).
    using ShareVehicleFunction = std::function<SharedVehicleReference(int objectId)>;
    // This game's vehicle a reference names (-1: none).
    using FindVehicleFunction = std::function<int(const SharedVehicleReference& reference)>;
    // The server: the trucks (object ids) of a walker's members in its game now.
    using WalkerVehiclesFunction = std::function<std::vector<std::int32_t>(const StoryWalker& walker)>;

    explicit TownJobsManager(Session& session) : session(session) {}
    virtual ~TownJobsManager() = default;

    // Listens to the jobs. storyManager and rewardsManager stay (they outlive this). False when the events are not
    // available: then every game has its own jobs.
    bool Start(const StoryManager& storyManager, RewardsManager& rewardsManager, EngineProtocolScheduler& scheduler);

    void SetVehicles(ShareVehicleFunction share, FindVehicleFunction find, WalkerVehiclesFunction walkerVehicles);

    // A level is being loaded, or another session starts.
    virtual void ForgetAll() = 0;

protected:
    static constexpr std::int32_t ToInt(DynamicQuest::Status status) { return static_cast<std::int32_t>(status); }

    // Start's part of the role, before the listener starts.
    virtual void StartRole() {}
    // Whether the game may make this change of a job (before: asked before it; else told after it), while the
    // session runs.
    virtual bool DecideStatusRole(int questId, std::int32_t oldStatus, std::int32_t newStatus, bool before) = 0;
    virtual bool DecideCreateRole(int type, int questId, bool before) = 0;
    virtual bool DecideFinishRole(int questId, bool before) = 0;

    Session& session;
    bool started = false;
    TownJobsListener listener;
    const StoryManager* storyManager = nullptr;
    RewardsManager* rewardsManager = nullptr;
    EngineProtocolScheduler* scheduler = nullptr;
    ShareVehicleFunction shareVehicle;
    FindVehicleFunction findVehicle;
    WalkerVehiclesFunction walkerVehicles;
};
