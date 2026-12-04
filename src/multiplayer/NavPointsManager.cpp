// NavPointsManager.cpp

#include "multiplayer/NavPointsManager.h"

#include "objects/EngineGame.h"

#include <cctype>

bool NavPointsManager::Start(StoryManager& newStoryManager, bool newShared)
{
    storyManager = &newStoryManager;
    shared = newShared;
    if (!RegisterListener<&NavPointsManager::OnUserNavPoint>())
    {
        return false;
    }
    RegisterListener<&NavPointsManager::OnGameLoading>();
    session.SetNavPointHandler([this](PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint)
                               { Take(playerId, navPoint); });
    return true;
}

void NavPointsManager::OnGameLoading([[maybe_unused]] const GameLoadingEvent& event)
{
    shownPoints.clear();
    OnGameLoadingRole();
}

namespace
{
    std::string Lower(std::string_view text)
    {
        std::string result(text);
        for (char& letter : result)
        {
            letter = static_cast<char>(std::tolower(static_cast<unsigned char>(letter)));
        }
        return result;
    }
}

std::optional<Vector3> NavPointsManager::GetPoint(std::string_view levelName) const
{
    const auto point = shownPoints.find(Lower(levelName));
    return point != shownPoints.end() ? std::optional<Vector3>(point->second) : std::nullopt;
}

void NavPointsManager::OnUserNavPoint(const UserNavPointEvent& event)
{
    if (event.levelName != nullptr)
    {
        // every change this game's map shows: the player's, another member's (byApi), a load's
        if (event.present != 0)
        {
            shownPoints[Lower(event.levelName)] = Vector3(event.position[0], event.position[1], event.position[2]);
        }
        else
        {
            shownPoints.erase(Lower(event.levelName));
        }
    }
    if (event.byApi != 0 || event.levelName == nullptr)
    {
        return;  // made here for another member
    }
    NetworkProtocol::NavPointPacket navPoint;
    navPoint.levelName = event.levelName;
    navPoint.present = event.present != 0;
    navPoint.position = {event.position[0], event.position[1], event.position[2]};
    OnOwnChange(navPoint);
}

void NavPointsManager::Apply(const NetworkProtocol::NavPointPacket& navPoint)
{
    const float position[3] = {navPoint.position.x, navPoint.position.y, navPoint.position.z};
    EngineGame::SetUserNavPoint(navPoint.levelName, navPoint.present ? position : nullptr);
}
