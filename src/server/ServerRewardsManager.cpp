// ServerRewardsManager.cpp

#include "server/ServerRewardsManager.h"

#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineObject.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <format>
#include <set>

void ServerRewardsManager::StartRole()
{
    // only the server's quests count: a client's quest scripts are its own game's (StoryBook)
    listener.SetQuestScriptObserver(
        [this](bool before)
        {
            if (session.IsStarted())
            {
                before ? BeginStory(NetworkProtocol::UnassignedPlayerId) : EndStory();
            }
        });
    // a reward that does not fit the truck comes in a box (the game's, made while the story runs): its items count
    // as given
    listener.SetObjectObserver(
        [this](int objectId)
        {
            if (depth > 0)
            {
                current.createdIds.push_back(objectId);
            }
        });
}

const StoryWalker* ServerRewardsManager::FindWalker(PlayerId speakerId) const
{
    if (speakerId != NetworkProtocol::UnassignedPlayerId)
    {
        return storyManager->FindStory(speakerId);
    }
    return storyManager->GetCaravans().empty() ? nullptr : storyManager->GetCaravans().front().get();
}

bool ServerRewardsManager::DecideMoney(int amount, bool before)
{
    if (depth == 0)
    {
        // a level script's money: every game runs the script for its own player, so the client's game adds it
        // itself; the server's record counts it
        if (before && session.IsStarted() && SceneListener::IsScriptRunning() && !storyManager->GetCaravans().empty())
        {
            for (const PlayerId memberId : storyManager->GetCaravans().front()->GetMembers())
            {
                serverSession.AddPlayerMoney(memberId, amount);
            }
        }
        return true;
    }
    // a client's talk: what it costs the speaker pays alone; the server is no player: the level's own player gets
    // nothing, the members get it
    const bool clientSpeaker = current.speakerId != NetworkProtocol::UnassignedPlayerId;
    if (before)
    {
        if (amount < 0 && clientSpeaker)
        {
            current.moneyTaken += amount;
            return false;
        }
        if (amount > 0)
        {
            current.moneyGiven += amount;
            return false;
        }
        return true;
    }
    if (amount > 0)
    {
        current.moneyGiven += amount;
    }
    return true;
}

void ServerRewardsManager::Process(const Story& story)
{
    const bool clientSpeaker = story.speakerId != NetworkProtocol::UnassignedPlayerId;
    EngineVehicle* const rewardedVehicle = EngineVehicle::Find(story.rewardedId);
    // whose puppet the truck the story gave to is (none: the level's own truck)
    const std::optional<PlayerId> rewardedPlayer =
        rewardedVehicle != nullptr ? vehiclesManager->FindPlayerOfPuppet(story.rewardedId) : std::nullopt;
    const bool rewardedMember =
        rewardedPlayer && std::ranges::find(story.memberIds, *rewardedPlayer) != story.memberIds.end();
    std::set<PlayerId> changed;  // the clients whose puppets' trunks changed: each gets its trunk once
    if (rewardedPlayer && (!story.given.empty() || !story.taken.empty()))
    {
        changed.insert(*rewardedPlayer);
    }
    // What a client's talk took the talking client hands over, one of each taken object's prototype (its puppet gives
    // them up as the game's RemoveItemsFromRepository picks them); a truck it was taken from that is not the talker's
    // gets its very objects back (made again of their serialization). What a level script or quest took stays taken.
    if (clientSpeaker && rewardedPlayer != story.speakerId && !story.taken.empty())
    {
        const InventoryManager::OwnTrunkChangeScope own;
        for (const auto& [objectId, prototypeId] : story.taken)
        {
            const auto kept = story.keptBefore.find(objectId);
            const int restored =
                kept != story.keptBefore.end() && !kept->second.empty() ? EngineObject::LoadXml(kept->second) : -1;
            if (restored < 0 || rewardedVehicle == nullptr || !rewardedVehicle->AddObject(restored))
            {
                Log::Write("rewards: object {} the talk took from the rewarded truck cannot be given back", objectId);
                if (restored >= 0)
                {
                    LuaGame::GetObjectById(restored).Remove();
                }
            }
        }
        const WrappedPlayerVehicle* const speaker = vehiclesManager->FindPuppet(story.speakerId);
        for (const auto& [objectId, prototypeId] : story.taken)
        {
            if (speaker == nullptr || !speaker->IsValid() || !InventoryManager::ChangeTrunk(*speaker, prototypeId, -1))
            {
                Log::Write("rewards: player {} did not hand over one of prototype {}", story.speakerId, prototypeId);
            }
        }
        changed.insert(story.speakerId);
    }
    for (const PlayerId memberId : story.memberIds)
    {
        const bool speaker = clientSpeaker && memberId == story.speakerId;
        serverSession.GiveReward(memberId, story.moneyGiven + (speaker ? story.moneyTaken : 0));
        // the member whose puppet the story gave to keeps the script's own objects; the boxes go below, so every
        // member gets a copy of what was in them
        std::vector<std::int32_t> copies = memberId == rewardedPlayer ? std::vector<std::int32_t>{} : story.given;
        copies.insert(copies.end(), story.boxedObjects.begin(), story.boxedObjects.end());
        for (const std::int32_t objectId : copies)
        {
            if (inventory.GiveRewardObject(*vehiclesManager, memberId, objectId))
            {
                changed.insert(memberId);
            }
            else
            {
                Log::Write("rewards: player {} did not get a copy of object {}", memberId, objectId);
            }
        }
    }
    // the level's own truck (or a truck of no member) keeps only what it had
    if (!rewardedMember)
    {
        for (const std::int32_t objectId : story.given)
        {
            if (EngineObject* const object = EngineObject::Find(objectId); object == nullptr || !object->RemoveFromRepository())
            {
                Log::Write("rewards: object {} the story gave the rewarded truck cannot be taken back", objectId);
            }
        }
    }
    // the game's box of what did not fit: every member got a copy of its items, so it goes (a client's copy with it)
    for (const int boxId : story.boxIds)
    {
        LuaGame::GetObjectById(boxId).Remove();
    }
    for (const PlayerId playerId : changed)
    {
        if (const WrappedPlayerVehicle* const puppet = vehiclesManager->FindPuppet(playerId); puppet != nullptr && puppet->IsValid())
        {
            inventory.GiveServerTrunk(playerId, *puppet);
        }
    }
    Log::Write("rewards: player {}'s talk: {} money, {} given, {} item(s) given, {} taken, {} boxed ({} box(es) "
               "removed), the rewarded truck {} to {} member(s)",
               story.speakerId, story.moneyTaken, story.moneyGiven, story.given.size(), story.taken.size(),
               story.boxedObjects.size(), story.boxIds.size(),
               rewardedPlayer ? std::format("player {}'s", *rewardedPlayer) : std::string("the level's"),
               story.memberIds.size());
}
