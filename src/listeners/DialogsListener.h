// DialogsListener.h
//
// The talks with npcs (NpcTalkStartEvent, NpcTalkEndEvent, DialogReplyEvent, DialogPickEvent,
// DialogReplyHoverEvent, DialogReplyKeyEvent), for DialogsManager: whether a talk may start is asked of the decision it gives, at once (the
// click waits for no tick); the talks that end go to the end handler as they end, and so does a
// new talk whose start failed; a reply's result is told to its reply observer before (which
// may block it) and after it runs (as it happens: what the result does in between may depend on
// it); whether the player's click on a reply is taken is asked of the pick decision, whether a
// reply line shows the mouse entering or leaving it of the hover decision, and whether a number
// key picks a line of the key decision. A top window shown or hidden is told to the windows
// handler: the talk window may go without its talk's end, or lie under a window shown after it.

#pragma once

#include "listeners/EngineListener.h"

#include <functional>
#include <utility>
#include <vector>

class DialogsListener : public EngineListener
{
public:
    // Before a talk starts: true lets it start, false blocks it.
    using StartDecision = std::function<bool(int npcObjectId, EngineProtocolNpcTalkOrigin origin)>;
    // A reply's result runs (before: true; false blocks it) or ran (before: false; the answer
    // does not count).
    using ReplyObserver = std::function<bool(int npcObjectId, const char* replyName, bool before)>;
    // The player clicked a reply: true lets the conversation take it, false ignores the click.
    using PickDecision = std::function<bool(int npcObjectId, const char* replyName)>;
    // The mouse entered (or left) the reply line replyName ("": none) at index of the replies'
    // list: true lets the line show it, false keeps its colour.
    using HoverDecision = std::function<bool(const char* replyName, int index, bool entered)>;
    // A number key picks the reply line replyName at index: true lets it, false picks nothing.
    using KeyDecision = std::function<bool(const char* replyName, int index)>;

    // Registers the events. False when they are not available (logged by EngineProtocol); the
    // picks', the hover's and the keys' events may be missing alone (CanDecidePicks, CanDecideHover,
    // CanDecideKeys).
    bool Start();
    bool CanDecidePicks() const { return picksAvailable; }
    bool CanDecideHover() const { return hoverAvailable; }
    bool CanDecideKeys() const { return keysAvailable; }

    // Nothing set: every talk starts.
    void SetStartDecision(StartDecision decision) { startDecision = std::move(decision); }
    void SetReplyObserver(ReplyObserver observer) { replyObserver = std::move(observer); }
    void SetPickDecision(PickDecision decision) { pickDecision = std::move(decision); }
    void SetHoverDecision(HoverDecision decision) { hoverDecision = std::move(decision); }
    void SetKeyDecision(KeyDecision decision) { keyDecision = std::move(decision); }

    // handler gets each npc (object id) whose talk ended, as it ends; a new talk whose start
    // failed after it was let through counts as ended.
    void SetEndHandler(std::function<void(int npcObjectId)> handler) { endHandler = std::move(handler); }
    // handler is told each time a top window was shown or hidden.
    void SetWindowsHandler(std::function<void()> handler) { windowsHandler = std::move(handler); }
    void SetPanelPageHandler(std::function<void()> handler) { panelPageHandler = std::move(handler); }
    // handler is told each time a window joined a parent or came to its front: the panel taking its
    // page's window in raises no WindowShownEvent.
    void SetWindowToFrontHandler(std::function<void()> handler) { windowToFrontHandler = std::move(handler); }

private:
    EventResult OnNpcTalkStart(const NpcTalkStartEvent& event);
    void OnNpcTalkEnd(const NpcTalkEndEvent& event);
    EventResult OnDialogReply(const DialogReplyEvent& event);
    EventResult OnDialogPick(const DialogPickEvent& event);
    void OnWindowShown(const WindowShownEvent& event);
    void OnWindowHidden(const WindowHiddenEvent& event);
    void OnMotherPanelPage(const MotherPanelPageEvent& event);
    void OnWindowToFront(const WindowToFrontEvent& event);
    EventResult OnDialogReplyHover(const DialogReplyHoverEvent& event);
    EventResult OnDialogReplyKey(const DialogReplyKeyEvent& event);

    // Game thread: the engine raises them on it, and the mod reads them on its ticks.
    StartDecision startDecision;
    ReplyObserver replyObserver;
    PickDecision pickDecision;
    HoverDecision hoverDecision;
    KeyDecision keyDecision;
    bool picksAvailable = false;
    bool hoverAvailable = false;
    bool keysAvailable = false;
    std::function<void(int)> endHandler;
    std::function<void()> windowsHandler;
    std::function<void()> panelPageHandler;
    std::function<void()> windowToFrontHandler;
};
