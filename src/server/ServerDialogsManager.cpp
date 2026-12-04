// ServerDialogsManager.cpp

#include "server/ServerDialogsManager.h"

#include "EngineProtocol.h"
#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "ui/ChatWindow.h"
#include "objects/EngineDynamicQuests.h"
#include "objects/EngineNpc.h"
#include "objects/EngineObject.h"
#include "objects/EngineTexts.h"
#include "objects/EngineTown.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <format>
#include <utility>

namespace
{
    // The town the npc is in (its nearest parent that is a town); empty: none (an npc out in the level).
    std::string FindNpcTown(const EngineNpc& npc)
    {
        for (int parentId = npc.GetParentId(); parentId >= 0;)
        {
            if (const EngineTown* const town = EngineTown::Find(parentId))
            {
                return std::string(town->GetName());
            }
            const EngineObject* const parent = EngineObject::Find(parentId);
            parentId = parent != nullptr ? parent->GetParentId() : -1;
        }
        return {};
    }

    // The jobs the npc's job list lists: the jobs not taken of the town (or other parent) it is in,
    // the nearest parent that has any (a town offers one at a time).
    std::vector<int> FindTownJobs(const EngineNpc& npc)
    {
        const std::vector<DynamicQuest> jobs = EngineDynamicQuests::GetAll();
        for (int parentId = npc.GetParentId(); parentId >= 0;)
        {
            std::vector<int> found;
            for (const DynamicQuest& job : jobs)
            {
                if (job.hirerId == parentId && job.status == DynamicQuest::Status::NotTaken)
                {
                    found.push_back(job.id);
                }
            }
            if (!found.empty())
            {
                return found;
            }
            const EngineObject* const parent = EngineObject::Find(parentId);
            parentId = parent != nullptr ? parent->GetParentId() : -1;
        }
        return {};
    }
}

void ServerDialogsManager::StartRole()
{
    serverSession.SetDialogRequestHandler([this](const ReceivedDialogRequest& received) { AnswerRequest(received); });
}

void ServerDialogsManager::ForgetAll()
{
    serverTalks.clear();
    relayedLines.clear();
    scriptTalks.clear();
    DialogsManager::ForgetAll();
}

// The server is no player: a talk its own game opens (a script's, a quest's or a job's arrival at its npc) goes to
// the caravan's story teller (SceneDialogLine::Open), whose game asks for it as a click does.
bool ServerDialogsManager::DecideStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin)
{
    if (!session.IsStarted())
    {
        return true;  // a game of its own
    }
    const std::string npcName = GetNpcName(npcObjectId);
    const PlayerId teller = FindStoryTeller();
    SceneEvents::DialogLine open;
    open.dialogLine = {SceneDialogLine::Action::Open, teller, npcName, {}, -1};
    if (origin != EngineProtocolNpcTalkOrigin_Click && teller != NetworkProtocol::UnassignedPlayerId &&
        serverSession.SendSceneEventTo(teller, open))
    {
        scriptTalks[teller] = npcName;  // its game asks for it wherever its truck is
        Log::Write("dialogs: the talk with '{}' goes to the story teller, player {} (the host is no player)", npcName,
                   teller);
    }
    else
    {
        Log::Write("dialogs: the talk with '{}' is not opened (the host is no player)", npcName);
    }
    return false;
}

// The story teller of the level's story (the caravan's); none without a caravan.
PlayerId ServerDialogsManager::FindStoryTeller() const
{
    const auto& caravans = storyManager->GetCaravans();
    return caravans.empty() ? NetworkProtocol::UnassignedPlayerId : caravans.front()->GetStoryTeller();
}

