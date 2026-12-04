// QuestsManager.h
//
// The quests in co-op: the caravan follows one story, so every member's quests are the server's
// (a quest a member takes is taken for all, completed or failed for all). The server's game's quests are the
// caravan's (ServerQuestsManager); a client's game writes the server's (ClientQuestsManager). What a quest's scripts
// do besides (items, journal, map marks) comes from the server separately. A loner (not implemented yet) will have
// its own book on the server, sent only to its player.

#pragma once

#include "multiplayer/StoryBook.h"
#include "listeners/QuestsListener.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

class QuestsManager
{
public:
    explicit QuestsManager(Session& session) : session(session) {}
    virtual ~QuestsManager() = default;

    // Listens to the quests. False when it cannot: then every game keeps its own quests.
    bool Start();
    // The book the server's game's quests go to (the caravan's); without one, a book of its own.
    void SetBook(StoryBook* newBook) { book = newBook != nullptr ? newBook : &ownBook; }
    // Once a tick, after the scene scripts were sent.
    void Update();
    // A level is being loaded, or another session starts.
    void ForgetAll();

protected:
    virtual void UpdateRole() = 0;
    // a quest in the quest log (taken, or finished after it was taken)
    static bool IsInLog(const SceneQuest& quest);
    static const char* DescribeState(const SceneQuest& quest);

    Session& session;
    bool started = false;
    QuestsListener listener;
    StoryBook ownBook;
    StoryBook* book = &ownBook;
};
