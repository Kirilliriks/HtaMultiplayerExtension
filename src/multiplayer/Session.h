// Session.h
//
// The network side of co-op for any number of players, the part both roles have: ServerSession is the server's (the
// hidden hta.exe -mode=coop that runs the shared world), ClientSession a player's game connected to it.
//
// Each game drives its own truck. Every tick a client sends its truck's state to the server, which relays each one
// to all other clients, so every game knows every other player's truck. The server is no player: it has no truck,
// no name, no vote and no life; the players are its clients, ids from 1 (0 is the server in messages). A client
// whose connection ends (it left, or the transport heard nothing from it for a while) is gone. The client that hosted
// the co-op (Host Cooperative: its Hello has the server's key, ServerSession::SetHostRoleKey) has the host role (it
// leads the caravan and starts the game; ServerSession::GetHostRolePlayerId, ClientSession::IsLocalHostRole); when it
// leaves, the server is done (ServerSession::HasHostRoleLeft: the server's game closes it).
//
// The server decides every truck's health, fuel and shells: its puppet of a client's truck takes the hits, burns the
// fuel and fires the shells in its game, and the client follows what the server sends (ServerSession::
// SetPlayerHealth); repairs in the client's game go the other way (the State's healing), refills are town deals the
// server checks. It also owns the world vehicles (every vehicle that is not a player's truck): it sends their states
// to the clients (ServerSession::SendWorldVehicles), which only show them. And it alone runs the scene scripts: the
// scripts it ran go to every client as scene events (ServerSession::SendSceneEvent).
//
// Joining (co-op): the server plays a level and tells every client its name (Welcome, LevelChange, with a number that
// counts the server's level loads). The client waits where it is (the main menu) until the server's UserJoinQueue
// lets it in (ServerSession::AdmitPlayer: Join). Then it loads that level fresh (ClientSession::TakeLevelToLoad), says
// when it is ready there (SetLocalLevel / SetLocalReady in its Hello): from then on it gets the server's world - the
// other trucks, the world vehicles, the scene events, ... (ServerSession::SetClientJoinedHandler then) - and keeps
// it, truck or not; what is its own truck's (the given inventory, rewards) waits for that truck. The UserJoinQueue
// picks a place next to the story teller and sends it (ServerSession::SendSpawn); the client keeps it until its truck
// is there (ClientSession::GetSpawn, then SetSpawned).
//
// Trucks' lives: the server alone decides that a player's truck is destroyed (ServerSession::SetPlayerDestroyed: its
// puppet died in the server's game, or the client's truck died in its own - its State has no health left) and tells
// everyone (PlayerLives). A destroyed player sends no states; it watches a living teammate and may ask for a new truck
// (ClientSession::RequestRespawn), which waits for a place with the joining players (ServerSession::
// GetPlayersWaitingForPlace: one queue for joins and respawns). Every truck counts as a life of its player (Spawn's
// life), so news of a truck before does not destroy the new one. Once every player's truck is destroyed the caravan
// is (IsCaravanDestroyed), until the server loads a level.
//
// Admins: every client when the server's settings say so (ServerSession::SetAllPlayersAdmins, [coop]
// all-player-admins; a client learns it from its Welcome), the host-role player always. An admin's command
// (SendAdminCommand: teleport a vehicle, repair it, set its health, fuel, shells or team, set a player's money, the
// debug bots) is done by the game it concerns (SetAdminCommandHandler): a player's teleport or money in that player's
// game, a team in every game, the rest by the server (it decides health, fuel and shells and runs the world
// vehicles). A client's goes to the server, which sends it on.
//
// Money: the server's record decides it (ServerSession::GetPlayerMoney, the co-op save); no client reports its own.
// A Spawn gives the record to the player's game. The server changes it with what a town deal costs, what the
// player's story walker's dialogs and quests give or take (ServerSession::GiveReward, PlayerReward; ClientSession::
// SetRewardHandler), an admin's command, a money transfer, and a level script's money (ServerSession::
// AddPlayerMoney: each game runs that script for its own player).
//
// Ping: the transport's round trip time to each connection (GetPing).
//
// Caravan: the server's game keeps the caravan (Caravan: the party, its members and leader) and gives it to the
// session when it changes (ServerSession::SetCaravan); every playing client gets it (ClientSession::
// SetServerCaravanHandler). A client that leads it asks the server to give the leadership to another member
// (ClientSession::RequestLeaderChange); the server's game decides (ServerSession::SetLeaderChangeHandler).
//
// Inventory, towns, guns, dialogs, votes, cutscene skips, voice: a client's request goes to the server
// (ClientSession::Request...), the server's game decides with its puppet of the client's truck and answers
// (ServerSession::Take... / Answer... or a handler), the client gets the answer. Each kind waits for the answer to
// the request before it (one at a time, in order).
//
// Chat: a line a player writes (ClientSession::SendChat) goes to the server, which sends it on to the other playing
// clients. Every game gets the lines (its own too) in order, each once (SetChatHandler).
//
// The messages go over the transport's connections (NetworkTransport: GameNetworkingSockets): reliable ones arrive
// once and in order, the transport sends them again until they do; only the trucks' and the world's states (sent
// every tick) are unreliable.
//
// The session does not touch the game; VehiclesManager turns GetRemotePlayers() into trucks, WorldVehiclesManager
// turns ClientSession::GetWorldVehicles() into the clients' copies, SceneManager runs ClientSession::
// TakeSceneEvents() on the clients.

