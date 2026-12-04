// ServerDialogsManager.h
//
// The server's talks (DialogsManager). It decides a talk's content with its game's own pickers
// (EngineNpc::GetDialogHello, GetDialogAnswer, GetDialogReplies, GetDialogJobLine; no talk window
// there), the conditions about the player asked about the speaker (its truck and money,
// PlayerStateFunction), and runs every line's and pick's result in its game (EngineNpc::
// RunDialogReplyResult). The talk window's own calls do nothing there, but what they asked tells it:
// the job list shown (a job talk), the job taken (its game takes it for the speaker's walker,
// JobTakeFunction), the talk ended. The kind shows once the first line's result ran, before anybody is
// told of the talk; a story talk whose later line lists the jobs becomes a job talk then, and the
// members' windows close. The speaker's and the members' games get the content in its scene events
// (SceneDialogLine Start, Line: the npc's line, the replies offered after it, the job list's lines;
// after the story changes the results made).
// It is no player: the talks the level's scripts start in its game go to the story teller of its caravan
// (SceneDialogLine Open), whose game asks for it and opens it as the scripts do.

#pragma once

#include "multiplayer/DialogReplies.h"
#include "multiplayer/DialogsManager.h"
#include "network/packets/SceneEventPackets.h"
#include "server/ServerSession.h"

#include <cstdint>
#include <map>
#include <string_view>
#include <vector>

class ServerDialogsManager final : public DialogsManager
{
public:
    // A member's talk has new lines (made outside a reply's result, or once the result ran): the story changes
    // they made go to the clients, then the lines (SendLines).
    using LinesChangedHandler = std::function<void()>;
    // A member started (true) or ended (false) a story talk for its walker.
    using TalkHandler = std::function<void(PlayerId speakerId, bool talking)>;
    // That player's truck and money in its game, for the conditions about the player.
    using PlayerStateFunction = std::function<EngineNpc::DialogPlayer(PlayerId playerId)>;
    // Its game takes the job (its object id) for that player's walker; false: not taken.
    using JobTakeFunction = std::function<bool(PlayerId playerId, std::int32_t serverQuestId)>;
    // That player's truck is in that town (ServerTownsManager::IsInTown).
    using InTownFunction = std::function<bool(PlayerId playerId, const std::string& townName)>;

    explicit ServerDialogsManager(ServerSession& session) : DialogsManager(session), serverSession(session) {}

    void SetTalkHandler(TalkHandler handler) { talkHandler = std::move(handler); }
    void SetPlayerStateFunction(PlayerStateFunction function) { playerState = std::move(function); }
    void SetJobTakeFunction(JobTakeFunction take) { jobTake = std::move(take); }
    void SetLinesChangedHandler(LinesChangedHandler handler) { linesChangedHandler = std::move(handler); }
    // A talk with an npc of a town is the town's: only a player whose truck is in that town starts one (but for a talk
    // the level's scripts opened for the story teller).
    void SetInTownFunction(InTownFunction function) { inTown = std::move(function); }
    // The player talks with an npc now (its talk's results run here for it).
    bool HasTalk(PlayerId playerId) const { return serverTalks.contains(playerId); }

    // From the lines changed handler, after the story's changes were sent (a line goes after what it changed): the
    // lines of the talks since the last call to the clients they are for.
    void SendLines();
    // That player left the session: its talk ends.
    void ForgetPlayer(PlayerId playerId);
    // That player's truck left the town it was in: its talk ends, as the game's town exit closes the talk window.
    // True when that was a story talk: its result took the truck out (a player cannot leave a town during a talk).
    bool OnTownLeft(PlayerId playerId);

    void ForgetAll() override;

private:
    // a talk it decides, by its speaker
    struct ServerTalk
    {
        PlayerId speakerId = NetworkProtocol::UnassignedPlayerId;
        std::string npcName;
        int npcObjectId = -1;
        bool job = false;            // a job talk (else a story talk)
        std::string npcLine;         // the npc's last line (empty: none)
        std::vector<std::string> replies;          // offered after it
        std::vector<SceneDialogJobLine> jobLines;  // the job list's lines
        std::int32_t currentJob = -1;  // the job of the last job line picked (the "yes" takes it)
        std::vector<PlayerId> busyMembers;  // the walker's other members told the npc talks (Busy)
    };
    // a line and the clients it goes to
    struct RelayedLine
    {
        SceneDialogLine line;
        PlayerId only = NetworkProtocol::UnassignedPlayerId;    // just this client
        PlayerId except = NetworkProtocol::UnassignedPlayerId;  // every client but this one
    };

    void StartRole() override;
    bool DecideStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin) override;
    PlayerId FindStoryTeller() const;
    // a client's request, as it arrives
    void AnswerRequest(const ReceivedDialogRequest& received);
    void StartServerTalk(const ReceivedDialogRequest& received, NetworkProtocol::Dialog& answer);
    bool TakeServerPick(const ReceivedDialogRequest& received);
    // the reply's result in its game for the speaker (EngineProtocolDialogEffect bits)
    std::int32_t RunServerResult(PlayerId speakerId, const EngineNpc& npc, const std::string& replyName);
    // the replies after the talk's npc line and, with the job list shown, its lines
    void FillChoices(ServerTalk& talk, const EngineNpc& npc, std::int32_t effects, const EngineNpc::DialogPlayer& player) const;
    void TakeTalkJob(const ServerTalk& talk);
    void TurnIntoJobTalk(ServerTalk& talk);
    // that player's talk ends (its end, a new talk of its own); false: it had none
    // tellSpeaker: the host ends it, not the speaker's game (which ends its own talk itself and is not told
    // otherwise)
    bool EndServerTalk(PlayerId playerId, std::string_view reason, bool tellSpeaker = false);
    // the job talks of the walker's members end (a story talk of the walker starts)
    void EndJobTalks(const StoryWalker& story);
    // the talk's npc talks with its speaker (the walker's other members told), or no more
    void RelayNpcBusy(ServerTalk& talk);
    void RelayNpcFree(const ServerTalk& talk);
    EngineNpc::DialogPlayer GetPlayerState(PlayerId playerId) const;
    void RelayContent(SceneDialogLine::Action action, const ServerTalk& talk, const std::string& pick);
    void Relay(const RelayedLine& relayed);
    void ReportLinesChanged();

    ServerSession& serverSession;
    LinesChangedHandler linesChangedHandler;
    TalkHandler talkHandler;
    PlayerStateFunction playerState;
    JobTakeFunction jobTake;
    InTownFunction inTown;
    std::map<PlayerId, ServerTalk> serverTalks;
    std::map<PlayerId, std::string> scriptTalks;  // the npc a script's talk was opened with for that story teller
    std::vector<RelayedLine> relayedLines;  // made since the last SendLines
};
