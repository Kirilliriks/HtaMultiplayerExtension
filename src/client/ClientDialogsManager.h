// ClientDialogsManager.h
//
// A client's talks (DialogsManager). The speaker's and the members' games get the content in the
// server's scene events (SceneDialogLine Start, Line) and show it in their own talk window, which takes
// the server's choices instead of its own (EngineNpc::SetDialogSelection: no condition runs there). A
// click on a reply goes to the server (DialogPickEvent blocked, Reply) and the window moves on with the
// server's next content (EngineNpc::PickDialogReply, PickDialogJobReply about this game's copy of the
// job, LocalJobFunction). Each game runs the results for what its player sees (the conversation's end,
// leaving the town, the fading messages, the job list's lines); the story changes they make there stay
// blocked (the server's come).
//
// It opens a talk only with the server's content for it: a click asks the server (Start); the talks the
// level's scripts start are the server's, which gives each to the story teller of its caravan
// (SceneDialogLine Open), whose game asks for it and opens it as the scripts do (EngineNpc::ShowTalk). A
// script that its game runs as on the server opens nothing here.
//
// Members' view: Window (the member's game opens the same conversation, as the scripts'
// StartConversation does, which pauses it; its own clicks and results do nothing; it follows the
// speaker's picks, and the reply line under the speaker's mouse or selected by its number key shows
// in the game's hover colour) or Chat (the lines as chat lines, also when the window cannot open).
//
// A number key picks a reply at once in the game, before any member saw which: while other members
// listen, the story teller's first press of a number selects that line (the hover colour here, named
// to the members as the mouse is), the same number again picks it; the mouse over a line ends the
// selection. Each member sees its part in the talk window (DialogRoleView): story teller or
// listener; in its own job talk, that the talk is its own.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/DialogReplies.h"
#include "multiplayer/DialogsManager.h"
#include "network/packets/SceneEventPackets.h"
#include "ui/DialogRoleView.h"

#include <cstdint>
#include <map>
#include <random>
#include <string>
#include <string_view>
#include <vector>

class ClientDialogsManager final : public DialogsManager
{
public:
    static constexpr const char* BusyLineIdPrefix = "ep_mp_BusyLine";  // ep_mp_BusyLine1, ep_mp_BusyLine2, ...
    static constexpr const char* BusyTextId = "ep_mp_Busy";            // "%1s Only story-teller can ..."
    static constexpr std::size_t ChatLineLength = 110;  // a chat line's text at most (a longer one goes on)

    // How this game shows another member's talk.
    enum class View
    {
        Window,  // the same conversation opens here and follows the speaker
        Chat,    // its lines come as chat lines
    };

    // This game's copy of the server's job (-1: none here).
    using LocalJobFunction = std::function<int(std::int32_t serverQuestId)>;

    explicit ClientDialogsManager(ClientSession& session) : DialogsManager(session), clientSession(session) {}

    // A talk's window closed in this game (its own talk, or another member's seen here).
    void SetTalkEndedHandler(std::function<void()> handler) { talkEndedHandler = std::move(handler); }
    void SetLocalJobFunction(LocalJobFunction local) { localJob = std::move(local); }
    // whether this player's truck is in a town now (its town window's pages are its own)
    void SetInTownFunction(std::function<bool()> inTown) { isInTown = std::move(inTown); }
    // Outside a town, the windows a talk window cannot open over closed first (see the .cpp).
    void CloseWindowsBeforeTalk() const;
    bool IsTalkOpenHere() const override { return viewing || IsOwnTalkOpen(); }

    // A line of a talk (the server's scene events, in their order): this player's own talk's content, or another
    // member's talk to show.
    void ShowLine(const SceneDialogLine& line);

    void ForgetAll() override;

