// ServerCinematicsManager.cpp

#include "server/ServerCinematicsManager.h"

#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "network/packets/SceneEventPackets.h"
#include "objects/EngineGame.h"
#include "server/CutsceneTime.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace
{
    using SkipMode = NetworkProtocol::CinematicSkipMode;

    SceneEvent MakeSkipped()
    {
        return SceneEvents::CinematicSkipped{};
    }
}

void ServerCinematicsManager::StartRole()
{
    serverSession.SetCinematicSkipHandler(
        [this](PlayerId playerId)
        {
            Log::Write("cinematic: player {} asks to skip the cutscene", playerId);
            AskSkip(playerId);
        });
    // a member whose game falls behind does not hold up the skip vote it is in
    serverSession.SetBehindHandler(
        [this](PlayerId playerId, bool behind)
        {
            StoryWalker* const walker = behind ? storyManager->FindStory(playerId) : nullptr;
            if (const std::uint32_t voteId = walker != nullptr ? walker->GetVotes().FindOpen(SkipVoteTextId) : 0)
            {
                voting.LeaveOut(*walker, voteId, playerId);
            }
        });
    if (!RegisterListener<&ServerCinematicsManager::OnTriggerScript>())
    {
        Log::Write("cinematic: the trigger event is not available: the story teller tells every cutscene");
    }
    SceneListener::SetSharedCutsceneCallHandler([this](const CutsceneCalls& call) { NoteCalls(call); });
    serverSession.SetCinematicCopyEndedHandler([this](PlayerId playerId) { OnClientCopyEnded(playerId); });
}

void ServerCinematicsManager::NoteCalls(const CutsceneCalls& call)
{
    CutsceneCalls& calls = timing ? timing->calls : nextCalls;
    calls.items.insert(calls.items.end(), call.items.begin(), call.items.end());
    calls.lines.insert(calls.lines.end(), call.lines.begin(), call.lines.end());
}

void ServerCinematicsManager::StartTiming()
{
    if (timing)
    {
        return;  // (its first camera path's start: once)
    }
    timing.emplace();
    timing->calls = std::exchange(nextCalls, {});
    timing->start = std::chrono::steady_clock::now();
    timing->held = viewers && !viewers->empty();
    if (timing->held)
    {
        EngineGame::SetCinematicEndHeld(true);
    }
}

void ServerCinematicsManager::OnCopyEnded()
{
    if (!timing || timing->copyEnded)
    {
        return;
    }
    timing->copyEnded = true;
    const double length = lineReader.GetSeconds(timing->calls, 0.0);
    const double played = std::chrono::duration<double>(std::chrono::steady_clock::now() - timing->start).count();
    const double wait = std::max(length - played, 0.0) + CutsceneTime::GraceSeconds;
    Log::Write("cinematic: this game's copy played all of it ({:.1f} s; its length by its data {:.1f} s, {} item(s), {} "
               "line(s)): the players' copies are waited for {:.1f} s at most", played, length, timing->calls.items.size(),
               timing->calls.lines.size(), wait);
    timing->endTimer = scheduler->RunAfter(wait, [this] {
        if (timing)
        {
            timing->endTimer = 0;  // this task itself
        }
        EndShared("not every player's copy ended in time");
    });
    EndWhenEveryCopyEnded();
}

void ServerCinematicsManager::OnClientCopyEnded(PlayerId playerId)
{
    if (!timing || !viewers || std::ranges::find(*viewers, playerId) == viewers->end())
    {
        Log::Write("cinematic: player {}'s copy ended: not of the shared cutscene playing here", playerId);
        return;
    }
    if (timing->copiesEnded.insert(playerId).second)
    {
        Log::Write("cinematic: player {}'s copy played all of it", playerId);
        EndWhenEveryCopyEnded();
    }
}

void ServerCinematicsManager::OnPlayerLeft(PlayerId playerId)
{
    if (timing && timing->copiesEnded.insert(playerId).second)
    {
        EndWhenEveryCopyEnded();  // (told while it is still among the players)
    }
}