#pragma once

#include "network/NetworkAddress.h"
#include "network/NetworkProtocol.h"
#include "network/NetworkTransport.h"

#include <cstdint>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

struct RemotePlayer
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    bool hasVehicle = false;
    VehicleSnapshot vehicle;
    VehicleAppearance appearance;    // client: as the server sent it (another player's truck)
    unsigned appearanceVersion = 0;  // counts changes; 0 = none received yet
    // server: its truck as the server has it (the server decides the whole truck, the client reports none of it):
    // its spawn's, then changed only by what the server checked (the inventory window, chests, town deals); its
    // puppet has it, every client gets it
    std::optional<VehicleAppearance> puppetAppearance;
    std::uint32_t lastSequence = 0;
    double lastStateTime = 0.0;  // local time the last state arrived
    // local time its game read the last state (the sender's clock placed on this one's, see StoreState): the age of
    // what the state says, steady however late each one arrives
    double stateTime = 0.0;
    double clockOffset = 0.0;    // this clock minus the sender's, by its quickest delivery
    float healing = 0.0f;        // all the health its truck gained in its own game (State)
    CameraAngles camera;         // its camera (a client's State)
    float serverHealth = -1.0f;    // server: its truck's health as the server decides it (-1: not yet)
};

// a chat line and who wrote it
struct ChatLine
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::string text;
};

// Where the server puts a player's truck, and which truck it is: the server sends it (ServerSession::SendSpawn),
// the player's game takes it (ClientSession::GetSpawn).
struct SpawnOrder
{
    Vector3 position;
    Quaternion rotation;
    // server: the serialized truck's prototype, the server's record of the player's truck (not sent: the client's
    // truck is made of the serialized truck alone)
    std::string prototypeName;
    CameraAngles camera;   // the camera the player had there (co-op save); not known: as the game puts it
    std::uint32_t life = 0;  // which of the player's trucks it is (the server counts them)
    std::string townName;    // the town it starts inside (empty: outside)
    std::int32_t money = -1; // the player's money (co-op save, or as the server keeps it); -1: not known
    // the truck serialized (EngineObject::SaveXml: its parts, guns, trunk, affixes and damage; the co-op save's, the
    // level's own truck, or a new one the server made: every spawn carries one)
    std::string serializedTruck;
};

class Session
{
public:
    // a longer gap between two Updates is this game's own stall (a level load): its clock stood still with it
    static constexpr double StallSeconds = 2.0;

    using LogFunction = std::function<void(const std::string& message)>;

    // A player's profile character (see EngineCharacters.h): a model id (empty: none), skin and cfg.
    struct PlayerCharacter
    {
        std::string model;
        int skin = 0;
        int cfg = 0;

        bool operator==(const PlayerCharacter&) const = default;
    };

    // What the host-role player's game asks the server's game to do (save, load, a new game, close the server):
    // ClientSession::SendHostRoleCommand, ServerSession::SetHostRoleCommandHandler.
    struct HostRoleCommand
    {
        NetworkProtocol::HostRoleCommandKind kind = NetworkProtocol::HostRoleCommandKind::Save;
        std::string saveName;
        std::string saveDescription;
        bool quickSave = false;
    };

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;
    virtual ~Session() = default;

    // Receives everything waiting, removes the players whose connection ended and does the role's tick (a client
    // sends its truck once spawned). now is in seconds.
    void Update(double now, const VehicleSnapshot* localVehicle);
    // Tells the others this game leaves.
    void Stop();

