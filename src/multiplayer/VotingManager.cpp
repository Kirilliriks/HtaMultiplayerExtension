// VotingManager.cpp

#include "multiplayer/VotingManager.h"

bool VotingManager::Start(StoryManager& newStoryManager, EngineProtocolScheduler& newScheduler,
                          const std::filesystem::path& dataDirectory, const MultiplayerToolsTab* keys)
{
    storyManager = &newStoryManager;
    scheduler = &newScheduler;
    StartRole();
    return popup.Start(dataDirectory, keys, [this](std::uint32_t voteId, VoteChoice choice) { CastLocal(voteId, choice); },
                       *scheduler);
}
