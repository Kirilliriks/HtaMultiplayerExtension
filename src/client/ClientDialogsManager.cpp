// ClientDialogsManager.cpp

#include "client/ClientDialogsManager.h"

#include "EngineProtocol.h"
#include "listeners/SceneListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "ui/ChatWindow.h"
#include "objects/EngineDynamicQuests.h"
#include "objects/EngineNpc.h"
#include "objects/EngineObject.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <format>
#include <utility>

namespace
{
    // "TalkWithNpcDlg (id 23) < MainGameInterface (id 155, shown) < (root)": the window and its
    // parents up to the root window; "shown" is a top window's (a child of the root window).
    [[maybe_unused]] std::string DescribeWindowChain(const EngineWindow* window)
    {
        std::string text;
        constexpr int MaximumDepth = 16;
        for (int depth = 0; window != nullptr && depth < MaximumDepth; ++depth)
        {
            const int windowId = window->GetWindowId();
            text += std::format("{}{} (id {}{})", text.empty() ? "" : " < ", window->GetName(), windowId,
                                EngineUserInterface::IsWindowShown(windowId) ? ", shown" : "");
            window = window->GetParent();
        }
        return text + " < (none)";
    }

    // The talk window has its flag shown but is not under the root window, the one window of its
    // parents without an id: the talk's start leaves the window to the game's panel, which takes it
    // in as its page some frames later.
    bool IsTalkWindowOnItsWay()
    {
        const EngineWindow* window = EngineNpc::GetTalkWindow();
        if (window == nullptr || !EngineNpc::IsTalkWindowShown())
        {
            return false;
        }
        constexpr int MaximumDepth = 16;
        for (int depth = 0; depth < MaximumDepth && window->GetParent() != nullptr; ++depth)
        {
            window = window->GetParent();
        }
        return window->GetWindowId() >= 0;
    }
}

void ClientDialogsManager::StartRole()
{
    clientSession.SetDialogAnswerHandler([this](const DialogAnswer& answer) { TakeAnswer(answer); });
    listener.SetEndHandler([this](int) { OnTalkEnded(); });
    EngineNpc::SetDisabledTalkButtonPane("PaneMpBtnGray1");
    listener.SetWindowsHandler([this] { OnWindowsChanged(); });
    listener.SetWindowToFrontHandler([this] {
        if (!viewClosingNpcName.empty())
        {
            OnWindowsChanged();
        }
    });
    listener.SetPanelPageHandler([this]
    {
        panelPageChanged = true;
        OnWindowsChanged();
    });
    listener.SetReplyObserver([this](int npcObjectId, const char* replyName, bool before)
                              { return ObserveReply(npcObjectId, replyName, before); });
    listener.SetPickDecision([this](int, const char* replyName) { return DecidePick(replyName); });
    listener.SetHoverDecision([this](const char* replyName, int index, bool entered)
                              { return DecideHover(replyName, index, entered); });
    listener.SetKeyDecision([this](const char* replyName, int index) { return DecideKey(replyName, index); });
}

void ClientDialogsManager::OnStarted()
{
    if (!listener.CanDecidePicks())
    {
        Log::Write("dialogs: a click on a reply cannot wait for the host (no DialogPickEvent in this EngineProtocol)");
        view = View::Chat;
    }
    if (!listener.CanDecideHover())
    {
        Log::Write("dialogs: a seen talk does not show the speaker's mouse (no DialogReplyHoverEvent in this EngineProtocol)");
    }
    if (!listener.CanDecideKeys())
    {
        Log::Write("dialogs: a number key picks a reply at once (no DialogReplyKeyEvent in this EngineProtocol)");
    }
    roleView.Start(EngineProtocol::GetDataDirectory(), [this] { return GetRole(); });
}

void ClientDialogsManager::ForgetAll()
{
    askedNpcId = -1;
    askedNpcName.clear();
    askedByServer = false;
    talking = false;
    talkingNpcName.clear();
    talkingNpcId = -1;
    ownJobTalk = false;
    ownJobLines.clear();
    pendingPick.clear();
    for (const auto& [npcName, npcId] : std::exchange(busyNpcIds, {}))
    {
        EngineNpc::SetTalkButtonEnabled(npcId, true);  // by the id greyed: the next level gives it out again
    }
    viewSpeakerId = NetworkProtocol::UnassignedPlayerId;
    viewNpcName.clear();
    viewing = false;
    viewOpening = false;
    viewClosingNpcName.clear();
    viewPanelPage = -1;
    panelRestorePending = false;
    viewHoverName.clear();
    viewHoverIndex = -1;
    keySelectedName.clear();
    keySelectedIndex = -1;
    if (started)
    {
        EngineNpc::ClearDialogSelection();
    }
    DialogsManager::ForgetAll();
}