    // handler is told, right where it changes, that what the players see of the session may have changed: the join
    // step, the connection (a client came or went, the server answered or was lost), a player's name, the players
    // waiting for a place, the trucks' lives. It must not show a modal window then (the session is in the middle of
    // its work): it schedules that.
    void SetStateHandler(std::function<void()> handler) { stateHandler = std::move(handler); }
    // Told as the session starts (hosting, connecting) and as it stops (true: started).
    void SetStartedHandler(std::function<void(bool started)> handler) { startedHandler = std::move(handler); }

    // The name and the character the other players see (a client's Hello carries them). Kept across restarts.
    void SetLocalPlayerName(const std::string& name);
    void SetLocalCharacter(const PlayerCharacter& character);

    // The players whose truck is destroyed (the server's decision; a client has the server's latest).
    const std::vector<NetworkProtocol::DestroyedPlayer>& GetDestroyedPlayers() const { return destroyedPlayers; }
    bool IsPlayerDestroyed(PlayerId playerId) const;
    // This game's player's truck is destroyed (a client: its truck now, not one before; the server has none).
    virtual bool IsLocalPlayerDestroyed() const { return false; }
    // Every player's truck is destroyed: nobody can respawn; until the server loads a level.
    bool IsCaravanDestroyed() const { return caravanDestroyed; }

    // This game's player may give admin commands (a client when the server said so; the server has no player).
    virtual bool IsLocalAdmin() const = 0;
    // The server's settings: who may skip a shared cutscene, the voice chat of its players (the server's own, a
    // client's from its Welcome), whether the SyncInspector runs (a change raises the state handler).
    virtual NetworkProtocol::CinematicSkipMode GetServerCinematicSkipMode() const = 0;
    virtual NetworkProtocol::VoiceChatMode GetServerVoiceChatMode() const = 0;
    virtual float GetServerLocalVoiceDistance() const = 0;
    virtual bool IsSyncInspectorEnabled() const = 0;

    // The caravan's own nav point of a level (NavPoint), the squares of a level map shown (MapCells), a town's prices
    // kept for the level map (TownPrices): the server's handler gets a playing client's (its player id), a client's
    // the server's (the member who set it, 0 for the server's own).
    using NavPointHandler = std::function<void(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint)>;
    void SetNavPointHandler(NavPointHandler handler) { navPointHandler = std::move(handler); }
    using MapCellsHandler = std::function<void(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells)>;
    void SetMapCellsHandler(MapCellsHandler handler) { mapCellsHandler = std::move(handler); }
    using TownPricesHandler =
        std::function<void(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices)>;
    void SetTownPricesHandler(TownPricesHandler handler) { townPricesHandler = std::move(handler); }

    // An admin command of this game (its admin and number are filled in here): done in this game when it is for it
    // (the admin command handler, at once), else sent on (a client's to the server, the server's to the client it
    // concerns). False when this game may not give one.
    virtual bool SendAdminCommand(NetworkProtocol::AdminCommand command) = 0;
    // handler gets each admin command this game does, as it comes, in order, each once: a client the ones for its own
    // truck's teleport and its money, and every team; the server every other one too (on the puppets of the clients'
    // trucks and on the world vehicles).
    using AdminCommandHandler = std::function<void(const NetworkProtocol::AdminCommand& command)>;
    void SetAdminCommandHandler(AdminCommandHandler handler) { adminCommandHandler = std::move(handler); }

    // How long a datagram takes to that player and back (seconds; nothing before the first Pong): the server knows
    // every client's, a client the server's (ServerPlayerId, its own id too) and, an admin, the others' (ServerStats).
    virtual std::optional<double> GetPing(PlayerId playerId) const = 0;
    // How far ahead of its newest state a vehicle of that player's game is drawn: a state's time is placed on the
    // fastest arrival, which leaves the way here out of its age, half a ping. The own player's id: the way from the
    // server. 0.1 s while the ping is not known.
    double GetStateLeadSeconds(PlayerId playerId) const { return GetPing(playerId).value_or(0.2) / 2.0; }

    // Every player this game knows of, the own one too (the server: its clients, also those still joining; a client:
    // the players the server told it of), by id.
    virtual std::vector<PlayerId> GetPlayerIds() const = 0;
    // A player's name (empty: unknown): the server knows its clients' from their Hello, a client gets every player's
    // from the server (PlayerName). The own one is SetLocalPlayerName's.
    virtual std::string GetPlayerName(PlayerId playerId) const = 0;
    // A player's profile character (no model: unknown), as GetPlayerName's name.
    virtual PlayerCharacter GetPlayerCharacter(PlayerId playerId) const = 0;

