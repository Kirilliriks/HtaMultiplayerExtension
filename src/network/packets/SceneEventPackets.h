// SceneEventPackets.h
//
// One struct per kind of scene event (namespace SceneEvents), with exactly its fields, and what they are
// made of. A SceneEvent is one of them; SceneEventPacket (ScenePackets.h) numbers it in its client's
// stream, so they run in the host's order.
//
// A trigger's script the host ran (quest, cutscene, ambush; see SceneManager):
// every client runs the same script of its own copy of the trigger. The vehicles the host's
// script created may be created by the client's script too; they become the copies of the
// host's vehicles (taken over by name and prototype). The message boxes the host's script showed
// (a travel prompt) are answered by the host's player, the story teller: the client's script gets
// the same answers without a box.
//
// Or a part of the host's scene objects: the buildings and effects its level's scripts created
// (and did not remove) up to the moment a client's truck spawned - a client that loads the level
// fresh runs none of the scripts the host ran before (r1m1: the houses of the first town). They
// are the first events of that client's stream; it creates the ones it lacks and, with the last
// part, removes its own the host does not have.
//
// Or the level's breakable objects (trees, fences, barrels, posts, ...; WorldObjectsManager): the
// ones whose state changed in the host's game in one tick (knocked loose, destroyed, removed), and,
// when a client's truck spawns (after the scene objects), the ones that are not standing and the
// names of all the host still has (as hashes, in parts): the client removes its own that the host
// does not have (broken and gone, or not in its saved game).
//
// Or the host's loot chests (ChestsManager): the ones its game created (a dying vehicle's, a
// script's box), changed (came to rest, items taken) or removed in one tick, and, when a client's
// truck spawns, all of them (in parts): the client's own are never kept, its chests are the host's.
//
// Or the gates of the host's towns (TownsManager): a gate that starts to open or to close in the
// host's game (it let a truck in, the truck has passed), and, when a client's truck spawns, every
// town's gate as it is: the gates are the host's, a client's own town never moves its gate.
//
// Or the wares of the host's town shops (TownShopsManager): the stock and price factors of the
// articles that changed in the host's game, and, when a client's truck spawns, every town's: the
// shops are the host's (prices are rolled for each game, the stock follows the trading).
//
// Or the storages of a host's town (TownStoragesManager): what its workshops sell besides the
// wares - the trucks, cabins, baskets, guns and gadgets for sale, each object as the host's is
// (prototype, condition, affixes; a truck its parts and skin) - one town's whole storages after
// they changed in the host's game, and every town's when a client's truck spawns. A client's towns
// keep nothing of their own (its level's file loads them empty): only copies of the host's.
//
// Or the vehicles' debris (DebrisManager): the parts the host's vehicles lost in one tick (a
// dying vehicle's wheels fly off, its parts break into splinters, by chance) and the debris that
// came to rest: every client loses the same parts and moves the debris as the host's.
//
// Or the bosses (BossesManager): the host's boss objects that appeared or went (BossObjects: a load that exploded
// explodes in every client too), the damage its game gave them (BossDamages), which every client's copies take as the
// host's took it, the actions their parts' models played (BossActions: a walk, an attack), which they play too, and a
// boss's progress (BossProgress: what its health bar shows), and the load its arm holds (BossArmHold).
//
// Or the host's quests (QuestsManager): the quests whose state changed in its game (taken,
// complete, failed, can be given), and, when a client's truck spawns or the host's game read every
// quest's state at once (a saved game's load), all of them: a client's quests are the host's. A
// player that joined the caravan gets all of them as its share of the caravan's story
// (ShareQuests), and its quest log fills with them.
//
// Or the rest of the host's story (StoryStateManager): its player's quest items (the whole list),
// its npcs' spoken counts and its story variables (LuaGame::StoryVariablesTrigger's), each change and,
// when a client's truck spawns, all of them; what its journal and its map learned (records, in their
// order: each new one, and when a client's truck spawns, all the host kept of the map's); and when a
// client's truck spawns, its whole journal - histories and books as the game saves them, a loaded
// save's too - in place of the client's.
//
// Or the damage the host's vehicles show (PartDamageManager): each part's own health and the
// health and visual state of each breakable group of its model (a dented door, a torn-off fender)
// - the parts that changed in one tick, and, when a client's truck spawns, every damaged part of
// every vehicle the clients know. A client's vehicles show the host's damage, not their own.
// Or a line of a caravan member's talk with an npc (DialogsManager): its start, each line the npc
// said and reply the member picked, the reply line under its mouse, its end, for the other members
// to see it (in their talk window, or as chat lines when it cannot open there).
//
// Or the skip of a cutscene the members watch together (CinematicsManager): the host skipped it in its
// game (its player, or the members' vote), and every client skips it at that point of the stream.
//
// Or the towns' jobs (TownJobsManager): the host's jobs that were made or changed their status in
// its game, and all of them when a client's truck spawns: a client's towns make none of their own,
// its jobs are copies of the host's; the story walker that took one does it.