void ServerCinematicsManager::EndWhenEveryCopyEnded()
{
    if (!timing || !timing->held || !viewers)
    {
        return;
    }
    const std::vector<PlayerId> playerIds = session.GetPlayerIds();
    for (const PlayerId viewerId : *viewers)
    {
        if (std::ranges::find(playerIds, viewerId) != playerIds.end() && !timing->copiesEnded.contains(viewerId))
        {
            return;  // a copy still plays
        }
    }
    EndShared("every player's copy played all of it");
}

void ServerCinematicsManager::EndShared(std::string_view why)
{
    if (!timing)
    {
        return;
    }
    scheduler->Cancel(timing->endTimer);
    if (timing->copyEnded)
    {
        Log::Write("cinematic: {}: it ends", why);
        ReleaseEnd();  // its last item ends as it would have
        return;
    }
    Log::Write("cinematic: {}: this game's copy is skipped", why);
    SkipShared();
}

void ServerCinematicsManager::SetCutsceneTellers(TruckPlayerFunction newFindTruckPlayer,
                                                 TellerChangedHandler newTellerChanged)
{
    findTruckPlayer = std::move(newFindTruckPlayer);
    tellerChanged = std::move(newTellerChanged);
}

// Before the script runs (its GetPlayerVehicle is then the firing member's truck).
EventResult ServerCinematicsManager::OnTriggerScript(const TriggerScriptEvent& event)
{
    if (event.eventObjectId < 0 || !findTruckPlayer || !session.IsStarted() || !session.IsConnected())
    {
        return EventResult::Continue;
    }
    const PlayerId playerId = findTruckPlayer(event.eventObjectId);
    if (playerId == NetworkProtocol::UnassignedPlayerId || (telling && telling->playing))
    {
        return EventResult::Continue;  // not a player's truck; one cutscene at a time
    }
    StoryWalker* const walker = storyManager->FindStory(playerId);
    if (walker == nullptr)
    {
        return EventResult::Continue;
    }
    if (telling && (telling->playerId != playerId || telling->walker != walker))
    {
        StopTelling();  // another player's truck fired one before a cutscene started
    }
    if (walker->GetStoryTeller() == playerId)
    {
        return EventResult::Continue;  // it tells already
    }
    Log::Write("cinematic: '{}' fired by player {}'s truck: it tells the story", event.triggerName, playerId);
    StartTelling(*walker, playerId);
    return EventResult::Continue;
}

void ServerCinematicsManager::StartTelling(StoryWalker& walker, PlayerId playerId)
{
    walker.SetCutsceneTeller(playerId);
    telling = Telling{&walker, playerId, scheduler->RunAfter(CutsceneStartSeconds, [this] {
                          if (telling && !telling->playing)
                          {
                              Log::Write("cinematic: no cutscene started");
                              StopTelling();
                          }
                      }),
                      false};
    if (tellerChanged)
    {
        tellerChanged(walker);
    }
}

void ServerCinematicsManager::StopTelling()
{
    if (!telling)
    {
        return;
    }
    stopTellingTicks = 0;
    StoryWalker* const walker = telling->walker;
    const bool played = telling->playing;
    const PlayerId tellerId = telling->playerId;
    Log::Write("cinematic: player {} tells the story no more", telling->playerId);
    scheduler->Cancel(telling->startTimeout);
    telling.reset();
    if (played && cutsceneHandler && HasWalker(walker))
    {
        cutsceneHandler(*walker, tellerId, false);
    }
    if (HasWalker(walker) && walker->GetCutsceneTeller() != NetworkProtocol::UnassignedPlayerId)
    {
        walker->SetCutsceneTeller(NetworkProtocol::UnassignedPlayerId);
        if (tellerChanged)
        {
            tellerChanged(*walker);
        }
    }
}

// The cutscene's end triggers (GE_END_CINEMATIC / GE_SKIP_CINEMATIC) run their scripts in the
// game's next update, after its end: their teller is the cutscene's until then - the talk such a
// script opens (Lisa's StartConversation) is that player's, as are the truck the scripts place.
void ServerCinematicsManager::StopTellingAfterEndScripts()
{
    if (telling)
    {
        stopTellingTicks = EndScriptTicks;
    }
}

void ServerCinematicsManager::AfterLevelTick()
{
    if (stopTellingTicks > 0 && --stopTellingTicks == 0)
    {
        StopTelling();
    }
}