void ServerDialogsManager::AnswerRequest(const ReceivedDialogRequest& received)
{
    NetworkProtocol::Dialog answer;
    switch (received.request.action)
    {
    case NetworkProtocol::DialogAction::End:
        answer.action = NetworkProtocol::DialogAction::Ended;
        EndServerTalk(received.playerId, "its end");
        break;
    case NetworkProtocol::DialogAction::Hover:
    {
        answer.action = NetworkProtocol::DialogAction::Hovered;
        const auto talk = serverTalks.find(received.playerId);
        if (talk != serverTalks.end() && !talk->second.job)
        {
            Relay({{SceneDialogLine::Action::Hover, received.playerId, talk->second.npcName, received.request.replyName,
                    received.request.replyIndex},
                   NetworkProtocol::UnassignedPlayerId,
                   received.playerId});
        }
        break;
    }
    case NetworkProtocol::DialogAction::Reply:
        answer = received.request;
        answer.action = TakeServerPick(received) ? NetworkProtocol::DialogAction::Replied
                                               : NetworkProtocol::DialogAction::Refused;
        answer.speakerId = received.playerId;
        break;
    default:
        StartServerTalk(received, answer);
        break;
    }
    serverSession.AnswerDialog(received.playerId, received.sequence, answer);
}

// A player's talk starts unless a story talk of its walker goes on: its first line as the host's
// game picks it for that player, that line's result run here, its kind by what the result asked
// (the job list: a job talk), then the replies after it; the content goes to the speaker (and to
// the walker's other members for a story talk, which also ends their job talks).
void ServerDialogsManager::StartServerTalk(const ReceivedDialogRequest& received, NetworkProtocol::Dialog& answer)
{
    const PlayerId playerId = received.playerId;
    const std::string& npcName = received.request.npcName;
    answer.action = NetworkProtocol::DialogAction::Refused;
    answer.speakerId = playerId;
    EndServerTalk(playerId, "a new talk of its own");  // one whose end was lost
    StoryWalker* const story = storyManager->FindStory(playerId);
    const PlayerId storySpeaker = story != nullptr ? story->GetSpeaker() : NetworkProtocol::UnassignedPlayerId;
    if (storySpeaker != NetworkProtocol::UnassignedPlayerId && storySpeaker != playerId)
    {
        answer.speakerId = storySpeaker;
        Log::Write("dialogs: player {} may not talk with '{}' (player {} tells a story talk)", playerId, npcName,
                   storySpeaker);
        return;
    }
    // an npc talks with one member of a walker at a time; its button is greyed in the others' bars,
    // so this click crossed its Busy: refused without the busy popup (speakerId the asker)
    const auto npcTalk = std::ranges::find_if(serverTalks, [&npcName, story](const auto& entry)
                                              { return entry.second.npcName == npcName && story != nullptr &&
                                                       story->IsMember(entry.first); });
    if (npcTalk != serverTalks.end())
    {
        Log::Write("dialogs: player {} may not talk with '{}' (it talks with player {})", playerId, npcName,
                   npcTalk->first);
        return;
    }
    const EngineNpc* const npc = FindNpc(npcName);
    if (npc == nullptr)
    {
        Log::Write("dialogs: player {} may not talk with '{}' (no such npc here)", playerId, npcName);
        return;
    }
    // a town's npc talks with the trucks in its town (its bar's buttons), and with the story teller when a script
    // opened the talk
    const auto scriptTalk = scriptTalks.find(playerId);
    const bool opened = scriptTalk != scriptTalks.end() && scriptTalk->second == npcName;
    if (opened)
    {
        scriptTalks.erase(scriptTalk);
    }
    if (const std::string npcTown = FindNpcTown(*npc); !opened && !npcTown.empty() && inTown && !inTown(playerId, npcTown))
    {
        Log::Write("dialogs: player {} may not talk with '{}' (its truck is not in '{}')", playerId, npcName, npcTown);
        return;
    }
    ServerTalk talk;
    talk.speakerId = playerId;
    talk.npcName = npcName;
    talk.npcObjectId = npc->GetId();
    const EngineNpc::DialogPlayer player = GetPlayerState(playerId);
    talk.npcLine = npc->GetDialogHello(player);
    if (talk.npcLine.empty())
    {
        Log::Write("dialogs: player {} may not talk with '{}' (it has no line to say)", playerId, npcName);
        return;
    }
    const std::int32_t effects = RunServerResult(playerId, *npc, talk.npcLine);
    talk.job = (effects & EngineProtocolDialogEffect_JobsShown) != 0;
    FillChoices(talk, *npc, effects, player);
    if (!talk.job)
    {
        if (story != nullptr)
        {
            story->StartDialog(playerId, npcName);
            EndJobTalks(*story);
        }
        if (talkHandler)
        {
            talkHandler(playerId, true);
        }
    }
    answer.action = NetworkProtocol::DialogAction::Granted;
    Log::Write("dialogs: player {} talks with '{}' (a {} talk): '{}', {} reply(s), {} job line(s)", playerId, npcName,
               DescribeKind(talk.job), talk.npcLine, talk.replies.size(), talk.jobLines.size());
    RelayContent(SceneDialogLine::Action::Start, talk, {});
    RelayNpcBusy(talk);
    serverTalks[playerId] = std::move(talk);
}