// Only the server opens a talk: this game asks for one and opens it with the server's content.
bool ClientDialogsManager::DecideStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin)
{
    viewClosingNpcName.clear();  // the talk window that comes next is this talk's
    if (!session.IsStarted() || viewOpening)
    {
        return true;  // a game of its own, or another member's conversation opened here
    }
    return DecideClientStart(npcObjectId, origin);
}

std::string ClientDialogsManager::MakeBusyText(const std::string& lineId)
{
    std::string text = EngineTexts::Format(BusyTextId, {lineId.empty() ? std::string() : EngineTexts::Get(lineId)});
    std::erase(text, '%');  // the fading message's text is a format
    const std::size_t first = text.find_first_not_of(' ');
    return first == std::string::npos ? std::string() : text.substr(first);
}

std::size_t ClientDialogsManager::CountBusyLines()
{
    std::size_t count = 0;
    while (EngineTexts::Has(std::format("{}{}", BusyLineIdPrefix, count + 1)))
    {
        ++count;
    }
    return count;
}

std::vector<std::string> ClientDialogsManager::SplitChatText(std::string_view text)
{
    std::string rest;
    for (const char character : text)
    {
        if (character != '@' && character != '%')
        {
            rest += character == '\n' || character == '\r' || character == '\t' ? ' ' : character;
        }
    }
    std::vector<std::string> parts;
    while (true)
    {
        const std::size_t first = rest.find_first_not_of(' ');
        if (first == std::string::npos)
        {
            break;
        }
        rest.erase(0, first);
        if (rest.size() <= ChatLineLength)
        {
            parts.push_back(rest.substr(0, rest.find_last_not_of(' ') + 1));
            break;
        }
        std::size_t cut = rest.rfind(' ', ChatLineLength);
        if (cut == std::string::npos || cut == 0)
        {
            cut = ChatLineLength;  // one long word
        }
        parts.push_back(rest.substr(0, rest.find_last_not_of(' ', cut - 1) + 1));
        rest.erase(0, cut);
    }
    return parts;
}

void ClientDialogsManager::OnTalkEnded()
{
    if (!started)
    {
        return;
    }
    if (talkEndedHandler)
    {
        talkEndedHandler();
    }
    if (viewing)
    {
        viewing = false;  // the seen conversation closed here (or could not open): the lines come as chat lines
        EngineNpc::ClearDialogSelection();
        Log::Write("dialogs: the conversation of player {} with '{}' is closed here", viewSpeakerId, viewNpcName);
    }
    if (panelRestorePending)
    {
        ScheduleRestorePanelPage();  // the seen talk's end closed it here
    }
    if (!session.IsStarted())
    {
        return;  // the host has no talk of its own (DecideStart)
    }
    if (talking)
    {
        talking = false;
        pendingPick.clear();
        EngineNpc::ClearDialogSelection();
        SendRequest({NetworkProtocol::DialogAction::End, talkingNpcName, {}});
    }
}

void ClientDialogsManager::OnWindowsChanged()
{
    if (!started || scheduler->IsScheduled(keepViewTask))
    {
        return;
    }
    keepViewTask = scheduler->RunNextFrame([this] {
        if (!viewClosingNpcName.empty())
        {
            if (!IsTalkWindowOnItsWay() && !EngineUserInterface::IsHelpWindowShown())
            {
                Log::Write("dialogs: the window of the ended talk with '{}' is closed", viewClosingNpcName);
                HideTalkWindow(std::exchange(viewClosingNpcName, {}));
            }
        }
        else if (viewing)
        {
            KeepViewShown();
        }
        else if (IsOwnTalkOpen() && EngineNpc::GetTalkWindow() != nullptr)
        {
#ifdef MULTIPLAYER_EXTENSION_DEBUG
            Log::Write("diagnostic: this player's talk: its window {}, its flag {}",
                       DescribeWindowChain(EngineNpc::GetTalkWindow()), EngineNpc::IsTalkWindowShown() ? "shown" : "hidden");
#endif
            KeepTalkWindowShown("this player's talk with '" + talkingNpcName + "'", ownTalkFronted);
        }
    });
}

void ClientDialogsManager::SendRequest(const NetworkProtocol::Dialog& request)
{
    if (!session.IsConnected())
    {
        askedNpcId = -1;
        talking = false;
        return;
    }
    if (!clientSession.RequestDialog(request))
    {
        Log::Write("dialogs: '{}' cannot go to the host (too many wait)",
                   request.replyName.empty() ? request.npcName : request.replyName);
        if (request.action == NetworkProtocol::DialogAction::Start)
        {
            askedNpcId = -1;
        }
        else if (request.action == NetworkProtocol::DialogAction::Reply)
        {
            pendingPick.clear();
        }
    }
}

