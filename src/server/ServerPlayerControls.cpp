// ServerPlayerControls.cpp

#include "server/ServerPlayerControls.h"

#include "multiplayer/StoryManager.h"
#include "logging/Log.h"
#include "objects/PlayerVehicleControl.h"

void ServerPlayerControls::DisableControlByPlayer(PlayerId playerId, Reason reason)
{
    Set(playerId, reason, true);
}

void ServerPlayerControls::EnableControlByPlayer(PlayerId playerId, Reason reason)
{
    Set(playerId, reason, false);
}

void ServerPlayerControls::SetCutscene(const StoryWalker& walker, PlayerId tellerId, bool playing)
{
    if (playing)
    {
        for (const PlayerId memberId : walker.GetMembers())
        {
            if (memberId != tellerId)
            {
                DisableControlByPlayer(memberId, Cutscene);
            }
        }
        return;
    }
    // every one it took, also a member that left the walker meanwhile
    std::vector<PlayerId> watching;
    for (const auto& [playerId, reasons] : withoutControl)
    {
        if ((reasons & Cutscene) != 0)
        {
            watching.push_back(playerId);
        }
    }
    for (const PlayerId playerId : watching)
    {
        EnableControlByPlayer(playerId, Cutscene);
    }
}

void ServerPlayerControls::SetTalk(PlayerId speakerId, bool talking)
{
    if (!talking)
    {
        if (const auto members = talkMembers.find(speakerId); members != talkMembers.end())
        {
            for (const PlayerId memberId : members->second)
            {
                EnableControlByPlayer(memberId, Talk);
            }
            talkMembers.erase(members);
        }
        return;
    }
    std::vector<PlayerId>& members = talkMembers[speakerId];
    members = {speakerId};
    if (const StoryWalker* const story = storyManager != nullptr ? storyManager->FindStory(speakerId) : nullptr)
    {
        members = story->GetMembers();
    }
    for (const PlayerId memberId : members)
    {
        DisableControlByPlayer(memberId, Talk);
    }
}

void ServerPlayerControls::SetInTown(PlayerId playerId, bool inTown)
{
    Set(playerId, Town, inTown);
}

void ServerPlayerControls::SetServerDriven(PlayerId playerId, bool driven)
{
    Set(playerId, ServerDriven, driven);
}

void ServerPlayerControls::SetGhost(PlayerId playerId, bool ghost)
{
    Set(playerId, Ghost, ghost);
}

void ServerPlayerControls::SetPersonalCutscene(PlayerId playerId, bool playing)
{
    if (playing ? !personalCutscenes.insert(playerId).second : personalCutscenes.erase(playerId) == 0)
    {
        return;
    }
    Log::Write("controls: player {}'s states {} (its personal cutscene)", playerId, playing ? "not taken" : "taken again");
    if (changedHandler)
    {
        changedHandler(GetPlayersWithoutControl());
    }
}

void ServerPlayerControls::Forget(PlayerId playerId)
{
    talkMembers.erase(playerId);
    personalCutscenes.erase(playerId);
    if (withoutControl.erase(playerId) > 0)
    {
        ScheduleSend();
        if (changedHandler)
        {
            changedHandler(GetPlayersWithoutControl());
        }
        if (ghostsChangedHandler)
        {
            ghostsChangedHandler(GetGhostPlayers());
        }
    }
}

void ServerPlayerControls::Set(PlayerId playerId, Reason reason, bool disabled)
{
    std::uint8_t& reasons = withoutControl[playerId];
    const std::uint8_t before = reasons;
    reasons = disabled ? static_cast<std::uint8_t>(reasons | reason) : static_cast<std::uint8_t>(reasons & ~reason);
    if (reasons != before)
    {
        ScheduleSend();
        Log::Write("controls: player {} {}", playerId, DescribeState(reasons));
    }
    const bool membership = ((before & NoControlReasons) == 0) != ((reasons & NoControlReasons) == 0);
    const bool ghostMembership = ((before ^ reasons) & Ghost) != 0;
    if (reasons == 0)
    {
        withoutControl.erase(playerId);
    }
    if (membership && changedHandler)
    {
        changedHandler(GetPlayersWithoutControl());
    }
    if (ghostMembership && ghostsChangedHandler)
    {
        ghostsChangedHandler(GetGhostPlayers());
    }
}

void ServerPlayerControls::BlockInput()
{
    const bool blocked = session.IsStarted();
    if (inputBlocked == blocked)
    {
        return;
    }
    inputBlocked = blocked;
    if (!PlayerVehicleControl::SetActionsBlocked(blocked ? AllActions : 0) && blocked)
    {
        Log::Write("controls: the host's input cannot be kept off the trucks");
    }
}

void ServerPlayerControls::OnSessionChanged()
{
    BlockInput();
}

void ServerPlayerControls::ScheduleSend()
{
    if (scheduler != nullptr && !scheduler->IsScheduled(sendTask))
    {
        sendTask = scheduler->RunNextFrame([this] { Send(); });
    }
}

// Who controls its truck now, to every client.
void ServerPlayerControls::Send()
{
    if (!session.IsStarted() || !session.IsConnected())
    {
        return;
    }
    SceneEvents::PlayerControls sceneEvent;
    sceneEvent.playersWithoutControl = Collect();
    serverSession.SendSceneEvent(sceneEvent);
}

std::set<PlayerId> ServerPlayerControls::GetPlayersWithoutControl() const
{
    std::set<PlayerId> players(personalCutscenes.begin(), personalCutscenes.end());
    for (const auto& [playerId, reasons] : withoutControl)
    {
        if ((reasons & NoControlReasons) != 0)
        {
            players.insert(playerId);
        }
    }
    return players;
}

std::set<PlayerId> ServerPlayerControls::GetGhostPlayers() const
{
    std::set<PlayerId> players;
    for (const auto& [playerId, reasons] : withoutControl)
    {
        if ((reasons & Ghost) != 0)
        {
            players.insert(playerId);
        }
    }
    return players;
}

void ServerPlayerControls::ForgetAll()
{
    withoutControl.clear();
    talkMembers.clear();
    personalCutscenes.clear();
    scheduler->Cancel(sendTask);
    if (changedHandler)
    {
        changedHandler({});
    }
    if (ghostsChangedHandler)
    {
        ghostsChangedHandler({});
    }
    BlockInput();
}

std::vector<ScenePlayerControl> ServerPlayerControls::Collect() const
{
    std::vector<ScenePlayerControl> collected;
    for (const auto& [playerId, reasons] : withoutControl)
    {
        collected.push_back({playerId, reasons});
    }
    return collected;
}