#pragma once

#include "math/MathTypes.h"
#include "network/StaticAutoGunState.h"
#include "network/VehicleAppearance.h"
#include "network/WorldVehicleSnapshot.h"

#include <array>
#include <cstdint>
#include <string>
#include <variant>
#include <vector>

struct SceneObject
{
    enum class Kind : std::uint8_t
    {
        Dummy = 0,   // DummyObject with a model (data\scripts\server.lua CreateNewDummyObject)
        SgNode = 1,  // SgNodeObj with a scene-graph node (CreateNewSgNodeObject), e.g. a fire
        // a Barricade of the level (its sandbag walls and turret its children): serialized
        Barricade = 2,
    };

    Kind kind = Kind::Dummy;
    std::string objectName;
    std::string prototypeName;  // e.g. "someDummyObject"
    std::string modelName;      // Dummy: its model; SgNode: its node (empty: its prototype's)
    int belong = -1;
    Vector3 position;
    Quaternion rotation;
    float scale = 1.0f;  // SgNode
    int skin = 0;        // Dummy
    // Barricade: the host's, as the game saves it (EngineObject::SaveXml, ObjectXmlCodec)
    std::vector<std::uint8_t> serialized;

    bool operator==(const SceneObject& other) const
    {
        return kind == other.kind && objectName == other.objectName && prototypeName == other.prototypeName &&
               serialized == other.serialized &&
               modelName == other.modelName && belong == other.belong && position.x == other.position.x &&
               position.y == other.position.y && position.z == other.position.z &&
               rotation.x == other.rotation.x && rotation.y == other.rotation.y && rotation.z == other.rotation.z &&
               rotation.w == other.rotation.w && scale == other.scale && skin == other.skin;
    }
};

// A breakable object of the level, by its name (every copy of the level has the same).
struct SceneBreakable
{
    enum class State : std::uint8_t
    {
        Standing = 0,
        Loose = 1,      // knocked loose: its physics body falls, is pushed
        Destroyed = 2,  // its broken model
        Removed = 3,    // gone from the host's game
    };

    std::string objectName;
    State state = State::Standing;

    bool operator==(const SceneBreakable&) const = default;
};

// The host's breakable objects when a client's truck spawns.
struct SceneBreakables
{
    std::vector<SceneBreakable> changed;  // not standing
    std::vector<std::uint32_t> present;   // the name hash (NetworkProtocol::HashObjectName) of each one
};

// An item in a loot chest: its prototype and its object serialized (EngineObject::SaveXml through
// ObjectXmlCodec: its affixes, condition; empty when it is larger than MaximumSerializedPartBytes:
// made of its prototype then).
struct SceneChestItem
{
    std::string prototypeName;
    std::vector<std::uint8_t> serialized;
    std::int32_t serverObjectId = -1;  // the item object in the host's game

    bool operator==(const SceneChestItem&) const = default;
    auto operator<=>(const SceneChestItem&) const = default;
};

// A loot chest of the host's game (class Chest: a box whose children are the items in it), by
// the host's object id (a dying vehicle's chest has no name, a script's a random one).
struct SceneChest
{
    std::int32_t serverObjectId = -1;
    bool removed = false;  // gone from the host's game (taken, vanished): nothing else is sent
    std::string prototypeName;  // the chest's prototype (a dying vehicle's, EngineRepository::GetOverflowChestPrototype)
    std::string objectName;     // may be empty
    int belong = -1;
    Vector3 position;
    Quaternion rotation;
    Vector3 velocity;  // a new chest flies (the drop throws it up); 0 once it lies still
    // the sequence of the PhysicsMoves datagram with its last move (0: none): a client's copy
    // takes no older move after this
    std::uint32_t moveSequence = 0;
    std::vector<SceneChestItem> items;  // the items in it (its children), sorted

    bool operator==(const SceneChest& other) const
    {
        return serverObjectId == other.serverObjectId && removed == other.removed &&
               prototypeName == other.prototypeName && objectName == other.objectName && belong == other.belong &&
               position.x == other.position.x && position.y == other.position.y && position.z == other.position.z &&
               rotation.x == other.rotation.x && rotation.y == other.rotation.y && rotation.z == other.rotation.z &&
               rotation.w == other.rotation.w && velocity.x == other.velocity.x && velocity.y == other.velocity.y &&
               velocity.z == other.velocity.z && moveSequence == other.moveSequence && items == other.items;
    }
};

// A vehicle's part lost in the host's game (DebrisManager): a wheel flew off, a part (cabin,
// basket, gun) broke into splinters (BrokenOff), or the part was removed (BlownOff: a wreck's
// chassis), with the debris it made, by the host's object ids.
struct ScenePartLoss
{
    enum class Kind : std::uint8_t  // EngineProtocolVehiclePartLoss
    {
        BrokenOff = 0,
        BlownOff = 1,
    };