bool ServerCinematicsManager::HasWalker(const StoryWalker* walker) const
{
    for (const std::unique_ptr<Caravan>& caravan : storyManager->GetCaravans())
    {
        if (caravan.get() == walker)
        {
            return true;
        }
    }
    for (const std::unique_ptr<Loner>& loner : storyManager->GetLoners())
    {
        if (loner.get() == walker)
        {
            return true;
        }
    }
    return false;
}

void ServerCinematicsManager::ForgetAll()
{
    CinematicsManager::ForgetAll();
    othersHidden = false;
    if (telling && HasWalker(telling->walker))
    {
        telling->walker->SetCutsceneTeller(NetworkProtocol::UnassignedPlayerId);
    }
    if (telling)
    {
        scheduler->Cancel(telling->startTimeout);
    }
    telling.reset();
    stopTellingTicks = 0;
    viewers.reset();
    skipStarted = false;
    if (timing)
    {
        scheduler->Cancel(timing->endTimer);
    }
    timing.reset();
    nextCalls = {};
}

void ServerCinematicsManager::OnCutsceneStarted()
{
    if (playingHandler)
    {
        playingHandler(true);
    }
    viewers.reset();
    if (session.IsStarted())
    {
        viewers.emplace();
        for (const PlayerId playerId : session.GetPlayerIds())
        {
            if (serverSession.IsInLevel(playerId))
            {
                viewers->push_back(playerId);
            }
        }
    }
}

void ServerCinematicsManager::OnCutsceneEnded()
{
    if (playingHandler)
    {
        playingHandler(false);
    }
    skipStarted = false;
    viewers.reset();
    if (timing)
    {
        scheduler->Cancel(timing->endTimer);
    }
    timing.reset();
}

EventResult ServerCinematicsManager::OnSharedCinematic(EngineProtocolCinematicStage stage)
{
    switch (stage)
    {
    case EngineProtocolCinematicStage_Started:
        StartTiming();
        if (telling && !telling->playing)
        {
            telling->playing = true;
            scheduler->Cancel(telling->startTimeout);
            Log::Write("cinematic: player {} tells the cutscene until it ends", telling->playerId);
            if (cutsceneHandler && HasWalker(telling->walker))
            {
                cutsceneHandler(*telling->walker, telling->playerId, true);
            }
        }
        if (hideOthers)
        {
            HideOtherTrucks();
        }
        break;
    case EngineProtocolCinematicStage_Skipped:
        Log::Write("cinematic: skipped; every client skips it too");
        serverSession.SendSceneEvent(MakeSkipped());
        voting.CancelVotes(SkipVoteTextId);
        StopTellingAfterEndScripts();
        ShowTrucks();
        break;
    case EngineProtocolCinematicStage_Ended:
        // A client's copy may still play (it started later): it ends now, before the end
        // triggers' scripts run there (sent next tick) - a script such as a talk's
        // StartConversation opened under its own cutscene is hidden again by that cutscene's end.
        serverSession.SendSceneEvent(MakeSkipped());
        voting.CancelVotes(SkipVoteTextId);
        StopTellingAfterEndScripts();
        ShowTrucks();
        break;
    default:
        break;  // SkipAsked: no player presses a key here, the game's own skip
    }
    return EventResult::Continue;
}

