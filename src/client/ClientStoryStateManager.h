// ClientStoryStateManager.h
//
// A client's story state (StoryStateManager): while connected its game adds and removes no quest item and adds no
// journal entry of its own (StoryListener blocks them); it writes the server's quest items (the list), spoken counts,
// variables and records (a journal entry once, as the game's script adds it, with its message), and the server's whole
// journal in place of its own. Its own scripts still set spoken counts and variables (a server's scene script it runs
// reads them back) and open the map (a union), and the server's values follow after them (SceneManager waits for the
// scripts before).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/StoryStateManager.h"

#include <vector>

class ClientStoryStateManager final : public StoryStateManager
{
public:
    explicit ClientStoryStateManager(ClientSession& session) : StoryStateManager(session) {}

    // A scene event of the server's story (QuestItems, SpokenCounts, StoryVariables, StoryRecords, Journal).
    void Apply(const SceneEvents::QuestItems& sceneEvent);
    void Apply(const SceneEvents::SpokenCounts& sceneEvent);
    void Apply(const SceneEvents::StoryVariables& sceneEvent);
    void Apply(const SceneEvents::StoryRecords& sceneEvent);
    void Apply(const SceneEvents::Journal& sceneEvent);

private:
    void UpdateRole() override;
    void ApplyQuestItems(const std::vector<std::string>& serverItems);
    // False (logged) when the game could not write it.
    bool ApplyRecord(const SceneStoryRecord& record);
};
