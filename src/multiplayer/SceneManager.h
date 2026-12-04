// SceneManager.h
//
// The scene logic - quests, cutscenes, ambushes: the scripts of the level's triggers
// (data\maps\<level>\triggers.xml, cinematriggers.xml) - runs only on the server, so every game
// follows the same story instead of each deciding on its own (a client's puppet of the server's
// truck entering a location, timers drifting apart, ...). The server sends every trigger script its game runs
// (ServerSceneManager); a client runs only those (ClientSceneManager).
//
// The client's first events are the server's scene objects (SceneObjects): the buildings and
// effects the server's scripts made before the client's truck spawned, and its breakable objects
// (WorldObjectsManager), whose changes follow in the same stream, its loot chests
// (ChestsManager), its towns' gates (TownsManager), its towns' shops (TownShopsManager) and their
// storages (TownStoragesManager), whose changes follow too. The parts the server's vehicles lose (DebrisManager) come
// in it as well, and the server's quests (QuestsManager) and the rest of its story (StoryStateManager: quest items,
// spoken counts, variables, journal and map records) and the sides' relationships (RelationsManager): all of them
// first, then each change, sent after the scripts of the same tick; a client applies them once the server's scripts
// before them ran here. So does the damage the server's vehicles show (PartDamageManager: part health, dents): every
// damaged part first (then the kept hits' bullet holes and fire), then each hit and change. The lines of a caravan
// member's talk with an npc come in it too, after the story changes they made (for DialogsManager, through the dialog
// line handler).
//
// The managers of the scene's parts are started and updated with it, in both roles.

#pragma once

#include "multiplayer/ChestsManager.h"
#include "multiplayer/DebrisManager.h"
#include "multiplayer/PartDamageManager.h"
#include "multiplayer/QuestsManager.h"
#include "multiplayer/RelationsManager.h"
#include "multiplayer/StoryStateManager.h"
#include "multiplayer/TownShopsManager.h"
#include "multiplayer/TownStoragesManager.h"
#include "multiplayer/TownsManager.h"
#include "multiplayer/WorldObjectsManager.h"
#include "listeners/SceneListener.h"
#include "multiplayer/Session.h"

#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

class SceneManager
{
public:
    // The parts each role has its own kind of (the role's scene manager owns them; built after this one, whose
    // constructor only keeps the references).
    struct RoleParts
    {
        QuestsManager& quests;
        StoryStateManager& story;
        RelationsManager& relations;
        WorldObjectsManager& worldObjects;
        TownShopsManager& shops;
        TownStoragesManager& storages;
        ChestsManager& chests;
        DebrisManager& debris;
        PartDamageManager& partDamage;
        TownsManager& towns;
    };
    SceneManager(Session& session, const RoleParts& parts)
        : session(session), worldObjects(parts.worldObjects), chests(parts.chests), debris(parts.debris),
          partDamage(parts.partDamage), towns(parts.towns), shops(parts.shops), storages(parts.storages),
          quests(parts.quests), story(parts.story), relations(parts.relations)
    {
    }
    virtual ~SceneManager() = default;

    // Listens to the triggers' scripts. False when it cannot: then every game runs its own scene
    // scripts.
    bool Start();

    // The level's breakable objects, buildings and effects (started with Start).
    WorldObjectsManager& GetWorldObjects() { return worldObjects; }
    // The loot chests (started with Start).
    ChestsManager& GetChests() { return chests; }
    // The vehicles' debris (started with Start).
    DebrisManager& GetDebris() { return debris; }
    // The vehicles' part damage (started with Start).
    PartDamageManager& GetPartDamage() { return partDamage; }
    // The towns' gates (started with Start).
    TownsManager& GetTowns() { return towns; }
    // The towns' shops (their stock and prices).
    TownShopsManager& GetShops() { return shops; }
    // The towns' storages (the trucks, cabins, baskets, guns and gadgets they sell; started with Start).
    TownStoragesManager& GetStorages() { return storages; }
    // The quests (started with Start).
    QuestsManager& GetQuests() { return quests; }
    // The quest items, spoken counts and story variables (started with Start).
    StoryStateManager& GetStory() { return story; }

    // Once a tick.
    void Update(double now);

    // A level is being loaded: the game deletes its triggers.
    virtual void ForgetAll();

    // Counted since the last call, for the status line: the server: scripts sent; a client: scripts run for the
    // server, and scripts of this game's own triggers not run.
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    unsigned TakeRunCount() { return std::exchange(runCount, 0); }
    unsigned TakeBlockedCount() { return std::exchange(blockedCount, 0); }

protected:
    // Update's part of the role, after the parts' managers.
    // Start's part of the role, once the parts' managers started.
    virtual void StartRole() {}
    virtual void UpdateRole(double now) = 0;
    static std::string DescribeVehicles(const std::vector<ScriptVehicle>& vehicles,
                                        std::string_view what = "created");

    Session& session;
    bool started = false;
    SceneListener listener;
    WorldObjectsManager& worldObjects;
    ChestsManager& chests;
    DebrisManager& debris;
    PartDamageManager& partDamage;
    TownsManager& towns;
    TownShopsManager& shops;
    TownStoragesManager& storages;
    QuestsManager& quests;
    StoryStateManager& story;
    RelationsManager& relations;
    unsigned sentCount = 0;
    unsigned runCount = 0;
    unsigned blockedCount = 0;
    std::set<std::string> loggedTriggers;  // each trigger's first run / block in a level is logged
};