// A client opens a talk only with the host's content for it (ShowOwnLine). A click asks the host and
// waits; the talk open here goes on (another npc of the same conversation, its own or a seen one).
// A talk the game opens by itself outside a script is this player's own: its truck came to the npc (a
// location's npc, a quest's or a job's arrival), which the host's game sees only for the story teller's
// truck: it is asked for as the host's opening is (AskOpenedTalk). Every other start here is not opened
// (the setup shows the window, a blocked one shows nothing): a script's (this game's run of the host's
// scripts: the host's game gave that talk to the story teller, and a member sees it through OpenView),
// the "continued" origin without a talk open here (the talk window's state left from an earlier talk).
bool ClientDialogsManager::DecideClientStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin)
{
    const std::string npcName = GetNpcName(npcObjectId);
    if (talking || (origin == EngineProtocolNpcTalkOrigin_Continue && viewing) || !session.IsConnected())
    {
        return true;
    }
    if (origin == EngineProtocolNpcTalkOrigin_Script && !SceneListener::IsScriptRunning())
    {
        AskOpenedTalk(npcName, "this player's truck came to it");
        return false;
    }
    if (origin != EngineProtocolNpcTalkOrigin_Click)
    {
        Log::Write("dialogs: the talk with '{}' this game opened by itself is the host's to open", npcName);
        return false;
    }
    if (askedNpcId < 0)
    {
        askedNpcId = npcObjectId;
        askedNpcName = npcName;
        askedByServer = false;
        SendRequest({NetworkProtocol::DialogAction::Start, askedNpcName, {}});
    }
    return false;  // also a click while one waits
}

// A seen conversation's results do nothing here (the host ran them, the speaker's game shows them).
// The own talk's run here for what the player sees; the story changes they make stay blocked (the
// listeners of a connected client), the host's come instead.
bool ClientDialogsManager::ObserveReply([[maybe_unused]] int npcObjectId, const char* replyName, bool before)
{
    if (viewing)
    {
        return false;
    }
    const std::string name = replyName != nullptr ? replyName : "";
    if (!session.IsStarted() || !talking || !session.IsConnected())
    {
        return true;
    }
    if (storyScriptObserver && DialogReplies::HasServerResult(name))
    {
        storyScriptObserver(session.GetLocalPlayerId(), before);
    }
    return true;
}

// A click on a reply of the own talk (or its number key's pick) goes to the host: the window moves
// on with the host's content for it (ShowOwnLine). A seen conversation takes none.
bool ClientDialogsManager::DecidePick(const char* replyName)
{
    const std::string name = replyName != nullptr ? replyName : "";
    if (viewing)
    {
        Log::Write("dialogs: '{}' not picked: player {} talks", name, viewSpeakerId);
        return false;
    }
    if (!session.IsStarted() || !talking || !session.IsConnected())
    {
        keySelectedIndex = -1;
        keySelectedName.clear();
        return true;  // a game talking on its own
    }
    if (!pendingPick.empty())
    {
        Log::Write("dialogs: '{}' not picked: '{}' waits for the host", name, pendingPick);
        return false;
    }
    ClearKeySelection();
    pendingPick = name;
    SendRequest({NetworkProtocol::DialogAction::Reply, talkingNpcName, name});
    return false;
}

// A seen conversation's lines show the speaker's mouse, not this player's. The speaker's own story
// talk names the line under its mouse to the members (none: index -1) through the host.
bool ClientDialogsManager::DecideHover(const char* replyName, int index, bool entered)
{
    if (viewing)
    {
        return false;
    }
    if (!session.IsStarted())
    {
        return true;
    }
    if (entered)
    {
        if (index != keySelectedIndex)
        {
            ClearKeySelection();  // the mouse shows the line now
        }
        NameHover(replyName != nullptr ? replyName : "", index);
        return true;
    }
    if (keySelectedIndex >= 0)
    {
        // a key's selection stays shown when the mouse leaves a line (the selected one keeps its colour)
        NameHover(keySelectedName, keySelectedIndex);
        return index != keySelectedIndex;
    }
    NameHover({}, -1);
    return true;
}

// The first press of a number selects its line while members listen (they see it), the second
// picks it; alone, a key picks at once as in the game.
bool ClientDialogsManager::DecideKey(const char* replyName, int index)
{
    if (viewing)
    {
        return false;
    }
    if (GetRole().role != DialogRoleView::Role::StoryTeller)
    {
        return true;
    }
    if (index == keySelectedIndex)
    {
        Log::Write("dialogs: reply line {} picked by its key", index + 1);
        return true;  // the pick clears the selection
    }
    ClearKeySelection();
    keySelectedName = replyName != nullptr ? replyName : "";
    keySelectedIndex = index;
    EngineNpc::HighlightDialogReply(keySelectedName.c_str(), index, true);
    NameHover(keySelectedName, index);
    return false;
}

