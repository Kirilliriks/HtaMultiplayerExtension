// StoryStateManager.h
//
// The rest of the caravan's story besides the quests (QuestsManager), which the dialogs' conditions
// and the quest items' window read: the player's quest items, the npcs' spoken counts and the
// story variables (LuaGame::StoryVariablesTrigger's, as the scripts set and get them); and what the story
// added to the journal (histories, books) and the map (known levels, opened circles and
// rectangles), as records. The server's are the caravan's (ServerStoryStateManager); a client's game writes them
// (ClientStoryStateManager). A loner (not implemented yet) will have its own book on the server, sent only to its
// player.

#pragma once

#include "multiplayer/StoryBook.h"
#include "listeners/StoryListener.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"

#include <string>

class StoryStateManager
{
public:
    explicit StoryStateManager(Session& session) : session(session) {}
    virtual ~StoryStateManager() = default;

    // Listens to the story. False when it cannot: then every game keeps its own.
    bool Start();
    // The book the server's game's story goes to (the caravan's); without one, a book of its own.
    void SetBook(StoryBook* newBook) { book = newBook != nullptr ? newBook : &ownBook; }
    // Once a tick, after the scene scripts were sent.
    void Update();
    // A level is being loaded, or another session starts.
    void ForgetAll();

protected:
    virtual void UpdateRole() = 0;
    static std::string Describe(const SceneStoryVariable& variable);
    static const char* Describe(SceneStoryRecord::Kind kind);
    // a journal entry (a history or a book), not a map record
    static bool IsJournal(const SceneStoryRecord& record);

    Session& session;
    bool started = false;
    StoryListener listener;
    StoryBook ownBook;
    StoryBook* book = &ownBook;
};
