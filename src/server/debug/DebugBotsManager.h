// DebugBotsManager.h - test aid, MULTIPLAYER_EXTENSION_DEBUG builds only.
//
// On the host: the debug bots, enemy trucks without guns to shoot at and to watch on the clients
// (they reach them as world vehicles). None at the start: an admin spawns them (the ImGui
// window's Bots tab, the admin commands SpawnBot and the other bot actions, from any admin's
// game; its health, teleport and the rest are AdminCommands', as for every vehicle). A bot drives
// as its behaviour says: standing, after the nearest player, in circles, or with the game's own
// AI; with the first three its AI is off (its team does not think, its driving orders are
// dropped: PuppetListener). A destroyed bot stays a wreck for a while, then it is removed.

#pragma once

#ifdef MULTIPLAYER_EXTENSION_DEBUG

#include "multiplayer/objects/WrappedTeam.h"
#include "multiplayer/objects/WrappedWorldVehicle.h"
#include "math/MathTypes.h"
#include "server/ServerSession.h"
#include "network/NetworkProtocol.h"

#include <map>
#include <string>
#include <string_view>
#include <vector>

class DebugBotsManager
{
public:
    using Behaviour = NetworkProtocol::BotBehaviour;

    // What the ImGui window shows of a bot.
    struct BotInfo
    {
        int objectId = -1;
        std::string name;
        float health = 0.0f;
        Vector3 position;
        Behaviour behaviour = Behaviour::NoMove;
        bool destroyed = false;
    };

    static bool IsBotAction(NetworkProtocol::AdminAction action);

    // Host, every tick: drives the bots, removes the wrecks (and forgets the bots the game deleted).
    void Update(const ServerSession& session, double now);

    // Host: an admin's bot command (IsBotAction).
    void Run(const NetworkProtocol::AdminCommand& command);

    // A level is being loaded: the game deletes its objects.
    void Forget();

    std::vector<BotInfo> GetBots() const;

private:
    struct Bot
    {
        WrappedWorldVehicle vehicle;
        WrappedTeam team;  // its own (server.lua CreateTeam), removed with it
        std::string name;
        Behaviour behaviour = Behaviour::NoMove;
        bool aiStopped = false;
        int teamObjectId = -1;
        double destroyedTime = -1.0;
        float steerSign = 1.0f;  // which way a positive steer turns it (learned while it drives)
        int wrongTurnTicks = 0;
    };

    using Bots = std::map<int, Bot>;  // by object id

    bool Spawn(const Vector3& position);
    void Remove(Bots::iterator bot, std::string_view reason);
    void SetBehaviour(Bot& bot, Behaviour behaviour);
    void Drive(Bot& bot, const ServerSession& session);
    void FollowNearPlayer(Bot& bot, const ServerSession& session);

    Bots bots;
    unsigned spawnCount = 0;
};

#endif