void ClientDialogsManager::ClearKeySelection()
{
    if (keySelectedIndex >= 0)
    {
        EngineNpc::HighlightDialogReply(keySelectedName.c_str(), keySelectedIndex, false);
    }
    keySelectedName.clear();
    keySelectedIndex = -1;
}

void ClientDialogsManager::NameHover(const std::string& replyName, int index)
{
    if (talking && !ownJobTalk && session.IsConnected())
    {
        NetworkProtocol::Dialog request{NetworkProtocol::DialogAction::Hover, talkingNpcName, replyName};
        request.replyIndex = static_cast<std::int8_t>(index);
        SendRequest(request);
    }
}

// Story teller: this game's own story talk is open and its walker has other members to tell it
// to; listener: another member's talk is open here; personal: this game's own job talk, or its
// story talk with nobody else in the walker.
DialogRoleView::State ClientDialogsManager::GetRole() const
{
    if (!session.IsStarted())
    {
        return {};
    }
    if (viewing)
    {
        return {DialogRoleView::Role::Listener, session.GetPlayerName(viewSpeakerId)};
    }
    if (!talking)
    {
        return {};
    }
    const StoryWalker* const story = storyManager->FindStory(session.GetLocalPlayerId());
    if (!ownJobTalk && story != nullptr && story->GetMembers().size() > 1)
    {
        return {DialogRoleView::Role::StoryTeller, {}};
    }
    return {DialogRoleView::Role::Personal, {}};
}

void ClientDialogsManager::TakeAnswer(const DialogAnswer& answer)
{
    if (answer.request.action == NetworkProtocol::DialogAction::Reply)
    {
        if (answer.answer.action == NetworkProtocol::DialogAction::Refused && pendingPick == answer.request.replyName)
        {
            pendingPick.clear();
            Log::Write("dialogs: the host did not take the pick '{}'", answer.request.replyName);
        }
        return;
    }
    if (answer.request.action != NetworkProtocol::DialogAction::Start)
    {
        return;
    }
    const bool asked = askedNpcId >= 0 && answer.request.npcName == askedNpcName;
    if (answer.answer.action == NetworkProtocol::DialogAction::Refused)
    {
        if (asked)
        {
            askedNpcId = -1;
            askedByServer = false;
        }
        Log::Write("dialogs: the host refused the talk with '{}' (player {})", answer.request.npcName,
                   answer.answer.speakerId);
        if (answer.answer.speakerId != session.GetLocalPlayerId())
        {
            ShowBusy(answer.answer.speakerId);
        }
        return;
    }
    // granted: the talk opens with its content (a scene event after the story changes it made)
    Log::Write("dialogs: the host granted the talk with '{}'", answer.request.npcName);
}

void ClientDialogsManager::ShowBusy(PlayerId speakerId)
{
    // the texts are loaded once the main menu is up: counted here, not in Start
    const std::size_t count = CountBusyLines();
    const std::string lineId =
        count == 0 ? std::string()
                   : std::format("{}{}", BusyLineIdPrefix, std::uniform_int_distribution<std::size_t>(1, count)(random));
    if (!LuaGame::AddImportantFadingMessage(MakeBusyText(lineId)))
    {
        Log::Write("dialogs: the busy popup could not be shown (player {} talks)", speakerId);
    }
}

void ClientDialogsManager::SetNpcBusy(const std::string& npcName, bool busy)
{
    const auto found = busyNpcIds.find(npcName);
    if (!busy)
    {
        if (found != busyNpcIds.end())
        {
            EngineNpc::SetTalkButtonEnabled(found->second, true);
            busyNpcIds.erase(found);
        }
        return;
    }
    const EngineNpc* const npc = FindNpc(npcName);
    if (found == busyNpcIds.end() && npc != nullptr &&
        EngineNpc::SetTalkButtonEnabled(npc->GetId(), false, EngineTexts::Get("ep_mp_NpcBusy")))
    {
        busyNpcIds.emplace(npcName, npc->GetId());
    }
}

// client: a talk this player did not click - the host's game opened it by itself and gave it to the story teller,
// or this player's truck came to the npc - asked for as a click asks, opened with the host's content as the
// scripts open it (ShowOwnLine).
void ClientDialogsManager::AskOpenedTalk(const std::string& npcName, std::string_view why)
{
    const EngineNpc* const npc = FindNpc(npcName);
    if (npc == nullptr || talking || askedNpcId >= 0)
    {
        Log::Write("dialogs: the talk with '{}' ({}) not asked for ({})", npcName, why,
                   npc == nullptr ? "no such npc here" : "a talk is open or asked for");
        return;
    }
    askedNpcId = npc->GetId();
    askedNpcName = npcName;
    askedByServer = true;
    SendRequest({NetworkProtocol::DialogAction::Start, npcName, {}});
    Log::Write("dialogs: the talk with '{}' ({}): asked for", npcName, why);
}

