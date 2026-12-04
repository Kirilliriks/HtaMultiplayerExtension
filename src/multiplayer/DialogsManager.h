// DialogsManager.h
//
// Dialogs in co-op. Every talk with an npc is the server's: it decides who may talk and everything the
// talk offers (ServerDialogsManager); the players' games show it (ClientDialogsManager).
//
// Two kinds of talk. A story talk (the npc's story lines) is its story walker's: one at a time per
// walker; the member who starts it is its speaker (StoryWalker::GetSpeaker) until it ends, the other
// members see it (their own window follows it, members' view) and do not control their trucks
// meanwhile (TalkHandler), and another member who clicks an npc gets the busy popup (a random one
// of the texts ep_mp_BusyLine1, ep_mp_BusyLine2, ... and ep_mp_Busy, "Only story-teller can dialog
// with this character"). A job talk (one in which the npc lists its town's jobs) is its speaker's
// alone: any number go on at once, nobody else sees or waits for them, and a story talk of the
// walker that starts ends them (their windows close). No talk starts while a story talk of the
// walker goes on. An npc talks with one member at a time: while it does, its button in the town
// bar of the walker's other members is greyed (SceneDialogLine Busy / Free, EngineNpc::
// SetTalkButtonEnabled), and the server refuses another member's talk with it (no busy popup).
//
// Both games hear a talk's start (DialogsListener's start decision); what each does with it is its
// class's.

#pragma once

#include "multiplayer/StoryManager.h"
#include "listeners/DialogsListener.h"
#include "multiplayer/Session.h"
#include "objects/EngineNpc.h"
#include "tools/EngineProtocolScheduler.h"

#include <functional>
#include <string>

class DialogsManager
{
public:
    // A reply's result of this speaker's talk runs (before: true; the server: every one of a talk; a client: its
    // own talk's) or ran (false): the rewards it gives come between.
    using StoryScriptObserver = std::function<void(PlayerId speakerId, bool before)>;

    explicit DialogsManager(Session& session) : session(session) {}
    virtual ~DialogsManager() = default;

    // Listens to the talks. storyManager stays for the decisions (it outlives this). False when the events are
    // not available: then every game talks on its own.
    bool Start(StoryManager& storyManager, EngineProtocolScheduler& scheduler);

    // A talk's window is open in this game (a client's own talk, or another member's seen here).
    virtual bool IsTalkOpenHere() const { return false; }
    void SetStoryScriptObserver(StoryScriptObserver observer) { storyScriptObserver = std::move(observer); }

    // A level is being loaded, or another session starts: no talk is open or waits.
    virtual void ForgetAll();

protected:
    // Start's part of the role, before the listener starts; and once it runs.
    virtual void StartRole() {}
    virtual void OnStarted() {}
    // Whether a talk with this npc opens in this game.
    virtual bool DecideStart(int npcObjectId, EngineProtocolNpcTalkOrigin origin) = 0;

    static std::string GetNpcName(int npcObjectId);
    // The npc of this object name in this game; nullptr: none.
    static const EngineNpc* FindNpc(const std::string& npcName);
    static const char* DescribeKind(bool job);

    Session& session;
    bool started = false;
    DialogsListener listener;
    EngineProtocolScheduler* scheduler = nullptr;
    StoryManager* storyManager = nullptr;
    StoryScriptObserver storyScriptObserver;
};
