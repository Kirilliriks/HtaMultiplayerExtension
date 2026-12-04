// ClientQuestsManager.h
//
// A client's quests (QuestsManager): while connected its game changes no quest of its own and runs no quest script
// (QuestsListener blocks them: Lua TakeQuest, CompleteQuest, FailQuest from its dialogs and triggers, the quests that
// follow, a quest's time running out); it writes the server's (EngineQuests::SetState) - the quest log, its lines and
// marks follow as in single player. The game's quest log fills only from the lines of a change (or of a saved game's
// load), so a share (ShareQuests) is written silently and then its taken and finished quests are put in the quest log
// as a saved game's load puts them (EngineQuests::ShowInLog, by take time). A change its own game made and did not do
// (blocked) goes to the server, which does it if its quest is not that way yet.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/QuestsManager.h"

#include <vector>

class ClientQuestsManager final : public QuestsManager
{
public:
    explicit ClientQuestsManager(ClientSession& session) : QuestsManager(session), clientSession(session) {}

    // A scene event of the server's quests (Quests, PresentQuests or ShareQuests).
    void Apply(const std::vector<SceneQuest>& hostQuests, bool shown, bool shared);

private:
    void UpdateRole() override;

    ClientSession& clientSession;
};