void ServerCinematicsManager::AskSkip(PlayerId playerId)
{
    const SkipMode mode = session.GetServerCinematicSkipMode();
    if (!IsPlaying())
    {
        Log::Write("cinematic: player {}'s skip press does not count: no cutscene plays here", playerId);
        return;  // the cutscene ended meanwhile
    }
    if (skipStarted)
    {
        Log::Write("cinematic: player {}'s skip press does not count: the cutscene is being skipped", playerId);
        return;
    }
    if (mode == SkipMode::HostRoleOnly)
    {
        if (playerId == serverSession.GetHostRolePlayerId())
        {
            SkipShared();  // the player with the host role skips it
        }
        return;
    }
    StoryWalker* const walker = storyManager->FindStory(playerId);
    if (walker == nullptr)
    {
        Log::Write("cinematic: player {} follows no story: its skip press does not count", playerId);
        return;
    }
    if (const std::uint32_t voteId = walker->GetVotes().FindOpen(SkipVoteTextId))
    {
        voting.Cast(playerId, voteId, VoteChoice::Agree);
        return;
    }
    std::vector<PlayerId> nonViewers = FindNonViewers(*walker);
    if (std::ranges::find(nonViewers, playerId) != nonViewers.end())
    {
        Log::Write("cinematic: player {} came after the cutscene started: its skip press does not count", playerId);
        return;
    }
    // the members whose game is behind the server's: the others decide (the one that pressed is not behind
    // on this cutscene, or its press would not count)
    for (const PlayerId memberId : walker->GetMembers())
    {
        if (memberId != playerId && serverSession.IsPlayerBehind(memberId) &&
            std::ranges::find(nonViewers, memberId) == nonViewers.end())
        {
            nonViewers.push_back(memberId);
        }
    }
    voting.StartVote(*walker, SkipVoteTextId, {}, mode == SkipMode::VotingAll ? VoteThreshold::All : VoteThreshold::Half,
                             playerId,
                             [this](std::uint32_t, VoteResult result)
                             {
                                 if (result == VoteResult::Passed)
                                 {
                                     SkipShared();
                                 }
                             },
                             std::move(nonViewers));
}

// The walker's members that did not see the playing cutscene from its start: their game was not in
// the level yet (loading it, or not admitted) when it started, so it does not play there. It is not
// theirs to skip: they neither see its skip vote nor count in it (the others' vote decides). A
// member in the level then sees it, with a truck or without one (waiting for a place, destroyed and
// watching a teammate), and votes. No start noted (it started before this game hosted): no member
// saw it.
std::vector<PlayerId> ServerCinematicsManager::FindNonViewers(const StoryWalker& walker) const
{
    std::vector<PlayerId> nonViewers;
    for (const PlayerId memberId : walker.GetMembers())
    {
        const bool viewer = viewers && std::ranges::find(*viewers, memberId) != viewers->end();
        if (!viewer)
        {
            nonViewers.push_back(memberId);
        }
    }
    return nonViewers;
}

void ServerCinematicsManager::SkipShared()
{
    // its Skipped tells the clients; a cutscene that ended here meanwhile: told now (theirs may
    // still play)
    skipStarted = EngineGame::SkipCinematic();
    if (!skipStarted)
    {
        Log::Write("cinematic: no cutscene to skip here; every client skips its own");
        serverSession.SendSceneEvent(MakeSkipped());
    }
}

void ServerCinematicsManager::HideOtherTrucks()
{
    PlayerId tellerId = NetworkProtocol::UnassignedPlayerId;
    if (telling)
    {
        tellerId = telling->playerId;
    }
    else if (!storyManager->GetCaravans().empty())
    {
        tellerId = storyManager->GetCaravans().front()->GetStoryTeller();  // the game's player truck here plays it
    }
    // every player, also one whose truck is not there yet (placed during the cutscene: OnTruckAdded)
    std::vector<PlayerId> hidden;
    for (const PlayerId playerId : session.GetPlayerIds())
    {
        if (playerId != tellerId)
        {
            hidden.push_back(playerId);
        }
    }
    if (hidden.size() > NetworkProtocol::MaximumCaravanMembers)
    {
        hidden.resize(NetworkProtocol::MaximumCaravanMembers);
    }
    Log::Write("cinematic: {} truck(s) hidden while player {} tells the cutscene", hidden.size(), tellerId);
    SetHiddenTrucks(hidden);
    othersHidden = true;
    SceneEvents::CinematicTrucks sceneEvent;
    sceneEvent.hiddenTrucks.assign(hidden.begin(), hidden.end());
    serverSession.SendSceneEvent(sceneEvent);
}

void ServerCinematicsManager::ShowTrucks()
{
    if (!othersHidden)
    {
        return;  // none hidden (keep, or the cutscene started before the players met)
    }
    Log::Write("cinematic: every truck shown again");
    othersHidden = false;
    if (trucksShown)
    {
        trucksShown(hiddenPlayerIds);
    }
    SetHiddenTrucks({});
    SceneEvents::CinematicTrucks sceneEvent;
    serverSession.SendSceneEvent(sceneEvent);
}