    SharedVehicleReference vehicle;
    Kind kind = Kind::BrokenOff;
    std::string slotName;          // the part's slot (VehiclePrototypes::CabinSlot, a gun's); empty: a wheel
    std::int32_t wheelIndex = -1;  // a wheel: its index among the vehicle's wheels
    float force = 0.0f;            // what the engine was given (BrokenOff)
    // the objects that fly from it, in the order the loss makes them: the wheel itself, the
    // part's splinters (every game makes the same ones in the same order)
    std::vector<std::int32_t> debrisIds;

    bool operator==(const ScenePartLoss&) const = default;
};

// A piece of debris that came to rest in the host's game: its last place (its moves may be lost
// on the way, this not).
struct SceneDebrisRest
{
    std::int32_t serverObjectId = -1;
    Vector3 position;
    Quaternion rotation;
    std::uint32_t moveSequence = 0;  // the PhysicsMoves datagram that brought it to rest

    bool operator==(const SceneDebrisRest& other) const
    {
        return serverObjectId == other.serverObjectId && position.x == other.position.x &&
               position.y == other.position.y && position.z == other.position.z &&
               rotation.x == other.rotation.x && rotation.y == other.rotation.y && rotation.z == other.rotation.z &&
               rotation.w == other.rotation.w && moveSequence == other.moveSequence;
    }
};

// The pieces a named breakable object's change made in the host's game, by the host's object ids: the object itself
// when it is not destroyable (knocked loose, its own body falls), else the members of the broken model that took its
// place (EngineCompositeObject: one per part of the model, in the model's order; every game makes the same ones).
struct SceneBreakableDebris
{
    std::string objectName;  // the breakable object's
    std::vector<std::int32_t> debrisIds;

    bool operator==(const SceneBreakableDebris&) const = default;
};

// A town's gate in the host's game, by the town's name (every copy of the level has the same).
struct SceneTownGate
{
    enum class State : std::uint8_t  // EngineTown::GateState
    {
        Closed = 0,
        Opening = 1,
        Open = 2,
        Closing = 3,
    };

    std::string townName;
    State state = State::Closed;

    bool operator==(const SceneTownGate&) const = default;
};

// A ware of a town's shop in the host's game (an article), by its prototype id (the host's, as
// every id on the network: PrototypeRedirectionMap): its stock and the factors of its price (EngineProtocolArticle).
struct SceneTownArticle
{
    std::int32_t prototypeId = -1;
    std::int32_t amount = 0;
    float dispersionFactor = 1.0f;
    float randomCoefficient = 1.0f;
    float externalCoefficient = 1.0f;

    bool operator==(const SceneTownArticle&) const = default;
};

// The articles of one town, by the town's name.
struct SceneTownArticles
{
    std::string townName;
    std::vector<SceneTownArticle> articles;

    bool operator==(const SceneTownArticles&) const = default;
};

// An object in a storage of a host's town (EngineTown::GetStorage), by the host's object id.
struct SceneStorageItem
{
    std::int32_t serverObjectId = -1;
    std::uint8_t storageKind = 0;  // EngineTown::StorageKind
    std::int16_t column = -1;      // its place in the storage's grid (-1: none)
    std::int16_t row = -1;
    // the object serialized (EngineObject::SaveXml through ObjectXmlCodec: a truck with its parts,
    // guns and their affixes, health; an item with its affixes, condition)
    std::vector<std::uint8_t> objectData;

    bool operator==(const SceneStorageItem&) const = default;
};

// The storages of one town, by the town's name: all its items, in parts (complete: the last).
struct SceneTownStorages
{
    std::string townName;
    std::vector<SceneStorageItem> items;
    bool complete = false;

    bool operator==(const SceneTownStorages&) const = default;
};

// A quest's state in the host's game (QuestState of EngineQuests), by the quest's name (every
// copy of the game has the same quests.xml).
struct SceneQuest
{
    enum class CompleteStatus : std::uint8_t  // QuestState::CompleteStatus
    {
        NotComplete = 0,
        Complete = 1,
        Failed = 2,
    };

    std::string questName;
    bool canBeGiven = false;
    bool taken = false;
    CompleteStatus completeStatus = CompleteStatus::NotComplete;
    std::int64_t takeTime = 0;  // the game time it was taken at (0: never)

    bool operator==(const SceneQuest&) const = default;
};

// An npc's spoken count in the host's game (EngineNpc), by the npc's object name.
struct SceneSpokenCount
{
    std::string npcName;
    std::int32_t spokenCount = 0;

    bool operator==(const SceneSpokenCount&) const = default;
};

// A story variable in the host's game (a TriggerVariable of LuaGame::StoryVariablesTrigger, what
// the scripts set and get), by its name. Numbers and texts only.
struct SceneStoryVariable
{
    enum class Type : std::uint8_t
    {
        Number = 0,  // number (a float or an id: the scripts' numbers)
        Text = 1,    // text
    };