    // The popup's text: the busy line lineId's text (none: empty) and BusyTextId's, '%' left out.
    static std::string MakeBusyText(const std::string& lineId);
    // How many busy lines the texts have: ep_mp_BusyLine1 .. ep_mp_BusyLine<count>.
    static std::size_t CountBusyLines();
    // A chat line's text in parts of at most ChatLineLength (cut at spaces where it can), without
    // the fading messages' '@' and '%'.
    static std::vector<std::string> SplitChatText(std::string_view text);

private:
    void StartRole() override;
    void OnStarted() override;
    bool DecideStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin) override;
    bool DecideClientStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin);
    // a talk asked for as a click asks and opened with the server's content as the scripts open it (why: the log)
    void AskOpenedTalk(const std::string& npcName, std::string_view why);
    bool ObserveReply(int npcObjectId, const char* replyName, bool before);
    bool DecidePick(const char* replyName);
    bool DecideHover(const char* replyName, int index, bool entered);
    bool DecideKey(const char* replyName, int index);
    // The speaker's own story talk names the reply line under its mouse or selected by a key (none:
    // index -1) to the members.
    void NameHover(const std::string& replyName, int index);
    void ClearKeySelection();
    DialogRoleView::State GetRole() const;
    // A talk with an npc ended here (its window closed, or a new one could not start).
    void OnTalkEnded();
    // A top window was shown or hidden: a seen talk's window comes over it again (at the start of
    // the next frame, outside the window's own change).
    void OnWindowsChanged();
    // a request to the server, as its event makes it (a disconnected client talks on its own)
    void SendRequest(const NetworkProtocol::Dialog& request);
    // the server's answer, as it arrives
    void TakeAnswer(const DialogAnswer& answer);
    void ShowOwnLine(const SceneDialogLine& line);
    void ShowBusy(PlayerId speakerId);
    // the npc's talk button in the town bar greyed while it talks with another member
    void SetNpcBusy(const std::string& npcName, bool busy);
    // the talk window with the npc of this id takes the line's content (its own choices for that npc)
    void Select(int npcObjectId, const SceneDialogLine& line) const;
    void CloseOwnTalk();
    bool IsOwnTalkOpen() const;
    bool OpenView(const std::string& npcName);
    void KeepViewShown();
    bool KeepTalkWindowShown(const std::string& whose, bool& fronted);
    void CloseView();
    bool CloseHelpBeforeTalk(const std::string& npcName);
    void HideTalkWindow(const std::string& npcName);
    void RestorePanelPage();
    void ScheduleRestorePanelPage();
    void ShowHover(const std::string& replyName, int replyIndex);
    void ShowChat(std::string_view name, std::string_view text);
    void ShowChatReply(std::string_view name, const std::string& replyName);

    ClientSession& clientSession;
    View view = View::Window;
    DialogRoleView roleView;
    EngineProtocolScheduler::Handle keepViewTask = 0;  // OnWindowsChanged's
    EngineProtocolScheduler::Handle restorePageTask = 0;  // ScheduleRestorePanelPage's
    std::function<void()> talkEndedHandler;
    bool panelPageChanged = false;  // the panel opened a page since the talk's window was last looked at
    LocalJobFunction localJob;
    std::minstd_rand random{std::random_device{}()};
    int askedNpcId = -1;        // the npc whose talk waits for the server's content (-1: none)
    std::string askedNpcName;
    bool askedByServer = false;   // the asked talk is the server's (a script's), not a click: opened as the scripts do
    bool talking = false;       // its own talk is open, with the server's content
    std::string talkingNpcName;
    int talkingNpcId = -1;
    bool ownJobTalk = false;    // its own talk is a job talk (nobody sees it)
    std::vector<SceneDialogJobLine> ownJobLines;  // the job lines its talk offers now
    std::string pendingPick;    // a pick of its own talk that waits for the server's content
    std::map<std::string, int, std::less<>> busyNpcIds;  // npcs talking with another member, greyed (name: object id)
    // a member's talk this game sees
    PlayerId viewSpeakerId = NetworkProtocol::UnassignedPlayerId;  // none: no talk is seen
    std::string viewNpcName;
    bool viewing = false;      // its conversation is open here (window view)
    bool viewOpening = false;  // the conversation is being opened (its start is let through)
    // the npc of a seen talk that ended while its window was on its way to the panel: that window
    // closes as it arrives. Empty: none.
    std::string viewClosingNpcName;
    int viewReopenings = 0;    // the seen conversation opened again since its start (KeepViewShown)
    bool viewFronted = false;  // its window was put over the others since its start (logged once)
    int viewPanelPage = -1;    // the town panel's page before the seen talk opened in it (-1: not in a town)
    bool panelRestorePending = false;  // the seen talk ended: its page once its window is gone
    std::function<bool()> isInTown;
    bool ownTalkFronted = false;  // the same for this player's own talk
    std::string viewHoverName;  // the speaker's reply line shown hovered here (viewHoverIndex -1: none)
    int viewHoverIndex = -1;
    // the own talk's reply line a number key selected, its second press picks it (-1: none)
    std::string keySelectedName;
    int keySelectedIndex = -1;
};