// A pick of an offered reply (or job line): its result run here, the npc's answer as the host's game
// picks it, that line's result, the replies after it; false: not offered, no such talk or npc.
bool ServerDialogsManager::TakeServerPick(const ReceivedDialogRequest& received)
{
    const PlayerId playerId = received.playerId;
    const std::string& pick = received.request.replyName;
    const auto found = serverTalks.find(playerId);
    if (found == serverTalks.end())
    {
        Log::Write("dialogs: player {}'s pick '{}' not taken (it has no talk)", playerId, pick);
        return false;
    }
    ServerTalk& talk = found->second;
    const auto jobLine = std::ranges::find(talk.jobLines, pick, &SceneDialogJobLine::replyName);
    if (std::ranges::find(talk.replies, pick) == talk.replies.end() && jobLine == talk.jobLines.end())
    {
        Log::Write("dialogs: player {}'s pick '{}' not taken (not offered in its talk with '{}')", playerId, pick,
                   talk.npcName);
        return false;
    }
    const EngineNpc* const npc = EngineNpc::Find(talk.npcObjectId);
    if (npc == nullptr)
    {
        Log::Write("dialogs: player {}'s pick '{}' not taken (npc '{}' is gone)", playerId, pick, talk.npcName);
        return false;
    }
    if (jobLine != talk.jobLines.end())
    {
        talk.currentJob = jobLine->serverQuestId;  // the conversation's job from now on
    }
    const EngineNpc::DialogPlayer player = GetPlayerState(playerId);
    std::int32_t effects = RunServerResult(playerId, *npc, pick);
    if ((effects & EngineProtocolDialogEffect_JobTaken) != 0)
    {
        TakeTalkJob(talk);
    }
    talk.npcLine = (effects & EngineProtocolDialogEffect_Ended) != 0 ? std::string()
                                                                      : npc->GetDialogAnswer(pick.c_str(), player);
    if (!talk.npcLine.empty())
    {
        const std::int32_t lineEffects = RunServerResult(playerId, *npc, talk.npcLine);
        if ((lineEffects & EngineProtocolDialogEffect_JobTaken) != 0)
        {
            TakeTalkJob(talk);
        }
        effects |= lineEffects;
    }
    if ((effects & EngineProtocolDialogEffect_JobsShown) != 0 && !talk.job)
    {
        TurnIntoJobTalk(talk);
    }
    FillChoices(talk, *npc, effects, player);
    Log::Write("dialogs: player {} picked '{}' with '{}': '{}', {} reply(s), {} job line(s)", playerId, pick,
               talk.npcName, talk.npcLine.empty() ? "(no answer)" : talk.npcLine, talk.replies.size(),
               talk.jobLines.size());
    RelayContent(SceneDialogLine::Action::Line, talk, pick);
    return true;
}

std::int32_t ServerDialogsManager::RunServerResult(PlayerId speakerId, const EngineNpc& npc, const std::string& replyName)
{
    const std::optional<DialogReplies::Reply> reply = DialogReplies::Find(replyName);
    if (!reply || !reply->hasResult)
    {
        return 0;
    }
    if (storyScriptObserver)
    {
        storyScriptObserver(speakerId, true);
    }
    std::int32_t effects = 0;
    const bool succeeded = npc.RunDialogReplyResult(replyName.c_str(), effects);
    if (storyScriptObserver)
    {
        storyScriptObserver(speakerId, false);
    }
    if (!succeeded)
    {
        Log::Write("dialogs: the result of '{}' (player {}'s talk) failed; the game's log has the error", replyName,
                   speakerId);
    }
    return effects;
}