void ClientDialogsManager::Select(int npcObjectId, const SceneDialogLine& line) const
{
    std::vector<EngineNpc::DialogJobLine> jobLines;
    for (const SceneDialogJobLine& jobLine : line.jobLines)
    {
        const int localId = localJob ? localJob(jobLine.serverQuestId) : -1;
        if (localId >= 0)
        {
            jobLines.push_back({localId, jobLine.replyName});
        }
        else
        {
            Log::Write("dialogs: the host's job {} is not here: its line '{}' is left out", jobLine.serverQuestId,
                       jobLine.replyName);
        }
    }
    if (!EngineNpc::SetDialogSelection(npcObjectId, line.npcLine, line.replies, jobLines))
    {
        Log::Write("dialogs: the talk with '{}' shows this game's own choices (the host's cannot be set)", line.npcName);
    }
}

// The own talk's content from the host: its start opens the window (the click's in the window
// whose npc button it was, the host's as the scripts open it, wherever the npc is), a line moves it
// on (the pick picked, the host's answer and replies shown), an end closes it (a story talk of the
// walker started).
void ClientDialogsManager::ShowOwnLine(const SceneDialogLine& line)
{
    switch (line.action)
    {
    case SceneDialogLine::Action::Start:
    {
        const bool asked = askedNpcId >= 0 && line.npcName == askedNpcName;
        const EngineNpc* const npc = asked ? EngineNpc::Find(askedNpcId) : nullptr;
        const bool hostsTalk = asked && askedByServer;
        askedNpcId = -1;
        askedByServer = false;
        if (npc == nullptr || talking)
        {
            // given up meanwhile (a level's load): the host's talk ends
            Log::Write("dialogs: the host's talk with '{}' is not opened here", line.npcName);
            SendRequest({NetworkProtocol::DialogAction::End, line.npcName, {}});
            break;
        }
        talking = true;  // before the start: its first line's result runs in it
        ownTalkFronted = false;
        talkingNpcName = line.npcName;
        talkingNpcId = npc->GetId();
        ownJobTalk = line.jobTalk;
        ownJobLines = line.jobLines;
        pendingPick.clear();
        Select(talkingNpcId, line);
        CloseWindowsBeforeTalk();
        if (hostsTalk ? npc->ShowTalk() : npc->TalkWith())
        {
            Log::Write("dialogs: talking with '{}' (a {} talk{})", talkingNpcName, DescribeKind(ownJobTalk),
                       hostsTalk ? ", the host's" : "");
            break;
        }
        talking = false;
        EngineNpc::ClearDialogSelection();
        Log::Write("dialogs: the talk with '{}' did not start", line.npcName);
        SendRequest({NetworkProtocol::DialogAction::End, line.npcName, {}});
        break;
    }
    case SceneDialogLine::Action::Line:
    {
        if (!talking || line.npcName != talkingNpcName)
        {
            break;
        }
        const auto jobLine = std::ranges::find(ownJobLines, line.replyName, &SceneDialogJobLine::replyName);
        const int localId = jobLine != ownJobLines.end() && localJob ? localJob(jobLine->serverQuestId) : -1;
        pendingPick.clear();
        ownJobTalk = line.jobTalk;
        ownJobLines = line.jobLines;
        Select(talkingNpcId, line);
        const bool picked = localId >= 0 ? EngineNpc::PickDialogJobReply(line.replyName.c_str(), localId)
                                         : EngineNpc::PickDialogReply(line.replyName.c_str());
        if (!picked)
        {
            Log::Write("dialogs: the pick '{}' could not be made here", line.replyName);
        }
        break;
    }
    case SceneDialogLine::Action::End:
        if (talking && line.npcName == talkingNpcName)
        {
            Log::Write("dialogs: the host ended the talk with '{}' (a story talk of the caravan started, or the truck "
                       "left the town)", line.npcName);
            CloseOwnTalk();
        }
        break;
    default:
        break;
    }
}

// The own talk's window closes as the game's end of a conversation closes it; the host ended it.
void ClientDialogsManager::CloseOwnTalk()
{
    talking = false;
    pendingPick.clear();
    EngineNpc::ClearDialogSelection();
    if (!EngineNpc::IsTalkWindowShown())
    {
        return;  // the game closed it already (a town's quick leave hides it with the town)
    }
    if (CloseHelpBeforeTalk(talkingNpcName))
    {
        viewClosingNpcName = talkingNpcName;
        return;
    }
    const EngineNpc* const npc = EngineNpc::Find(talkingNpcId);
    if (npc == nullptr || !npc->RunDialogScript("TalkWithNpcDlg:Hide(false)"))
    {
        Log::Write("dialogs: the talk with '{}' could not be closed here", talkingNpcName);
    }
}