    std::string name;
    Type type = Type::Number;
    float number = 0.0f;
    std::string text;

    bool operator==(const SceneStoryVariable&) const = default;
};

// Something the host's journal or map learned (StoryListener's records), as the game's scripts
// told it: a history or a book for the journal, a known level, a circle or a rectangle for the map.
struct SceneStoryRecord
{
    enum class Kind : std::uint8_t
    {
        History = 0,     // text: the history's text id
        Book = 1,        // text: the book's name id, bookText: its text id
        KnownLevel = 2,  // text: the level
        Circle = 3,      // text: the level; values: the origin's x, y, z, the radius
        Rect = 4,        // text: the level; values: x0, y0, width, height
    };

    Kind kind = Kind::History;
    std::string text;
    std::string bookText;
    std::array<float, 4> values{};

    bool operator==(const SceneStoryRecord&) const = default;
};

// A pair of sides' tolerance in the host's game (the relationship manager's, 0 .. 3: what one side
// thinks of the other; a pair has one, whichever side is first).
// A player who does not control its truck now, and why (PlayerControls::Reason bits: a shared
// cutscene, a talk with an npc, a town).
// A client's truck waiting at a town's gate (TownsManager), or the end of its wait.
struct SceneTownWait
{
    std::uint8_t playerId = 0;
    std::string townName;
    bool leaving = false;  // false: to enter
    bool allowed = false;  // TownTurn: it passes now

    bool operator==(const SceneTownWait&) const = default;
};

// A chat line of the host's (SceneEvent ChatNotice): its text id (ep_mp_Chat...) with the players'
// names; by: what did it (a destroyed truck's killer): each game names it in its own language
// (a player's name, a vehicle's shown name), with the text id + "By" then.
struct SceneNotice
{
    std::string textId;
    std::vector<std::string> names;  // at most NetworkProtocol::MaximumNoticeNames
    SharedVehicleReference by;

    bool operator==(const SceneNotice&) const = default;
};

// Why a client in the host's level has no truck yet (SceneEvent SpawnWaits).
enum class SpawnWait : std::uint8_t
{
    Queue = 0,      // others are placed first
    Cinematic = 1,  // a cinematic plays
    InTown = 2,     // the story teller is in a town
    NoTruck = 3,    // the story teller has no living truck
    NoPlace = 4,    // no free place next to the story teller
    Lobby = 5,      // the host holds its level until the host-role player starts the caravan adventure
};

struct ScenePlayerControl
{
    std::uint8_t playerId = 0;
    std::uint8_t reasons = 0;

    bool operator==(const ScenePlayerControl&) const = default;
};

struct SceneTolerance
{
    std::int16_t belong1 = 0;
    std::int16_t belong2 = 0;
    float tolerance = 0.0f;

    bool operator==(const SceneTolerance&) const = default;
};

// A town job's line in a talk: the host's job and the reply the host's game named its line.
struct SceneDialogJobLine
{
    std::int32_t serverQuestId = -1;
    std::string replyName;

    bool operator==(const SceneDialogJobLine&) const = default;
};

// A talk with an npc, as the host decides it (DialogsManager): its content to the speaker's game
// and, for a story talk, to the other members of its walker, who show it (the players of other
// walkers leave it out).
struct SceneDialogLine
{
    enum class Action : std::uint8_t
    {
        Start = 0,  // speakerId talks with npcName now: the npc says npcLine, the content follows
        Line = 1,   // the speaker picked replyName (a name of the dialogs' files): the npc answers npcLine
                    // (none: empty), the content follows
        End = 2,    // the talk with npcName ended (to the speaker: the host ended its job talk)
        Hover = 3,  // the reply line replyName (else at replyIndex) is under the speaker's mouse;
                    // none: replyIndex -1
        Open = 4,   // to the story teller (speakerId) only: the host's game opened a talk with
                    // npcName by itself (a script, a quest's or a job's arrival): it asks for it
        Busy = 5,   // to the other members of speakerId's walker: npcName talks with speakerId now
                    // (its talk button in their bars greyed)
        Free = 6,   // to the same members: that talk ended
    };

    Action action = Action::Start;
    std::uint8_t speakerId = 0;  // a PlayerId
    std::string npcName;         // the npc's object name
    std::string replyName;       // Line, Hover
    std::int8_t replyIndex = -1; // Hover: the line's place in the replies' list
    // Start, Line: the content
    bool jobTalk = false;                      // a job talk (its speaker's alone), else a story talk
    std::string npcLine;                       // the npc's line
    std::vector<std::string> replies;          // the player's replies offered after it, in order
    std::vector<SceneDialogJobLine> jobLines;  // the job list's lines

    bool operator==(const SceneDialogLine&) const = default;
};

