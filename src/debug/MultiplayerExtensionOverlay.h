// MultiplayerExtensionOverlay.h
//
// The SDK's ImGui window (tool "imgui": ~ shows it with the mouse, Insert gives the mouse back to
// the game and takes it again) with the co-op state. A release build shows it to an admin only
// (its admin commands), without the Bots tab and the test votes, which only
// MULTIPLAYER_EXTENSION_DEBUG builds have (and show the window to every player); the Admin tab's
// server window Show / Hide when the server lets this player (coop-mode.toml's server-view-expose,
// the host-role player; a Debug server: every admin). In tabs:
//   Info     this player (role, name, ping, frames per second, position, money) and the host
// Admin, Players and Bots are shown to admins only (the host-role player, every player with the host's
// [coop] all-player-admins - the host tells a client in Welcome - and a dedicated server's own shown window):
//   Admin    the own truck - teleport (to coordinates or the aim point), repair, set money (a
//            client's go to the host as admin commands)
//   Players  every player (selectable, with its truck's health), the vehicle actions for the
//            selected player's truck, their money, and the truck's state below the buttons; its
//            Change Truck opens the Truck Change window for that player: a new truck of a type,
//            a part on a slot (those the game lets on it), items into or out of the trunk
//   Bots     the host's debug bots (DebugBotsManager) - spawn one, remove all; the
//            selected one: the same vehicle actions, remove, behaviour mode, and its state
//   Console  its Game tab: the log (not in front at the start); its SyncInspector tab
// The vehicle actions (both lists): teleport to the selected vehicle or it to the own truck,
// repair (full), set health, set fuel, refuel, restock ammo, change side (the belongs listed in
// the colour of their relationship to the own truck: green friendly, gray neutral, red enemy).
// The mode publishes a copy of the state every tick and takes the buttons' requests
// (TakeRequests); the overlay draws on the thread that draws.

#pragma once

#include "debug/SyncInspector.h"
#include "math/MathTypes.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"
#include "tools/imgui/ImGuiProvider.h"

#include <chrono>
#include <cstddef>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <string>
#include <utility>
#include <vector>

class MultiplayerExtensionOverlay : public ImGuiProvider
{
public:
    // What the overlay shows, copied from the mode every tick.
    struct Status
    {
        // A vehicle as this game has it (a player's truck: the own one or a puppet; a bot: the
        // host's own or a client's copy).
        struct Vehicle
        {
            bool exists = false;
            int objectId = -1;            // in this game
            std::string prototypeName;
            float health = 0.0f;
            float maximumHealth = 0.0f;
            float fuel = -1.0f;           // -1: no chassis
            float maximumFuel = -1.0f;
            int belong = 0;               // its side (relationship.xml)
            int relationship = 0;         // EngineGame::Relationship of the own truck's side to it
            Vector3 position;
            struct Gun
            {
                std::string prototypeName;
                int shellsInCharge = 0;
                int chargeSize = 0;
                int shellsInPool = 0;
                int fullShellsInPool = 0;
            };
            std::vector<Gun> guns;        // weapons (gadgets left out)
        };

        struct Player
        {
            int playerId = 0;
            std::string name;
            bool hostRole = false;         // the player with the host role
            bool leader = false;           // leads the caravan
            bool storyTeller = false;      // the caravan's story teller
            bool local = false;            // this game's player
            double ping = -1.0;            // seconds (-1: not known here)
            bool destroyed = false;
            double secondsSinceState = 0.0;
            std::int32_t money = -1;       // -1: not known here
            bool invincible = false;       // an admin's SetInvincible
            bool noCollision = false;      // an admin's SetNoCollision
            Vehicle vehicle;
        };

        struct Bot
        {
            int objectId = -1;             // the host's
            std::string name;
            int behaviour = -1;            // NetworkProtocol::BotBehaviour (-1: not known here, a client)
            bool destroyed = false;
            Vehicle vehicle;
        };