void ClientDialogsManager::ShowLine(const SceneDialogLine& line)
{
    if (!session.IsStarted())
    {
        return;
    }
    if (line.action == SceneDialogLine::Action::Open)
    {
        AskOpenedTalk(line.npcName, "the host's game opened it");
        return;
    }
    if (line.speakerId == session.GetLocalPlayerId())
    {
        ShowOwnLine(line);
        return;
    }
    const StoryWalker* const story = storyManager->FindStory(session.GetLocalPlayerId());
    if (story == nullptr || !story->IsMember(line.speakerId))
    {
        return;  // another walker's story
    }
    const std::string speakerName = session.GetPlayerName(line.speakerId);
    switch (line.action)
    {
    case SceneDialogLine::Action::Start:
    {
        if (viewing)
        {
            CloseView();  // a talk whose end was lost
        }
        else
        {
            // the seen talk opens in the panel this player may have on another page of its town
            // (the market): that page again at the talk's end. The panel is the HUD's, shown out of
            // towns too, its page the last town's: only a player in a town has one to come back to
            viewPanelPage = isInTown && isInTown() ? EngineUserInterface::GetMotherPanelPage() : -1;
            panelRestorePending = false;
        }
        viewSpeakerId = line.speakerId;
        viewNpcName = line.npcName;
        viewReopenings = 0;
        viewFronted = false;
        viewHoverName.clear();
        viewHoverIndex = -1;
        const EngineNpc* const npc = FindNpc(line.npcName);
        if (view == View::Window && !IsOwnTalkOpen() && npc != nullptr)
        {
            Select(npc->GetId(), line);
            if (OpenView(line.npcName))
            {
                Log::Write("dialogs: player {} talks with '{}': seen here", line.speakerId, line.npcName);
                break;
            }
            EngineNpc::ClearDialogSelection();
        }
        ShowChat(speakerName, EngineTexts::Format("ep_mp_TalksWith", {line.npcName}));
        ShowChatReply(line.npcName, line.npcLine);
        break;
    }
    case SceneDialogLine::Action::Line:
        if (viewing)
        {
            // a pick lists new reply lines: none is hovered
            viewHoverName.clear();
            viewHoverIndex = -1;
            const EngineNpc* const npc = FindNpc(viewNpcName);
            if (npc != nullptr)
            {
                Select(npc->GetId(), line);
            }
            if (!EngineNpc::PickDialogReply(line.replyName.c_str()))
            {
                Log::Write("dialogs: player {}'s pick '{}' could not be picked here", line.speakerId, line.replyName);
            }
            break;
        }
        ShowChatReply(speakerName, line.replyName);
        ShowChatReply(line.npcName, line.npcLine);
        break;
    case SceneDialogLine::Action::End:
        // the page again once the game ended the seen talk here (OnTalkEnded: the close below, or
        // its own earlier one)
        panelRestorePending = viewPanelPage >= 0;
        if (viewing)
        {
            CloseView();
        }
        else if (panelRestorePending)
        {
            ScheduleRestorePanelPage();
        }
        viewSpeakerId = NetworkProtocol::UnassignedPlayerId;
        viewNpcName.clear();
        viewHoverName.clear();
        viewHoverIndex = -1;
        break;
    case SceneDialogLine::Action::Hover:
        if (viewing && line.npcName == viewNpcName)
        {
            ShowHover(line.replyName, line.replyIndex);
        }
        break;
    case SceneDialogLine::Action::Busy:
    case SceneDialogLine::Action::Free:
        SetNpcBusy(line.npcName, line.action == SceneDialogLine::Action::Busy);
        break;
    default:
        break;
    }
}

// The speaker's reply line in the hover colour, the one before in its own again.
void ClientDialogsManager::ShowHover(const std::string& replyName, int replyIndex)
{
    if (viewHoverIndex >= 0)
    {
        EngineNpc::HighlightDialogReply(viewHoverName.c_str(), viewHoverIndex, false);
    }
    viewHoverName = replyName;
    viewHoverIndex = replyIndex;
    if (replyIndex >= 0 && !EngineNpc::HighlightDialogReply(replyName.c_str(), replyIndex, true))
    {
        Log::Write("dialogs: player {}'s reply line '{}' ({}) is not listed here", viewSpeakerId, replyName, replyIndex);
    }
}

bool ClientDialogsManager::IsOwnTalkOpen() const
{
    return talking || askedNpcId >= 0;
}