// A town's job in the host's game (EngineDynamicQuests): what the clients' copy is made of.
struct SceneTownJob
{
    std::int32_t serverQuestId = -1;  // the host's object id of the job
    std::int8_t type = -1;          // EngineDynamicQuests::Create's type (the same in every game)
    std::uint8_t status = 0;        // DynamicQuest::Status
    std::int32_t reward = 0;
    std::string hirerName;          // the town's object name
    std::string targetName;         // what it is about, by its object name (a town), or ...
    SharedVehicleReference targetVehicle;  // ... a vehicle (World: a world vehicle; None: by name), or ...
    bool targetPlayerTruck = false;  // ... the game's player truck (a hunt's): in each game its own
    std::uint8_t takerId = 0xFF;    // the player who took it (a PlayerId; 0xFF: none): its walker does it
    float huntTime = -1.0f;         // a hunt's seconds since it was taken (-1: no hunt)

    bool operator==(const SceneTownJob&) const = default;
};

// A vehicle part's damage in the host's game, by its slot (EngineVehicle::GetPartHealth,
// GetPartGroups): the part's own health and its model's breakable groups, in their order.
struct ScenePartDamage
{
    struct Group
    {
        float health = 0.0f;
        std::uint8_t state = 0;  // the visual state it shows (0: whole)

        bool operator==(const Group&) const = default;
    };

    std::string slotName;  // VehiclePrototypes::ChassisSlot, CabinSlot, a gun's
    float health = -1.0f;  // the part's own health; -1: not sent (the chassis': the vehicle's health)
    // the host's part health or a group's health rose since it was last sent: a repair (the game
    // clears the part's bullet holes and raises every group); a client takes the host's values
    // then, otherwise only the ones below its own (its own shots' damage is not undone)
    bool repaired = false;
    std::vector<Group> groups;

    bool operator==(const ScenePartDamage&) const = default;
};

// Some parts' damage of one vehicle in the host's game.
struct SceneVehicleDamage
{
    SharedVehicleReference vehicle;
    std::vector<ScenePartDamage> parts;
    std::uint32_t brokenWheels = 0;  // all its shot wheels (EngineVehicle::GetBrokenWheels)

    bool operator==(const SceneVehicleDamage&) const = default;
};

// A hit on a vehicle part in the host's game as the part took it (VehiclePartHealthChangedEvent's
// hit): a client repeats it on its copy with the game's own hit (EngineVehicle::ReplayPartHit).
struct ScenePartHit
{
    std::string slotName;           // VehiclePrototypes::ChassisSlot, CabinSlot, a gun's
    SharedVehicleReference source;  // what did it (None: unknown, or a hit kept for a late joiner)
    std::array<float, 9> hit{};     // the hit vectors, in the part model's own space
    float amount = 0.0f;            // the hit group's health it took (0: the bullet hole, a broken group's fire)
    std::int32_t decal = 0;         // the bullet hole's kind

    bool operator==(const ScenePartHit&) const = default;
};

// Some hits on one vehicle's parts in the host's game, in their order.
struct SceneVehicleHits
{
    SharedVehicleReference vehicle;
    std::vector<ScenePartHit> hits;

    bool operator==(const SceneVehicleHits&) const = default;
};

// A boss object of the host's game (BossesManager): a boss, its station, its drone or a load its arm made. A client
// takes the object of its own game with that name (a boss a level script made, which the client's run of that
// script made too), else makes one of the prototype (what a boss made, by chance: no game shares its name); its
// moves then come as the host's (PhysicsMoves, Kind::Boss).
struct SceneBossObject
{
    std::int32_t serverObjectId = -1;
    bool removed = false;       // gone from the host's game: its copy goes too; nothing else is sent
    bool exploded = false;      // removed as it exploded (a boss's load): its copy explodes (EngineBoss::ExplodeLoad)
    std::string objectName;     // "" for none
    std::string prototypeName;
    std::int32_t belong = -1;
    Vector3 position;
    Quaternion rotation;

    // by each component: Vector3 and Quaternion have no operator==
    bool operator==(const SceneBossObject& other) const
    {
        return serverObjectId == other.serverObjectId && removed == other.removed && exploded == other.exploded &&
               objectName == other.objectName &&
               prototypeName == other.prototypeName && belong == other.belong && position.x == other.position.x &&
               position.y == other.position.y && position.z == other.position.z && rotation.x == other.rotation.x &&
               rotation.y == other.rotation.y && rotation.z == other.rotation.z && rotation.w == other.rotation.w;
    }
};

// A damage the host's game gave a boss object, as that object's Damage took it (EngineBoss::ReplayDamage): its own
// scaling, its parts' damage groups (the hit vectors in the hit part's space) and a death follow in the client.
struct SceneBossDamage
{
    std::int32_t serverObjectId = -1;
    float amount = 0.0f;
    std::int32_t type = 0;
    std::string partName;  // the hit part's slot name, "" for none
    std::array<float, 9> hit{};
    std::int32_t decal = 0;