        // A side the side list offers, and what the own truck's side thinks of it.
        struct Side
        {
            int belong = 0;
            int relationship = 0;          // EngineGame::Relationship
        };

        std::string moduleVersion;
        bool networkRunning = false;       // the co-op module runs
        bool sessionStarted = false;       // hosting or a client (else the game plays alone)
        bool host = false;
        bool connected = false;
        bool admin = false;                // this player may give admin commands
        int localPlayerId = 0;
        std::string localPlayerName;
        std::string serverName;            // client: the server list's name and address; host: the port
        double serverPing = -1.0;            // client: seconds (-1: not known)
        float serverTicksPerSecond = -1.0f;  // admin client: the host's level ticks per second (-1: none)
        bool serverViewExposed = false;      // client: the server lets this player show its window
        bool dedicatedServer = false;        // this game is a dedicated server (its window may be shown)
        bool hasLocalVehicle = false;
        Vector3 localPosition;
        std::string localVehicleFailure;
        std::int32_t localMoney = -1;      // -1: not readable

        std::vector<Player> players;       // the own player first
        std::vector<Bot> bots;
        std::vector<Side> sides;           // by belong
        std::size_t puppetCount = 0;
        unsigned snapCount = 0;
        std::size_t worldVehicleCount = 0;
        unsigned long long tickCount = 0;
        std::optional<std::deque<SyncInspector::Line>> syncInspector;  // nothing: disabled

        // What the Truck Change window offers for its player's truck as this game has it: prototype
        // names, as the admin commands carry them.
        struct TruckOptions
        {
            struct Slot
            {
                std::string name;
                bool body = false;                 // a cabin's or basket's (never taken off)
                std::string part;                  // its part now (empty: none)
                std::vector<std::string> fitting;  // the parts the game lets on it
            };
            // names in categories: a tree in the window's list
            struct Category
            {
                std::string name;
                std::vector<Category> categories;
                std::vector<std::string> names;
            };
            int playerId = -1;
            bool truckFound = false;  // the player's truck is in this game
            // the trucks' kinds (the abstract vehicle prototypes the others derive from: a new truck of
            // one gets its default parts), and the prototypes a truck is made of, by their kind
            std::vector<std::string> kinds;
            Category prefabs;
            Category items;  // what a trunk takes: weapons by class and size, gadgets, wares, quest items
            std::vector<Slot> slots;
            std::vector<std::pair<std::string, int>> trunk;  // its items and amounts
        };
        std::shared_ptr<const TruckOptions> truckOptions;  // null: the window is closed or not read yet
    };

    // What a button asks for, done by the mode on the game's thread.
    struct Request
    {
        enum class Kind
        {
            TeleportToPosition,   // the own truck to position
            TeleportToAimPoint,   // the own truck to where it aims
            TeleportToVehicle,    // the own truck next to target
            TeleportVehicleHere,  // target next to the own truck
            TeleportToNavPoint,   // target to the level map's nav point (the caravan's when shared), on the ground
            Repair,               // target gets its full health (its parts too)
            SetHealth,            // target's health is amount
            SetFuel,              // target's fuel is amount
            Refuel,               // target's fuel is its maximum
            RestockAmmo,          // target's guns are full
            SetSide,              // target's belong is belong
            SetMoney,             // target's player has amount money
            SpawnBot,             // a new bot in front of the own truck
            RemoveAllBots,
            RemoveBot,            // the bot target
            SetBotBehaviour,      // the bot target drives as behaviour
            StartTestVoteHalf,    // host: a test vote of its caravan, passed by half of the members
            StartTestVoteAll,     // ... passed by every member
            ShowServerView,       // client: the dedicated server's window shown (amount 1) or hidden (0)
            WatchPlayer,          // host: its shown window's camera follows target's truck
            SetSoundVolume,       // dedicated server: every sound at amount (0..1) of the options' volumes
            ShowTruckOptions,     // the Truck Change window shows target's player (None: it closed)
            ChangeTruck,          // target's player gets a new truck of prototypeName
            SetPart,              // ... prototypeName on slotName (empty: the slot's part off)
            AddItems,             // ... amount items of prototypeName into its trunk
            RemoveItems,          // ... out of it
            ResetInfectionZones,  // the host's infection zones' timers at their wait (they send their gangs again)
            ReloadScripts,        // this game's triggers file (server\scripts\server_global.xml) read again
            SetInvincible,        // target's player's truck invincible (amount 1) or not (0)
            SetNoCollision,       // ... without collisions (amount 1) or with them (0)
            CaravanTeleport,      // the caravan's other members next to the story teller's truck
            KickPlayer,           // target's player out of the session (it may join again)
            BanPlayer,            // ... and banned (the server's banned.toml)
        };