// The open talk's window (its flag shown) seen: the top window it is in (the game's panel of the
// inventory, journal and talks) shown again when it was hidden without the talk's end - a
// cutscene's end script run right after the talk opened hides that panel - and put over the other
// windows. The talk window is a page of that panel: while the panel opens it (a page change, the
// talk's start) it is in no window yet, and the panel puts it in itself - shown on its own through
// the UI manager it hung under the root too, one window in two places of the window tree (the
// engine's IsDirectChild assert, its table of live windows broken), so then nothing is done.
// False: no talk window shown (closed).
bool ClientDialogsManager::KeepTalkWindowShown(const std::string& whose, bool& fronted)
{
    EngineWindow* const talkWindow = EngineNpc::GetTalkWindow();
    if (talkWindow == nullptr || !EngineNpc::IsTalkWindowShown())
    {
        return false;
    }
    // the top window it is in: the outermost of its parents with an id in the UI manager (the root
    // window has none)
    EngineWindow* top = nullptr;
    constexpr int MaximumDepth = 16;
    int depth = 0;
    for (EngineWindow* window = talkWindow->GetParent(); window != nullptr && depth < MaximumDepth;
         window = window->GetParent(), ++depth)
    {
        if (window->GetWindowId() >= 0)
        {
            top = window;
        }
    }
    if (top == nullptr)
    {
        return true;  // not in its panel yet: the panel puts it in as it opens the page
    }
    const int topId = top->GetWindowId();
    if (!EngineUserInterface::IsWindowShown(topId))
    {
        // shown again as the game's own panel shows itself
        const bool shown = topId >= 0 && EngineUserInterface::ShowWindow(topId);
        Log::Write("dialogs: the window '{}' (id {}) of {} was hidden; {}", top->GetName(), topId, whose,
                   shown ? "shown again" : "it cannot be shown");
        return true;
    }
    if (EngineUserInterface::IsHelpWindowShown())
    {
        return true;  // the game's help (a modal, the input its own) stays over the talk until its player closes it
    }
    EngineWindow* const root = top->GetParent();
    if (root != nullptr && root->GetFirstChild() != top && root->MoveChildToFront(top) && !std::exchange(fronted, true))
    {
        Log::Write("dialogs: the talk window of {} was under another window; put over it", whose);
    }
    return true;
}

// The seen conversation's window after a window was shown or hidden: closed without its talk's
// end, it opens again, a few times at most.
void ClientDialogsManager::KeepViewShown()
{
    constexpr int MaximumReopenings = 3;
    EngineWindow* const talkWindow = EngineNpc::GetTalkWindow();
    if (talkWindow == nullptr)
    {
        return;
    }
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    Log::Write("diagnostic: player {}'s talk with '{}' seen here: its window {}, its flag {}", viewSpeakerId,
               viewNpcName, DescribeWindowChain(talkWindow), EngineNpc::IsTalkWindowShown() ? "shown" : "hidden");
#endif
    // Another page of the panel took the talk's place: the window keeps its shown flag, and being in no
    // window it looks like one the panel is still opening. The talk's own opening leaves it in the panel.
    const bool pageTaken = std::exchange(panelPageChanged, false) && talkWindow->GetParent() == nullptr;
    if (!pageTaken && KeepTalkWindowShown(std::format("player {}'s talk with '{}'", viewSpeakerId, viewNpcName), viewFronted))
    {
        return;
    }
    if (viewReopenings >= MaximumReopenings)
    {
        viewing = false;
        EngineNpc::ClearDialogSelection();
        Log::Write("dialogs: the talk window of player {}'s talk with '{}' was closed again; its lines come as chat lines",
                   viewSpeakerId, viewNpcName);
        return;
    }
    ++viewReopenings;
    Log::Write("dialogs: the talk window of player {}'s talk with '{}' was closed without its end; opened again",
               viewSpeakerId, viewNpcName);
    OpenView(viewNpcName);
}

// As the level's scripts open a talk (dialoghelpers.lua StartConversation); its first line is the
// host's (the selection set before), its results then do nothing (viewing).
bool ClientDialogsManager::OpenView(const std::string& npcName)
{
    const EngineNpc* const npc = FindNpc(npcName);
    if (npc == nullptr || npcName.find_first_of("'\\") != std::string::npos)
    {
        Log::Write("dialogs: no npc '{}' here to see the talk with", npcName);
        return false;
    }
    CloseWindowsBeforeTalk();
    viewing = true;
    viewOpening = true;
    const bool opened = npc->RunDialogScript(("StartConversation('" + npcName + "')").c_str());
    viewOpening = false;
    if (!opened)
    {
        viewing = false;
        Log::Write("dialogs: the talk with '{}' could not be opened here", npcName);
    }
    return opened;  // a start that fails ends the view on the next tick (an ended talk)
}