    bool operator==(const SceneBossDamage&) const = default;
};

// An action a part of a host's boss object played (BossActionEvent): its copy's part plays it (EngineBoss::PlayAction).
struct SceneBossAction
{
    std::int32_t serverObjectId = -1;  // the boss object
    std::string partName;              // the part's slot name
    std::int32_t action = 0;           // the model's action index
    bool force = false;

    bool operator==(const SceneBossAction&) const = default;
};

// A host's boss's progress (BossProgressEvent): what the game's boss indicator shows of it, kept by its logic only.
struct SceneBossProgress
{
    std::int32_t serverObjectId = -1;
    std::int32_t state = 0;          // an index into its prototype's States
    std::int32_t explodedLoads = 0;  // the loads exploded in its arm in that state
    bool dead = false;               // past its last state: its logic set it dead

    bool operator==(const SceneBossProgress&) const = default;
};

// One scene event's fields. The alternatives' order in SceneEvent is the kind's number on the network.
namespace SceneEvents
{
    // a trigger's script the host ran
    struct Script
    {
        std::string triggerName;
        // The names of the vehicles it created. Not their prototypes: the builds' prototype indices
        // differ (the Community Patch and Remaster have different vehicle files).
        std::vector<std::string> vehicles;
        // the answers of the message boxes the host's script showed (Lua SpawnMessageBox: a travel
        // prompt), in their order: the clients' script gets them instead of showing its own
        std::vector<std::int8_t> messageBoxAnswers;
        // a personal trigger's, run for this player alone (PersonalScriptRuns::RunFor): sent to it only
        bool personalRun = false;

        bool operator==(const Script&) const = default;
    };

    // a part of the host's scene objects
    struct Objects
    {
        std::vector<SceneObject> objects;
        bool objectsComplete = false;  // the last part

        bool operator==(const Objects&) const = default;
    };

    // the breakable objects whose state changed
    struct Breakables
    {
        std::vector<SceneBreakable> breakables;

        bool operator==(const Breakables&) const = default;
    };

    // a part of the names of the breakable objects the host still has
    struct PresentBreakables
    {
        std::vector<std::uint32_t> presentBreakables;
        bool presentComplete = false;  // the last part

        bool operator==(const PresentBreakables&) const = default;
    };

    // the chests created, changed or removed
    struct Chests
    {
        std::vector<SceneChest> chests;

        bool operator==(const Chests&) const = default;
    };

    // a part of all of the host's chests
    struct PresentChests
    {
        std::vector<SceneChest> chests;
        bool presentComplete = false;  // the last part

        bool operator==(const PresentChests&) const = default;
    };

    // the gates' changes (opening, closing), or every town's when a truck spawns
    struct TownGates
    {
        std::vector<SceneTownGate> townGates;

        bool operator==(const TownGates&) const = default;
    };

    // the level's towns whose leave asks its scripts (EngineTown::IsLeaveAsked: Lua SetConditionalClosingForTown,
    // saved with the game), when a truck spawns: a script that listed one before the client's join (a level's start,
    // a loaded save's) never runs in its game
    struct TownLeaveQuestions
    {
        std::string levelName;
        std::vector<std::string> townNames;  // at most MaximumLeaveQuestionTowns

        bool operator==(const TownLeaveQuestions&) const = default;
    };

    // one town's changed articles (all of them when a truck spawns)
    struct TownArticles
    {
        SceneTownArticles townArticles;

        bool operator==(const TownArticles&) const = default;
    };

    // one tick's part losses, then debris rests, then the pieces the host's game removed (their copies go: a
    // client's game never removes one by itself)
    struct Debris
    {
        std::vector<ScenePartLoss> partLosses;
        std::vector<SceneBreakableDebris> breakableDebris;  // after the breakable objects' changes that made them
        std::vector<SceneDebrisRest> debrisRests;
        std::vector<std::int32_t> debrisRemoved;  // the host's object ids

        bool operator==(const Debris&) const = default;
    };

    // the quests that changed (in their order), shown as the game shows a change
    struct Quests
    {
        std::vector<SceneQuest> quests;

        bool operator==(const Quests&) const = default;
    };

    // all of the host's quests (in parts), written silently
    struct PresentQuests
    {
        std::vector<SceneQuest> quests;

        bool operator==(const PresentQuests&) const = default;
    };

    // the host's player's whole list of quest items: prototype names, in their order
    struct QuestItems
    {
        std::vector<std::string> questItems;

        bool operator==(const QuestItems&) const = default;
    };

    // changed spoken counts, or all of them when a truck spawns
    struct SpokenCounts
    {
        std::vector<SceneSpokenCount> spokenCounts;

        bool operator==(const SpokenCounts&) const = default;
    };

    // changed story variables, or all of them when a truck spawns
    struct StoryVariables
    {
        std::vector<SceneStoryVariable> storyVariables;

        bool operator==(const StoryVariables&) const = default;
    };