    bool IsStarted() const { return started; }
    // The server: a client is connected; a client: the server answered and is not lost.
    virtual bool IsConnected() const = 0;
    PlayerId GetLocalPlayerId() const { return localPlayerId; }
    const std::map<PlayerId, RemotePlayer>& GetRemotePlayers() const { return remotePlayers; }

    // The players away from their games (the server's word on a client), and whether their trucks are protected.
    bool IsPlayerAfk(PlayerId playerId) const { return afkPlayers.contains(playerId); }
    const std::set<PlayerId>& GetAfkPlayers() const { return afkPlayers; }
    bool AreAfkTrucksProtected() const { return afkTrucksProtected; }
    // handler gets each player that went AFK (true) or came back (false).
    void SetAfkHandler(std::function<void(PlayerId playerId, bool afk)> handler) { afkHandler = std::move(handler); }

    // The players whose trucks an admin made invincible or without collisions (AdminAction SetInvincible,
    // SetNoCollision; the server's word on a client).
    bool IsPlayerInvincible(PlayerId playerId) const { return invinciblePlayers.contains(playerId); }
    const std::set<PlayerId>& GetInvinciblePlayers() const { return invinciblePlayers; }
    bool HasPlayerNoCollision(PlayerId playerId) const { return noCollisionPlayers.contains(playerId); }
    const std::set<PlayerId>& GetNoCollisionPlayers() const { return noCollisionPlayers; }
    // handler: either of them changed.
    void SetAdminTruckStatesHandler(std::function<void()> handler) { adminTruckStatesHandler = std::move(handler); }

    // handler gets every chat line (this game's player's too) as it comes, in order, each once.
    void SetChatHandler(std::function<void(const ChatLine& line)> handler) { chatHandler = std::move(handler); }
    // The text without colour tags ('@'), format markers ('%'), line breaks ('|') and control characters (the game's
    // fading messages would read them), the spaces at both ends and anything beyond NetworkProtocol::MaximumChatLength.
    static std::string SanitizeChatText(std::string_view text);
    // A player's name as every game shows it: its first NetworkProtocol::MaximumPlayerNameLength characters, cleaned
    // as a chat line is (SanitizeChatText). A client's own name is cleaned so, and on the server the name of every
    // Hello (a client's game may not have): the names the sessions keep need no cleaning where they are shown.
    static std::string CleanPlayerName(std::string_view name);
    // A nickname as two nicknames that count as the same compare (any case, windows-1251 letters too).
    static std::string FoldNickname(std::string_view nickname);

    // Whether a counted message (incoming: its sender's sequence) is newer than the newest one taken (last): its
    // sequence is higher, or lower by SequenceRestartGap or more - its sender counts from the start again.
    static constexpr std::uint32_t SequenceRestartGap = 1000;
    static bool IsNewerSequence(std::uint32_t incoming, std::uint32_t last)
    {
        return incoming > last || last - incoming >= SequenceRestartGap;
    }

    // This game's prototypes' names in id order, asked for when they are needed (the server sends them to a joining
    // client; a client compares them with the server's, ClientSession::SetPrototypeRedirection).
    using PrototypeNamesSource = std::function<std::vector<std::string>()>;
    void SetPrototypeNamesSource(PrototypeNamesSource source) { prototypeNamesSource = std::move(source); }

    // Of messages read at once (a stall: a deactivated window, a level load), the ones replaced by a newer one of the
    // same sender and stream (true): the unreliable States and WorldVehicles ticks, the VoiceFrames but the last; the
    // reliable ones and the PhysicsMoves never.
    static std::vector<bool> FindStaleMessages(
        const std::vector<std::pair<NetworkAddress, NetworkProtocol::Message>>& messages);

    // Every message of this protocol that could not be read and was dropped (each one, as ReportDropped logs them)
    void SetDroppedMessageHandler(std::function<void(const std::string& sender, const std::string& failure)> handler)
    {
        droppedMessageHandler = std::move(handler);
    }

protected:
    Session() = default;