void ServerDialogsManager::FillChoices(ServerTalk& talk, const EngineNpc& npc, std::int32_t effects,
                                 const EngineNpc::DialogPlayer& player) const
{
    talk.replies = talk.npcLine.empty() ? std::vector<std::string>() : npc.GetDialogReplies(talk.npcLine.c_str(), player);
    if (talk.replies.size() > NetworkProtocol::MaximumDialogReplies)
    {
        talk.replies.resize(NetworkProtocol::MaximumDialogReplies);
    }
    talk.jobLines.clear();
    if ((effects & EngineProtocolDialogEffect_JobsShown) == 0)
    {
        return;
    }
    for (const int jobId : FindTownJobs(npc))
    {
        std::string replyName = npc.GetDialogJobLine(jobId, player);
        if (!replyName.empty() && talk.jobLines.size() < NetworkProtocol::MaximumDialogJobLines)
        {
            talk.jobLines.push_back({jobId, std::move(replyName)});
        }
    }
}

void ServerDialogsManager::TakeTalkJob(const ServerTalk& talk)
{
    if (talk.currentJob < 0 || !jobTake)
    {
        Log::Write("dialogs: player {}'s talk takes no job (none picked)", talk.speakerId);
        return;
    }
    const bool taken = jobTake(talk.speakerId, talk.currentJob);
    Log::Write("dialogs: player {}'s talk with '{}' {} job {}", talk.speakerId, talk.npcName,
               taken ? "took" : "could not take", talk.currentJob);
}

// A story talk whose line listed the jobs: its speaker's alone from now on, the members' windows close.
void ServerDialogsManager::TurnIntoJobTalk(ServerTalk& talk)
{
    talk.job = true;
    StoryWalker* const story = storyManager->FindStory(talk.speakerId);
    if (story != nullptr && story->GetSpeaker() == talk.speakerId)
    {
        story->EndDialog(talk.speakerId);
    }
    if (talkHandler)
    {
        talkHandler(talk.speakerId, false);
    }
    Relay({{SceneDialogLine::Action::End, talk.speakerId, talk.npcName}, NetworkProtocol::UnassignedPlayerId,
           talk.speakerId});
    Log::Write("dialogs: player {}'s talk with '{}' lists the jobs: a job talk now (the members' windows close)",
               talk.speakerId, talk.npcName);
}

bool ServerDialogsManager::EndServerTalk(PlayerId playerId, std::string_view reason, bool tellSpeaker)
{
    const auto found = serverTalks.find(playerId);
    if (found == serverTalks.end())
    {
        return false;
    }
    const ServerTalk talk = std::move(found->second);
    serverTalks.erase(found);
    if (!talk.job)
    {
        if (StoryWalker* const story = storyManager->FindStory(playerId); story != nullptr)
        {
            story->EndDialog(playerId);
        }
        if (talkHandler)
        {
            talkHandler(playerId, false);
        }
        Relay({{SceneDialogLine::Action::End, playerId, talk.npcName}, NetworkProtocol::UnassignedPlayerId,
               tellSpeaker ? NetworkProtocol::UnassignedPlayerId : playerId});
    }
    else if (tellSpeaker)
    {
        Relay({{SceneDialogLine::Action::End, playerId, talk.npcName}, playerId});
    }
    RelayNpcFree(talk);
    Log::Write("dialogs: player {}'s {} talk with '{}' ended ({})", playerId, DescribeKind(talk.job), talk.npcName, reason);
    return true;
}