    // new story records, or all the host kept when a truck spawns
    struct StoryRecords
    {
        std::vector<SceneStoryRecord> storyRecords;

        bool operator==(const StoryRecords&) const = default;
    };

    // one town's whole storages (in parts) after a change, every town's when a truck spawns
    struct TownStorages
    {
        SceneTownStorages townStorages;

        bool operator==(const TownStorages&) const = default;
    };

    // the pairs of sides that changed; all of the host's (in parts, the first relationsReset) when
    // a truck spawns or the host's game read them all
    struct Relations
    {
        std::vector<SceneTolerance> tolerances;
        bool relationsReset = false;  // every pair of sides not in these parts has relationsBase
        float relationsBase = 0.0f;

        bool operator==(const Relations&) const = default;
    };

    // the parts that changed, or every damaged one when a truck spawns
    struct VehicleDamages
    {
        std::vector<SceneVehicleDamage> vehicleDamages;

        bool operator==(const VehicleDamages&) const = default;
    };

    // a line of a member's talk with an npc
    struct DialogLine
    {
        SceneDialogLine dialogLine;

        bool operator==(const DialogLine&) const = default;
    };

    // the jobs that changed; all of the host's (in parts) when a truck spawns
    struct TownJobs
    {
        std::vector<SceneTownJob> townJobs;
        bool townJobsAll = false;       // a part of all of the host's jobs
        bool townJobsComplete = false;  // ... the last one (a client's jobs not in them go)

        bool operator==(const TownJobs&) const = default;
    };

    // one tick's hits on vehicle parts (before that tick's VehicleDamages), or the kept ones (no
    // damage, no source) when a truck spawns, after its VehicleDamages
    struct VehicleHits
    {
        std::vector<SceneVehicleHits> vehicleHits;

        bool operator==(const VehicleHits&) const = default;
    };

    // all of the caravan's quests for a member that joined (in parts, the taken and finished ones
    // by take time), written silently, then put in its quest log as a saved game's load puts them
    struct ShareQuests
    {
        std::vector<SceneQuest> quests;

        bool operator==(const ShareQuests&) const = default;
    };

    // the host skipped the shared cutscene, every client skips it too (after the scripts before
    // it, which started it)
    struct CinematicSkipped
    {
        bool operator==(const CinematicSkipped&) const = default;
    };

    // the players' trucks hidden while a shared cutscene plays (after the scripts before it); none:
    // every truck shown again
    struct CinematicTrucks
    {
        std::vector<std::uint8_t> hiddenTrucks;  // PlayerIds, at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const CinematicTrucks&) const = default;
    };

    // every player who does not control its truck now and why (after the scripts before it); none:
    // every player does
    struct PlayerControls
    {
        std::vector<ScenePlayerControl> playersWithoutControl;  // at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const PlayerControls&) const = default;
    };

    // the players' trucks hidden inside the towns (TownGateKeeper: every one but the last one in;
    // that one too while its gate has a passage)
    struct TownTrucks
    {
        std::vector<std::uint8_t> hiddenTrucks;  // PlayerIds, at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const TownTrucks&) const = default;
    };

    // the players whose trucks pass through every other vehicle (entering a town with a gate,
    // inside it, leaving it; gate-blocking "ghost")
    struct TownGhosts
    {
        std::vector<std::uint8_t> hiddenTrucks;  // PlayerIds, at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const TownGhosts&) const = default;
    };

    // every client's truck waiting in line at a town's gate (town-gate-mode "queued"); each game
    // shows its player's
    struct TownQueue
    {
        std::vector<SceneTownWait> townWaits;  // at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const TownQueue&) const = default;
    };

    // one client's wait at a gate ended: its turn (allowed) or not (it left the line, the town does
    // not let its truck in)
    struct TownTurn
    {
        std::vector<SceneTownWait> townWaits;

        bool operator==(const TownTurn&) const = default;
    };

    // one client's entry / exit drive skipped by the host (its truck at the path's end in the
    // host's game): its game skips the cinematic
    struct TownSkip
    {
        std::vector<SceneTownWait> townWaits;

        bool operator==(const TownSkip&) const = default;
    };

    // a story talk's result took its speaker out of a town (the town's script throws the player out): the caravan's
    // other members inside that town leave it too, each through the gate in its turn (each wait: a member, the town)
    struct TownEject
    {
        std::vector<SceneTownWait> townWaits;

        bool operator==(const TownEject&) const = default;
    };

    // the clients in the level without a truck yet, each one's reasons the SpawnWait it waits for
    // (UserJoinQueue)
    struct SpawnWaits
    {
        std::vector<ScenePlayerControl> playersWithoutControl;  // at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const SpawnWaits&) const = default;
    };

    // a line every game shows in the chat (a player joined, left, its truck was destroyed)
    struct ChatNotice
    {
        SceneNotice notice;

        bool operator==(const ChatNotice&) const = default;
    };