// A talk window is a page of the panel the inventory is a page of too (IW_DLG_MOTHER_PANEL); the
// game opens a talk only with the inventory closed - it pauses the game, so no script starts one
// meanwhile. In co-op the game does not pause behind it, and a talk the host starts (a member's seen
// here, the level's script for this player) may come while it is open: switching the panel from the
// inventory's page to the talk's broke the game on an engine assert. Outside a town the inventory
// closes first, as Esc closes it, and the Esc menu too. The panel itself stays: out of towns it is
// shown on the last town's page while no page is open, and a talk takes it over; a town's window
// (the game's IW_DLG_TOWN shown, or this game's current town) is left as it is.
void ClientDialogsManager::CloseWindowsBeforeTalk() const
{
    const int townId = EngineUserInterface::GetWindowId(EngineWindows::TownName);
    if ((isInTown && isInTown()) || (townId >= 0 && EngineUserInterface::IsWindowShown(townId)))
    {
        return;
    }
    if (!EngineUserInterface::CloseGameMenu())
    {
        Log::Write("dialogs: the Esc menu is still open under the talk");
    }
    const int panelId = EngineUserInterface::GetWindowId(EngineWindows::MotherPanelName);
    if (panelId >= 0 && EngineUserInterface::GetMotherPanelPage() == EngineWindows::MotherPanelInventoryPage)
    {
        const bool closed = EngineUserInterface::HideWindow(panelId);
        Log::Write("dialogs: the inventory {} before the talk", closed ? "closed" : "could NOT be closed");
    }
}

// As the game's end of a conversation closes the talk window. TalkWithNpcDlg:Hide does nothing when
// the window is closed already (the player may have closed it this tick) and when it is not under the
// root window yet: a talk that ends that soon (a game stopped behind another window runs its talk's
// queued start and end in one tick) would leave it open for good, without replies to end it, so it
// is closed as it arrives.
void ClientDialogsManager::CloseView()
{
    viewing = false;
    EngineNpc::ClearDialogSelection();
    if (IsTalkWindowOnItsWay() || CloseHelpBeforeTalk(viewNpcName))
    {
        viewClosingNpcName = viewNpcName;
        return;
    }
    HideTalkWindow(viewNpcName);
}

// A game's help window shown over a talk another game ends: the talk's window stayed open under it, empty (its
// close does nothing while the help's modal runs?). The help closes first, as the help key closes it, and the
// talk's window once it is gone (OnWindowsChanged). True: the talk's window waits.
bool ClientDialogsManager::CloseHelpBeforeTalk(const std::string& npcName)
{
    if (!EngineUserInterface::CloseHelpWindow())
    {
        return false;
    }
    Log::Write("dialogs: the help window over the ended talk with '{}' is closed", npcName);
    OnWindowsChanged();
    return true;
}

void ClientDialogsManager::HideTalkWindow(const std::string& npcName)
{
    const EngineNpc* const npc = FindNpc(npcName);
    if (npc == nullptr || !npc->RunDialogScript("TalkWithNpcDlg:Hide(false)"))
    {
        Log::Write("dialogs: the seen talk with '{}' could not be closed here", npcName);
    }
}

// The talk's end posts the close of its window (TalkWithNpcDlg's message 0x10089), handled in the
// next frame's messages - after this frame's FrameEvent: the page comes the frame after that, over
// what the close shows (in a town, the bar's list of its people: the talk window stays shown).
void ClientDialogsManager::ScheduleRestorePanelPage()
{
    if (scheduler->IsScheduled(restorePageTask))
    {
        return;
    }
    restorePageTask = scheduler->RunNextFrame([this] {
        restorePageTask = scheduler->RunNextFrame([this] {
            if (panelRestorePending)
            {
                RestorePanelPage();
            }
        });
    });
}

// The panel's page this player had in its town before a seen talk opened in it, shown again once
// the talk ended here - when the player is still in a town (a page of a town it is not in would
// open that town's window, and its leave the town's exit).
void ClientDialogsManager::RestorePanelPage()
{
    const int page = std::exchange(viewPanelPage, -1);
    panelRestorePending = false;
    if (page < 0 || !isInTown || !isInTown())
    {
        return;
    }
    if (EngineUserInterface::ShowMotherPanelPage(page))
    {
        Log::Write("dialogs: the panel's page {} shown again after the seen talk", page);
    }
}

void ClientDialogsManager::ShowChat(std::string_view name, std::string_view text)
{
    std::string shownName;
    for (const char character : name)
    {
        if (character != '@' && character != '%')
        {
            shownName += character;
        }
    }
    for (const std::string& part : SplitChatText(text))
    {
        ChatWindow::ShowLine(shownName, part);
    }
}

// A reply's text (of this game's dialogs) as a chat line; nothing for none.
void ClientDialogsManager::ShowChatReply(std::string_view name, const std::string& replyName)
{
    if (replyName.empty())
    {
        return;
    }
    const std::optional<DialogReplies::Reply> reply = DialogReplies::Find(replyName);
    if (!reply)
    {
        Log::Write("dialogs: the line '{}' is not in the dialogs here", replyName);
        return;
    }
    ShowChat(name, reply->text);
}
