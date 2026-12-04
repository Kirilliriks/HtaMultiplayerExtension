// TownsManager.cpp

#include "multiplayer/TownsManager.h"

#include "logging/Log.h"
#include "listeners/PuppetListener.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <optional>

bool TownsManager::Start()
{
    started = listener.Start();
    if (started)
    {
        StartRole();
    }
    return started;
}

void TownsManager::ForgetAll()
{
    listener.ForgetAll();
    localHidden.clear();
    SetOwnWait(std::nullopt);
    townPlayers.clear();
}

void TownsManager::Update(double now)
{
    if (!started)
    {
        return;
    }
    clock = now;
    UpdateRole(now);
}

std::string TownsManager::GetPlayerTown(PlayerId playerId) const
{
    const auto town = townPlayers.find(playerId);
    return town != townPlayers.end() ? town->second : std::string();
}

std::vector<PlayerId> TownsManager::GetPlayersInTown(const std::string& townName) const
{
    std::vector<PlayerId> players;
    for (const auto& [playerId, town] : townPlayers)
    {
        if (!townName.empty() && town == townName)
        {
            players.push_back(playerId);
        }
    }
    return players;
}

void TownsManager::SetOwnWait(std::optional<OwnWait> wait)
{
    if (wait == ownWait)
    {
        return;
    }
    ownWait = std::move(wait);
    if (ownWaitHandler)
    {
        ownWaitHandler(ownWait);
    }
}

const char* TownsManager::Describe(SceneTownGate::State state)
{
    switch (state)
    {
    case SceneTownGate::State::Closed:
        return "closed";
    case SceneTownGate::State::Opening:
        return "opening";
    case SceneTownGate::State::Open:
        return "open";
    case SceneTownGate::State::Closing:
        return "closing";
    }
    return "?";
}