    // a chat line the host sends one player alone (SendSceneEventTo): its first name is the player it comes from
    // (a money transfer's giver), shown in the caravan's colour
    struct PrivateNotice
    {
        SceneNotice notice;

        bool operator==(const PrivateNotice&) const = default;
    };

    // every player whose truck is inside a town (entering it to leaving it) and the town (leaving,
    // allowed false)
    struct TownPlayers
    {
        std::vector<SceneTownWait> townWaits;  // at most NetworkProtocol::MaximumCaravanMembers

        bool operator==(const TownPlayers&) const = default;
    };

    // the host's boss objects that appeared or went, or every one of them when a client enters its level
    struct BossObjects
    {
        std::vector<SceneBossObject> objects;  // at most NetworkProtocol::MaximumBossObjects

        bool operator==(const BossObjects&) const = default;
    };

    // damage the host's game gave its boss objects, in its order
    struct BossDamages
    {
        std::vector<SceneBossDamage> damages;  // at most NetworkProtocol::MaximumBossDamages

        bool operator==(const BossDamages&) const = default;
    };

    // actions its boss objects' parts played, in its order
    struct BossActions
    {
        std::vector<SceneBossAction> actions;  // at most NetworkProtocol::MaximumBossActions

        bool operator==(const BossActions&) const = default;
    };

    // its bosses' progress that changed, or every one of them when a client enters its level
    struct BossProgress
    {
        std::vector<SceneBossProgress> progress;  // at most NetworkProtocol::MaximumBossProgress

        bool operator==(const BossProgress&) const = default;
    };

    // its boss's arm took a load at its hand or let it go (BossArmHoldEvent): the client's arm holds its copy at its own
    // hand meanwhile, where its own animation has it, not where the server's moves put the load a moment later
    struct BossArmHold
    {
        std::int32_t serverObjectId = -1;  // the boss
        std::int32_t serverLoadId = -1;    // the held load, -1: none any more

        bool operator==(const BossArmHold&) const = default;
    };

    // the host's turrets that changed (target, health, death), or every one of them when a client
    // enters its level
    struct StaticAutoGuns
    {
        std::vector<StaticAutoGunState> staticAutoGuns;  // at most NetworkProtocol::MaximumStaticAutoGuns

        bool operator==(const StaticAutoGuns&) const = default;
    };

    // the host's whole journal when a client's truck spawns: its histories and its books, each as the
    // game's save writes them (EngineQuests::SaveJournal through ObjectXmlCodec, at most
    // NetworkProtocol::MaximumJournalBytes); empty: the host's game could not read that list
    struct Journal
    {
        std::vector<std::uint8_t> histories;
        std::vector<std::uint8_t> books;

        bool operator==(const Journal&) const = default;
    };
}

using SceneEvent = std::variant<SceneEvents::Script,
                                SceneEvents::Objects,
                                SceneEvents::Breakables,
                                SceneEvents::PresentBreakables,
                                SceneEvents::Chests,
                                SceneEvents::PresentChests,
                                SceneEvents::TownGates,
                                SceneEvents::TownArticles,
                                SceneEvents::Debris,
                                SceneEvents::Quests,
                                SceneEvents::PresentQuests,
                                SceneEvents::QuestItems,
                                SceneEvents::SpokenCounts,
                                SceneEvents::StoryVariables,
                                SceneEvents::StoryRecords,
                                SceneEvents::TownStorages,
                                SceneEvents::Relations,
                                SceneEvents::VehicleDamages,
                                SceneEvents::DialogLine,
                                SceneEvents::TownJobs,
                                SceneEvents::VehicleHits,
                                SceneEvents::ShareQuests,
                                SceneEvents::CinematicSkipped,
                                SceneEvents::CinematicTrucks,
                                SceneEvents::PlayerControls,
                                SceneEvents::TownTrucks,
                                SceneEvents::TownGhosts,
                                SceneEvents::TownQueue,
                                SceneEvents::TownTurn,
                                SceneEvents::TownSkip,
                                SceneEvents::SpawnWaits,
                                SceneEvents::ChatNotice,
                                SceneEvents::TownPlayers,
                                SceneEvents::StaticAutoGuns,
                                SceneEvents::Journal,
                                SceneEvents::PrivateNotice,
                                SceneEvents::TownLeaveQuestions,
                                SceneEvents::TownEject,
                                SceneEvents::BossObjects,
                                SceneEvents::BossDamages,
                                SceneEvents::BossActions,
                                SceneEvents::BossProgress,
                                SceneEvents::BossArmHold>;

namespace NetworkProtocol
{
    class ByteWriter;
    class ByteReader;

    // A scene event's bytes: its kind (its index in SceneEvent), then that kind's fields (SceneEventPackets.cpp).
    void WriteSceneEvent(ByteWriter& writer, const SceneEvent& sceneEvent);
    bool ReadSceneEvent(ByteReader& reader, SceneEvent& sceneEvent);
}