    // Admin commands one way (to the server, or to one client): numbered, each done in order, once.
    struct AdminCommandChannel
    {
        std::uint32_t nextNumber = 1;
        std::uint32_t lastReceivedNumber = 0;  // the other way: the newest done
    };
    using Delivery = NetworkTransport::Delivery;

    // The shared part of a start, after the role's own state is reset: the transport, the log, this game's first
    // player id; then the started handler.
    void Begin(NetworkTransport& transport, LogFunction log, PlayerId firstLocalPlayerId);
    // The role's part of Update, after the messages were received.
    virtual void UpdateRole(double now, const VehicleSnapshot* localVehicle) = 0;
    // The role's Leave (Stop).
    virtual void SendLeave() = 0;
    // The local name or character changed while started (a client tells the server: its Hello).
    virtual void OnLocalPlayerChanged() {}
    // A message received (not stale).
    virtual void HandleMessage(const NetworkAddress& source, NetworkProtocol::Message& message, double now) = 0;
    // A connection that ended (its peer closed it, it went silent, or the transport closed it), in its place among the
    // messages: after the ones its peer sent before, before what the peer's next connection sends.
    virtual void OnConnectionClosed(const NetworkTransport::Closed& closed) = 0;
    // A message of this protocol that could not be read, or a part of one (a scene event), is dropped: every one
    // counts, the log tells of the first of a kind at once and then at most every DroppedLogSeconds, with how many it
    // did not tell of.
    void ReportDropped(const NetworkAddress& source, const std::string& failure, double now);
    // A player's first State came (its RemotePlayer is new).
    virtual void OnFirstState([[maybe_unused]] RemotePlayer& player) {}

    virtual void SendTo(const NetworkAddress& destination, const NetworkProtocol::Message& message,
                        Delivery delivery = Delivery::Reliable);
    void ReceiveMessages(double now);
    void StoreState(PlayerId playerId, const NetworkProtocol::StatePacket& message, double now);
    void QueueAdminCommand(AdminCommandChannel& channel, const NetworkAddress& destination,
                           NetworkProtocol::AdminCommand command);
    // A command that arrived on that channel: true when it is the next one (done now, once).
    static bool AcceptAdminCommand(AdminCommandChannel& channel, const NetworkProtocol::AdminCommandPacket& message);
    void ReportStateChanged() const
    {
        if (stateHandler)
        {
            stateHandler();
        }
    }
    // The time a state was read in its sender's game, on this clock (see Session.cpp).
    static double PlaceSentTime(double& offset, bool restart, std::uint32_t sentMilliseconds, double now,
                                double lastArrival);

    NetworkTransport* transport = nullptr;
    LogFunction log;
    bool started = false;
    PlayerId localPlayerId = NetworkProtocol::UnassignedPlayerId;
    double lastUpdateTime = -1.0;  // -1: no Update since the start
    std::map<PlayerId, RemotePlayer> remotePlayers;
    std::string localPlayerName;  // kept across restarts
    PlayerCharacter localCharacter;  // kept across restarts
    PrototypeNamesSource prototypeNamesSource;
    // the players whose truck is destroyed (a client: the server's latest list)
    std::vector<NetworkProtocol::DestroyedPlayer> destroyedPlayers;
    bool caravanDestroyed = false;
    std::set<PlayerId> afkPlayers;  // the AFK players (the server's word on a client)
    bool afkTrucksProtected = false;
    std::function<void(PlayerId, bool)> afkHandler;
    std::set<PlayerId> invinciblePlayers;   // an admin's (the server's word on a client)
    std::set<PlayerId> noCollisionPlayers;  // ...
    std::uint32_t adminTruckStatesSequence = 0;  // the server: AdminTruckStates sent; a client: the newest taken
    std::function<void()> adminTruckStatesHandler;
    std::function<void()> stateHandler;
    std::function<void(bool started)> startedHandler;
    AdminCommandHandler adminCommandHandler;
    std::function<void(const ChatLine&)> chatHandler;
    NavPointHandler navPointHandler;
    MapCellsHandler mapCellsHandler;
    TownPricesHandler townPricesHandler;

private:
    std::set<NetworkAddress> otherVersionPeers;  // those told of in the log (ReceiveMessages)
    // ReportDropped's count of one kind
    struct DroppedMessages
    {
        double loggedTime = 0.0;
        std::size_t unlogged = 0;
    };
    std::map<std::string, DroppedMessages> droppedMessages;  // by the message type and the sender (ReportDropped)
    std::function<void(const std::string& sender, const std::string& failure)> droppedMessageHandler;
};
