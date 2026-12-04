// RewardsManager.h
//
// Rewards in co-op: every member of a story walker gets a copy of the money and the items its dialogs and quests
// reward it with (a story script: a reply's result of a member's talk, DialogsManager, or a quest's OnTake /
// OnComplete / ... script). The server decides them (ServerRewardsManager): the story's scripts run in its game. A
// client's own talk runs each reply's result in its game too (for what its player sees): what it would give or take
// there does not count - its money does not change, nor does its trunk (no script changes a client's trunk:
// ClientInventoryManager) - the server's rewards come instead (ClientRewardsManager). The level's trigger scripts give each game its own (every game runs them).
//
// Both roles note a story script's run (BeginStory / EndStory: the trunk of the truck it gives to before and after,
// its item objects put in and taken out, the boxes it made) and handle the stories that ended at the start of the frame
// after (their scripts are done).

#pragma once

#include "multiplayer/InventoryManager.h"
#include "multiplayer/StoryManager.h"
#include "multiplayer/VehiclesManager.h"
#include "listeners/RewardsListener.h"
#include "multiplayer/Session.h"
#include "network/NetworkProtocol.h"
#include "tools/EngineProtocolScheduler.h"

#include <cstdint>
#include <map>
#include <optional>
#include <vector>

class RewardsManager
{
public:
    explicit RewardsManager(Session& session) : session(session) {}
    virtual ~RewardsManager() = default;

    // Listens to the money and the quests' scripts. The others stay (they outlive this). False when the events
    // are not available: then every game keeps what its scripts give (a client's own talk too).
    bool Start(const StoryManager& storyManager, const VehiclesManager& vehiclesManager,
               EngineProtocolScheduler& scheduler);

    // A story script of this speaker's walker runs (a reply's result of its talk; the server: a client's reply it
    // runs, or UnassignedPlayerId: a quest's script, the caravan's) / ran. One inside another counts with the
    // outer one.
    void BeginStory(PlayerId speakerId);
    void EndStory();

    // A level is being loaded, or another session starts.
    void ForgetAll();

protected:
    struct Story
    {
        PlayerId speakerId = NetworkProtocol::UnassignedPlayerId;
        std::vector<PlayerId> memberIds;  // its walker's, as it began
        // the rewarded truck: the one its scripts give to and take from as it begins (Lua GetPlayerVehicle: on the
        // server the story teller's puppet standing in, else the level's own truck); -1: none
        std::int32_t rewardedId = -1;
        InventoryManager::TrunkObjects objectsBefore;  // its trunk's item objects
        std::map<std::int32_t, std::string> keptBefore;  // ... each serialized (KeepsTrunkObjects: what a take gives back)
        std::vector<std::int32_t> given;       // the item objects the story put into its trunk
        InventoryManager::TrunkObjects taken;  // ... and took out of it (gone: their ids and prototypes)
        std::vector<int> createdIds;  // the server: the objects created while it ran
        std::vector<std::int32_t> boxedObjects;  // the server: the item objects it gave in a box by the rewarded truck
        std::vector<int> boxIds;  // the server: those boxes (they go once every member got their items)
        std::int32_t moneyGiven = 0;  // what it gave the own player
        std::int32_t moneyTaken = 0;  // the server: what a client's talk would have taken (below 0)
    };

    // Start's part of the role, before the listener starts.
    virtual void StartRole() {}
    // A story keeps the rewarded truck's item objects serialized as it begins (what its scripts take can be made again).
    virtual bool KeepsTrunkObjects() const { return false; }
    // Whether a change of the own player's money may be done (before: asked before it; else told after it).
    virtual bool DecideMoney(int amount, bool before) = 0;
    // The walker whose members a story of this speaker rewards (null: none).
    virtual const StoryWalker* FindWalker(PlayerId speakerId) const = 0;
    // A story that ended, at the start of the frame after (its scripts are done).
    virtual void Process(const Story& story) = 0;

    Session& session;
    RewardsListener listener;
    const StoryManager* storyManager = nullptr;
    const VehiclesManager* vehiclesManager = nullptr;
    // game thread
    int depth = 0;  // story scripts running (one inside another)
    Story current;

private:
    void ProcessFinished();
    static std::vector<std::int32_t> ReadBoxes(std::int32_t rewardedId, const std::vector<int>& createdIds,
                                               std::vector<int>& boxIds);

    bool started = false;
    EngineProtocolScheduler* scheduler = nullptr;
    EngineProtocolScheduler::Handle processTask = 0;
    std::vector<Story> finished;  // for ProcessFinished
};