        Kind kind = Kind::Repair;
        SharedVehicleReference target;  // a player's truck or a bot (the host's object id)
        Vector3 position;
        float amount = 0.0f;
        int belong = 0;
        NetworkProtocol::BotBehaviour behaviour = NetworkProtocol::BotBehaviour::NoMove;
        std::string prototypeName;
        std::string slotName;
    };

    // The state to show from now on (game thread).
    void Publish(const Status& status);

    // The buttons pressed since the last call (game thread).
    std::vector<Request> TakeRequests();

protected:
    const char* GetWindowTitle() const override { return "Multiplayer extension"; }
    bool DrawsLogBelowContent() const override { return false; }
    bool MayShow() const override;
    void DrawContent() override;

private:
    // What the vehicle actions of one list (Players, Bots) keep between frames.
    struct VehicleActionInputs
    {
        float health = 1000.0f;
        float fuel = 100.0f;
        int belong = EngineGame::PlayerBelong;
    };

    void DrawInfo(const Status& status, double secondsSincePublish);
    void DrawAdmin(const Status& status);
    void DrawPlayers(const Status& status);
#ifdef MULTIPLAYER_EXTENSION_DEBUG
    void DrawBots(const Status& status);
#endif
    // The actions both lists have for the selected vehicle (target: none selected when its kind
    // is None); own: it is this player's truck (no teleport to itself).
    void DrawVehicleActions(const Status& status, const SharedVehicleReference& target, bool own,
                            VehicleActionInputs& inputs);
    void DrawSideCombo(const Status& status, int& belong);
    // The admin's invincibility and no collision of a player's truck, each button the opposite of what it is now
    // (player: none selected when null).
    void DrawTruckStateButtons(const Status::Player* player, const std::string& idSuffix);
    void DrawVehicleInfo(const Status& status, const Status::Vehicle& vehicle);
    void DrawTruckChange(const Status& status);
    void ShowTruckChange(int playerId);
    void AddRequest(const Request& request);

    mutable std::mutex statusMutex;
    Status publishedStatus;
    bool statusPublished = false;
    std::chrono::steady_clock::time_point publishTime;
    std::vector<Request> requests;

    // the inputs (the thread that draws only)
    float teleportPosition[3] = {0.0f, 0.0f, 0.0f};
    int ownMoney = 10000;
    int selectedPlayerId = -1;
    VehicleActionInputs playerInputs;
    int playerMoney = 10000;
    int selectedBotId = -1;
    VehicleActionInputs botInputs;
    int botBehaviour = static_cast<int>(NetworkProtocol::BotBehaviour::FollowNearPlayer);
    float soundVolume = 100.0f;  // dedicated server: percent of the options' volumes
    // the Truck Change window
    bool truckWindowOpen = false;
    int truckPlayerId = -1;
    std::string chosenKind;
    std::string chosenTruck;
    std::map<std::string, std::string> chosenParts;  // by slot
    std::string chosenItem;
    int itemAmount = 1;
    char nameFilter[64] = {};  // the open list's filter
};
