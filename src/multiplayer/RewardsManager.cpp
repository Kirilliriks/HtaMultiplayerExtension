// RewardsManager.cpp

#include "multiplayer/RewardsManager.h"

#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "multiplayer/InventoryManager.h"
#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"

#include <algorithm>
#include <set>
#include <utility>

namespace
{
    // how far from the truck a box of its rewards may be (the game's free place for it is found
    // within 100 m)
    constexpr float BoxReach = 100.0f;
}

bool RewardsManager::Start(const StoryManager& newStoryManager, const VehiclesManager& newVehiclesManager,
                           EngineProtocolScheduler& newScheduler)
{
    storyManager = &newStoryManager;
    vehiclesManager = &newVehiclesManager;
    scheduler = &newScheduler;
    listener.SetMoneyDecision([this](int amount, bool before) { return DecideMoney(amount, before); });
    StartRole();
    started = listener.Start();
    if (!started)
    {
        Log::Write("rewards: the money or quest events are not available: every game keeps its own rewards");
    }
    return started;
}

void RewardsManager::BeginStory(PlayerId speakerId)
{
    if (!started || !session.IsStarted() || depth++ > 0)
    {
        return;
    }
    current = Story{};
    current.speakerId = speakerId;
    if (const StoryWalker* const walker = FindWalker(speakerId))
    {
        current.memberIds = walker->GetMembers();
    }
    if (const WrappedPlayerVehicle rewarded = WrappedPlayerVehicle::FindGamePlayerTruck(); !rewarded.GetId(current.rewardedId))
    {
        current.rewardedId = -1;
    }
    current.objectsBefore = InventoryManager::ReadTrunkObjects(EngineVehicle::Find(current.rewardedId));
    for (const auto& [objectId, prototypeId] : KeepsTrunkObjects() ? current.objectsBefore : InventoryManager::TrunkObjects{})
    {
        if (const EngineObject* const object = EngineObject::Find(objectId))
        {
            current.keptBefore[objectId] = object->SaveXml().value_or(std::string());
        }
    }
}

void RewardsManager::EndStory()
{
    if (depth == 0 || --depth > 0)
    {
        return;
    }
    // a truck gone meanwhile (destroyed): nothing of its trunk counts
    const EngineVehicle* const rewarded = EngineVehicle::Find(current.rewardedId);
    std::set<std::int32_t> after;
    for (const auto& [objectId, prototypeId] : InventoryManager::ReadTrunkObjects(rewarded))
    {
        after.insert(objectId);
    }
    std::set<std::int32_t> before;
    for (const auto& [objectId, prototypeId] : rewarded != nullptr ? current.objectsBefore : InventoryManager::TrunkObjects{})
    {
        before.insert(objectId);
        if (!after.contains(objectId))
        {
            current.taken.emplace_back(objectId, prototypeId);
        }
    }
    for (const std::int32_t objectId : after)
    {
        if (!before.contains(objectId))
        {
            current.given.push_back(objectId);
        }
    }
    current.boxedObjects = ReadBoxes(current.rewardedId, current.createdIds, current.boxIds);
    if (!current.given.empty() || !current.taken.empty() || !current.boxedObjects.empty() || current.moneyGiven != 0 ||
        current.moneyTaken != 0)
    {
        finished.push_back(std::move(current));
        if (!scheduler->IsScheduled(processTask))
        {
            processTask = scheduler->RunNextFrame([this] { ProcessFinished(); });
        }
    }
    current = Story{};
}

void RewardsManager::ProcessFinished()
{
    const std::vector<Story> stories = std::exchange(finished, {});
    if (!started || !session.IsStarted())
    {
        return;
    }
    for (const Story& story : stories)
    {
        Process(story);
    }
}

// The item objects in the boxes a story made by the rewarded truck (the game's box for what does not fit:
// the scripts' AddPlayerItemsWithBox, a full trunk's PutIntoChest).
std::vector<std::int32_t> RewardsManager::ReadBoxes(std::int32_t rewardedId, const std::vector<int>& createdIds,
                                                    std::vector<int>& boxIds)
{
    std::vector<std::int32_t> boxed;
    Vector3 truckPosition;
    if (createdIds.empty() || rewardedId < 0 || !LuaGame::GetObjectById(rewardedId).GetPosition(truckPosition))
    {
        return boxed;
    }
    std::set<int> boxes;
    for (const int objectId : createdIds)
    {
        const EngineObject* const object = EngineObject::Find(objectId);
        Vector3 position;
        if (object != nullptr && object->IsKindOf(EngineClasses::Chest) &&
            EnginePrototype::GetName(object->GetPrototypeId()) == EngineRepository::GetOverflowChestPrototype() &&
            LuaGame::GetObjectById(objectId).GetPosition(position) && (position - truckPosition).Length() <= BoxReach)
        {
            boxes.insert(objectId);
        }
    }
    if (boxes.empty())
    {
        return boxed;
    }
    boxIds.assign(boxes.begin(), boxes.end());
    for (const int objectId : EngineObject::GetAllIds())
    {
        const EngineObject* const item = EngineObject::Find(objectId);
        if (item != nullptr && boxes.contains(item->GetChestId()))
        {
            boxed.push_back(objectId);
        }
    }
    return boxed;
}

void RewardsManager::ForgetAll()
{
    depth = 0;
    current = Story{};
    finished.clear();
    scheduler->Cancel(processTask);
}
