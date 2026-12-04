// DebugBotsManager.cpp - test aid, MULTIPLAYER_EXTENSION_DEBUG builds only.

#include "server/debug/DebugBotsManager.h"
#include "server/ServerSession.h"

#ifdef MULTIPLAYER_EXTENSION_DEBUG

#include "data/VehiclePrototypes.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "listeners/PuppetListener.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "lua/LuaScript.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <array>
#include <cmath>
#include <limits>
#include <optional>
#include <string>
#include <utility>

namespace
{
    constexpr std::string_view BotPrototypeName = "Bug01";
    constexpr double WreckSeconds = 10.0;      // a destroyed bot stays this long
    constexpr float CircleThrottle = 0.45f;
    constexpr float CircleSteer = 0.6f;
    // FollowNearPlayer: closer than this it stops; the throttle grows with the distance
    constexpr float FollowStopDistance = 15.0f;       // m
    constexpr float FollowFullThrottleDistance = 60.0f;
    constexpr float FollowMinimumThrottle = 0.25f;
    constexpr float FollowMaximumThrottle = 0.8f;
    constexpr float FollowSteerPerRadian = 1.5f;
    // the steer's direction is learned from how the bot turns: only from a clear turn at speed
    constexpr float LearnSteer = 0.5f;
    constexpr float LearnSpeed = 2.0f;                // m/s
    constexpr float LearnTurnRate = 0.2f;             // rad/s
    constexpr int LearnTicks = 20;                    // turning the wrong way this long: the other way round
    // "follow route" with no route: the engine keeps the script's throttle (EngineVehicle::MoveStatus)
    constexpr EngineVehicle::MoveStatus DrivingMoveStatus = EngineVehicle::MoveStatus::FollowingRoute;

    const char* DescribeBehaviour(NetworkProtocol::BotBehaviour behaviour)
    {
        switch (behaviour)
        {
        case NetworkProtocol::BotBehaviour::NoMove: return "no move";
        case NetworkProtocol::BotBehaviour::FollowNearPlayer: return "follow the nearest player";
        case NetworkProtocol::BotBehaviour::Circling: return "circling";
        case NetworkProtocol::BotBehaviour::OriginalAI: return "the game's AI";
        }
        return "?";
    }
}

bool DebugBotsManager::IsBotAction(NetworkProtocol::AdminAction action)
{
    return action == NetworkProtocol::AdminAction::SpawnBot || action == NetworkProtocol::AdminAction::RemoveAllBots ||
           action == NetworkProtocol::AdminAction::RemoveBot || action == NetworkProtocol::AdminAction::SetBotBehaviour;
}

void DebugBotsManager::Update(const ServerSession& session, double now)
{
    for (auto bot = bots.begin(); bot != bots.end();)
    {
        Bot& current = bot->second;
        float health = 0.0f;
        if (!current.vehicle.Exists())
        {
            // with the level, or the game removed it: not touched (its Lua object points to freed memory)
            const auto next = std::next(bot);
            Remove(bot, "deleted by the game");
            bot = next;
            continue;
        }
        if (current.vehicle.GetHealth(health) && health > 0.0f)
        {
            Drive(current, session);
            ++bot;
            continue;
        }
        if (current.destroyedTime < 0.0)
        {
            current.destroyedTime = now;
            Log::Write("debug bot {}: destroyed", current.name);
        }
        if (now - current.destroyedTime >= WreckSeconds)
        {
            const auto next = std::next(bot);
            Remove(bot, "its wreck");
            bot = next;
            continue;
        }
        ++bot;
    }
}

void DebugBotsManager::Run(const NetworkProtocol::AdminCommand& command)
{
    using Action = NetworkProtocol::AdminAction;
    if (command.action == Action::SpawnBot)
    {
        Spawn(command.position);
        return;
    }
    if (command.action == Action::RemoveAllBots)
    {
        Log::Write("debug bots: removing all {}", bots.size());
        while (!bots.empty())
        {
            Remove(bots.begin(), "admin");
        }
        return;
    }
    const auto bot = bots.find(command.target.id);
    if (command.target.kind != SharedVehicleReference::Kind::World || bot == bots.end())
    {
        Log::Write("debug bots: no bot {} (gone already?)", command.target.id);
        return;
    }
    Bot& current = bot->second;
    const bool living = current.destroyedTime < 0.0;
    switch (command.action)
    {
    case Action::RemoveBot:
        Remove(bot, "admin");
        break;
    case Action::SetBotBehaviour:
        if (living)
        {
            SetBehaviour(current, command.behaviour);
            Log::Write("debug bot {}: {}", current.name, DescribeBehaviour(command.behaviour));
        }
        break;
    default:
        break;
    }
}