void ServerDialogsManager::EndJobTalks(const StoryWalker& story)
{
    for (auto talk = serverTalks.begin(); talk != serverTalks.end();)
    {
        if (!talk->second.job || !story.IsMember(talk->first))
        {
            ++talk;
            continue;
        }
        Relay({{SceneDialogLine::Action::End, talk->first, talk->second.npcName}, talk->first});
        Log::Write("dialogs: player {}'s job talk with '{}' ends (a story talk of its walker starts)", talk->first,
                   talk->second.npcName);
        RelayNpcFree(talk->second);
        talk = serverTalks.erase(talk);
    }
}

// The members told stay the ones told Free: the speaker may be out of the walker by the talk's end.
void ServerDialogsManager::RelayNpcBusy(ServerTalk& talk)
{
    const StoryWalker* const story = storyManager->FindStory(talk.speakerId);
    if (story == nullptr)
    {
        return;
    }
    for (const PlayerId memberId : story->GetMembers())
    {
        if (memberId != talk.speakerId)
        {
            talk.busyMembers.push_back(memberId);
            Relay({{SceneDialogLine::Action::Busy, talk.speakerId, talk.npcName}, memberId});
        }
    }
}

void ServerDialogsManager::RelayNpcFree(const ServerTalk& talk)
{
    for (const PlayerId memberId : talk.busyMembers)
    {
        Relay({{SceneDialogLine::Action::Free, talk.speakerId, talk.npcName}, memberId});
    }
}

EngineNpc::DialogPlayer ServerDialogsManager::GetPlayerState(PlayerId playerId) const
{
    return playerState ? playerState(playerId) : EngineNpc::DialogPlayer{};
}

// A story talk's content to every client (the speaker's game opens or moves its window, the members'
// follow), a job talk's to its speaker's.
void ServerDialogsManager::RelayContent(SceneDialogLine::Action action, const ServerTalk& talk, const std::string& pick)
{
    SceneDialogLine line{action, talk.speakerId, talk.npcName, pick};
    line.jobTalk = talk.job;
    line.npcLine = talk.npcLine;
    line.replies = talk.replies;
    line.jobLines = talk.jobLines;
    Relay({std::move(line), talk.job ? talk.speakerId : NetworkProtocol::UnassignedPlayerId});
}

void ServerDialogsManager::Relay(const RelayedLine& relayed)
{
    relayedLines.push_back(relayed);
    ReportLinesChanged();
}

void ServerDialogsManager::ReportLinesChanged()
{
    if (linesChangedHandler && !relayedLines.empty())
    {
        linesChangedHandler();
    }
}

void ServerDialogsManager::SendLines()
{
    for (RelayedLine& relayed : std::exchange(relayedLines, {}))
    {
        SceneEvents::DialogLine sceneEvent;
        sceneEvent.dialogLine = std::move(relayed.line);
        if (relayed.only != NetworkProtocol::UnassignedPlayerId)
        {
            serverSession.SendSceneEventTo(relayed.only, sceneEvent);
        }
        else if (relayed.except != NetworkProtocol::UnassignedPlayerId)
        {
            for (const auto& [playerId, player] : session.GetRemotePlayers())
            {
                if (playerId != relayed.except)
                {
                    serverSession.SendSceneEventTo(playerId, sceneEvent);
                }
            }
        }
        else
        {
            serverSession.SendSceneEvent(sceneEvent);
        }
    }
}

void ServerDialogsManager::ForgetPlayer(PlayerId playerId)
{
    if (started)
    {
        EndServerTalk(playerId, "it left");
    }
    scriptTalks.erase(playerId);
}

// A reply's result may take the speaker out of the town (LeaveTown, a town's script): its game closes the talk window
// with the town's panel, not through the talk window's Close, so it tells no end of the talk.
bool ServerDialogsManager::OnTownLeft(PlayerId playerId)
{
    const auto talk = serverTalks.find(playerId);
    const bool storyTalk = started && talk != serverTalks.end() && !talk->second.job;
    if (started)
    {
        // the town's quick leave (a reply's LeaveTown(true)) hides the speaker's talk window without the game's
        // end of the talk: its game learns the end from here
        EndServerTalk(playerId, "its truck left the town", true);
    }
    return storyTalk;
}