void DebugBotsManager::Forget()
{
    bots.clear();  // the engine classes forget their ignored objects on level load as well
}

std::vector<DebugBotsManager::BotInfo> DebugBotsManager::GetBots() const
{
    std::vector<BotInfo> infos;
    infos.reserve(bots.size());
    for (const auto& [objectId, bot] : bots)
    {
        BotInfo info{objectId, bot.name, 0.0f, Vector3(), bot.behaviour, bot.destroyedTime >= 0.0};
        bot.vehicle.GetHealth(info.health);
        bot.vehicle.GetPosition(info.position);
        infos.push_back(std::move(info));
    }
    return infos;
}

// Created the way the game's scripts create enemies (server.lua CreateTeam), without guns, standing.
bool DebugBotsManager::Spawn(const Vector3& position)
{
    const std::string teamName = std::string(NetworkProtocol::DebugBotNamePrefix) + std::to_string(++spawnCount);
    const std::string objectName = LuaGame::GetTeamVehicleName(teamName);
    WrappedTeam team(LuaGame::CreateTeamOfOne(teamName, EngineGame::BanditsBelong, position, BotPrototypeName));
    WrappedWorldVehicle vehicle(LuaGame::GetVehicleByName(objectName));
    const int objectId = vehicle.GetObjectId();
    if (!team.IsValid() || objectId < 0)
    {
        Log::Write("debug bots: cannot create a {}: {}", BotPrototypeName, LuaScript::GetLastError());
        team.Remove();
        return false;
    }
    // no guns: every non-body slot emptied (the parts removed, not dropped into the world)
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        std::string prototypeName;
        if (std::ranges::find(VehiclePrototypes::BodySlotNames, slotName) == VehiclePrototypes::BodySlotNames.end() &&
            vehicle.GetPartPrototypeName(slotName, prototypeName) && !prototypeName.empty())
        {
            vehicle.RemovePart(slotName);
        }
    }
    Bot bot{std::move(vehicle), std::move(team), objectName};
    if (!bot.team.GetId(bot.teamObjectId))
    {
        Log::Write("debug bot {}: its team's id cannot be read; its team AI keeps running", objectName);
    }
    SetBehaviour(bot, Behaviour::NoMove);
    bots.emplace(objectId, std::move(bot));
    Log::Write("debug bot {}: {} (enemy, no guns, standing) at ({:.1f}, {:.1f}, {:.1f}); {} bot(s)", objectName,
               BotPrototypeName, position.x, position.y, position.z, bots.size());
    return true;
}

void DebugBotsManager::Remove(Bots::iterator bot, std::string_view reason)
{
    Bot& current = bot->second;
    SetBehaviour(current, Behaviour::OriginalAI);  // gives back what stopped its AI (nothing touched if it is gone)
    // the game may have deleted both by now (the team deletes itself when its vehicle is
    // destroyed): only what still exists is removed
    if (current.vehicle.Exists())
    {
        current.vehicle.Remove();
    }
    current.team.Remove();
    Log::Write("debug bot {}: removed ({})", current.name, reason);
    bots.erase(bot);
}

// Every behaviour but OriginalAI drives it from here: its team does not think, its driving and fire
// orders are dropped, and its controls are the script's (custom control).
void DebugBotsManager::SetBehaviour(Bot& bot, Behaviour behaviour)
{
    const bool stopAi = behaviour != Behaviour::OriginalAI;
    const int objectId = bot.vehicle.GetObjectId();
    if (stopAi && !bot.aiStopped)
    {
        if (bot.teamObjectId >= 0)
        {
            PuppetListener::IgnoreTeam(bot.teamObjectId);
        }
        PuppetListener::IgnoreOrders(objectId);
        bot.vehicle.SetCustomControlEnabled(true);
    }
    else if (!stopAi && bot.aiStopped)
    {
        if (bot.teamObjectId >= 0)
        {
            PuppetListener::AcceptTeam(bot.teamObjectId);
        }
        PuppetListener::AcceptOrders(objectId);
        if (bot.vehicle.Exists())
        {
            bot.vehicle.SetCustomControlEnabled(false);
        }
    }
    bot.aiStopped = stopAi;
    bot.behaviour = behaviour;
}

// Throttle and steering every tick; the move status keeps the engine from resetting the throttle.
void DebugBotsManager::Drive(Bot& bot, const ServerSession& session)
{
    if (!bot.aiStopped)
    {
        return;  // the game's AI drives
    }
    if (EngineVehicle* const engineVehicle = bot.vehicle.GetEngineVehicle();
        engineVehicle != nullptr && engineVehicle->GetMoveStatus() != DrivingMoveStatus)
    {
        engineVehicle->SetMoveStatus(DrivingMoveStatus);
    }
    switch (bot.behaviour)
    {
    case Behaviour::NoMove:
        bot.vehicle.SetThrottle(0.0f);
        bot.vehicle.SetSteer(0.0f);
        break;
    case Behaviour::Circling:
        bot.vehicle.SetThrottle(CircleThrottle);
        bot.vehicle.SetSteer(CircleSteer);
        break;
    case Behaviour::FollowNearPlayer:
        FollowNearPlayer(bot, session);
        break;
    case Behaviour::OriginalAI:
        break;
    }
}

// Towards the nearest living player's truck (the host's own, the clients' as their States say),
// stopping FollowStopDistance from it.
void DebugBotsManager::FollowNearPlayer(Bot& bot, const ServerSession& session)
{
    Vector3 position;
    Vector3 forward;
    Vector3 velocity;
    Vector3 angularVelocity;
    if (!bot.vehicle.GetPosition(position) || !bot.vehicle.GetDirection(forward) ||
        !bot.vehicle.GetLinearVelocity(velocity) || !bot.vehicle.GetAngularVelocity(angularVelocity))
    {
        return;
    }
    std::optional<Vector3> target;
    float targetDistance = std::numeric_limits<float>::max();
    const auto consider = [&](const Vector3& truckPosition) {
        const float distance = (truckPosition - position).Length();
        if (distance < targetDistance)
        {
            targetDistance = distance;
            target = truckPosition;
        }
    };
    Vector3 ownPosition;
    if (!session.IsLocalPlayerDestroyed() && WrappedPlayerVehicle::Find().GetPosition(ownPosition))
    {
        consider(ownPosition);
    }
    for (const auto& [playerId, player] : session.GetRemotePlayers())
    {
        if (player.hasVehicle && !session.IsPlayerDestroyed(playerId))
        {
            consider(player.vehicle.position);
        }
    }
    if (!target || targetDistance < FollowStopDistance)
    {
        bot.vehicle.SetThrottle(0.0f);
        bot.vehicle.SetSteer(0.0f);
        return;
    }

    // the turn it needs, about the up axis (y): the angle from its heading to the target, with
    // the sign the angular velocity has when it turns that way
    Vector3 toTarget = *target - position;
    toTarget.y = 0.0f;
    forward.y = 0.0f;
    const float turn = std::atan2(forward.z * toTarget.x - forward.x * toTarget.z, forward.Dot(toTarget));
    const float wantedSteer = std::clamp(turn * FollowSteerPerRadian, -1.0f, 1.0f);

    // learn which way a positive steer turns it, from a clear turn at speed
    if (std::abs(wantedSteer) > LearnSteer && velocity.Length() > LearnSpeed &&
        std::abs(angularVelocity.y) > LearnTurnRate)
    {
        const bool wrongWay = (angularVelocity.y > 0.0f) != (wantedSteer > 0.0f);
        bot.wrongTurnTicks = wrongWay ? bot.wrongTurnTicks + 1 : 0;
        if (bot.wrongTurnTicks > LearnTicks)
        {
            bot.steerSign = -bot.steerSign;
            bot.wrongTurnTicks = 0;
            Log::Write("debug bot {}: steering the other way round", bot.name);
        }
    }
    const float distanceShare = std::clamp((targetDistance - FollowStopDistance) /
                                               (FollowFullThrottleDistance - FollowStopDistance), 0.0f, 1.0f);
    bot.vehicle.SetThrottle(FollowMinimumThrottle + (FollowMaximumThrottle - FollowMinimumThrottle) * distanceShare);
    bot.vehicle.SetSteer(wantedSteer * bot.steerSign);
}

#endif
