// ClientSession.h
//
// A player's game's session (multiplayer/Session.h tells the whole): it connects to one server, joins its level when
// let in, sends its truck's states and its player's requests, and takes what the server sends of its world - the
// other trucks, the world vehicles, the scene events, its time, weather, radar and caravan - and its answers.
// It never sends to other players: everything goes to the server, which decides and relays.

#pragma once

#include "multiplayer/Session.h"
#include "client/RequestQueue.h"
#include "network/PrototypeRedirectionMap.h"

#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <span>
#include <string>
#include <vector>

struct RemoteWorldVehicle
{
    WorldVehicleSnapshot snapshot;
    VehicleAppearance appearance;
    unsigned appearanceVersion = 0;  // counts changes; 0 = none received yet
    std::uint32_t lastSequence = 0;
    double firstStateTime = -1.0;  // local time the first state arrived (-1: none yet)
    double lastStateTime = 0.0;    // local time the last state arrived
    double stateTime = 0.0;        // local time the server read the last state (as RemotePlayer's)
    std::uint32_t serverStateTime = 0;  // the server's clock when it read the last state (ms), as sent
    bool destroyed = false;        // the server said it died (WorldVehicleDestroyed, or a snapshot of it dead)
    bool spawned = false;          // its WorldVehicleSpawn came: only then it gets a copy (states may come before it)
};

// a world vehicle the server removed; death: its last snapshot when the server said it died (its death kind and
// damage source), none when it did not - a death that deletes the vehicle comes with its removal, and the copy may
// not have died yet.
struct RemovedWorldVehicle
{
    std::int32_t objectId = -1;
    std::optional<WorldVehicleSnapshot> death;
};

// a move of the server's physics object (PhysicsMoves) and the sequence of its datagram
struct ReceivedPhysicsMove
{
    std::uint32_t sequence = 0;
    double time = 0.0;  // local time the server's game made the move (its clock placed here)
    PhysicsMove move;
};

// the server's answer to this player's town request
struct TownAnswer
{
    NetworkProtocol::TownRequest request;
    bool allowed = false;
    bool queued = false;  // it waits in its gate's line (not allowed yet): the turn comes as SceneEvent TownTurn
};

// the server's answer to this player's reload
struct GunReloadAnswer
{
    std::uint32_t weapons = 0;         // the reloaded ones (bit i: weapon i)
    std::uint32_t refusedWeapons = 0;  // ... the puppet could not reload
};

// the server's answer to this player's dialog request
struct DialogAnswer
{
    NetworkProtocol::Dialog request;
    NetworkProtocol::Dialog answer;  // Granted or Refused (Start), Replied (Reply), Ended (End)
};

// 20 ms of another player's voice (an Opus packet) and the channels this player hears it on
// (NetworkProtocol::VoiceChannels bits), numbered per speaker
struct VoiceFrame
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint8_t channels = 0;
    std::uint32_t sequence = 0;
    std::vector<std::uint8_t> data;
};

// The server's word on this player's truck (PlayerHealth): it decides its health, fuel and shells.
struct ServerHealthReport
{
    float health = 0.0f;
    float healing = 0.0f;  // how much of the truck's own healing (SetLocalHealing) the server has added
    float fuel = -1.0f;    // -1: not known
    std::vector<WeaponAmmunition> weaponsAmmunition;  // its guns' shells (WrappedVehicle::GetWeapons order)
    std::uint32_t lastShot = 0;  // ... with this player's shots up to this one (ClientShotsManager's numbers)
};

class ClientSession final : public Session
{
public:
    static constexpr std::size_t MaximumPendingInventoryChanges = 16;  // without a result yet (more: dropped)
    static constexpr std::size_t MaximumPendingTownDeals = 32;  // without a result yet (more: dropped)
    static constexpr std::size_t MaximumPendingTownRequests = 8;  // not answered yet (more: dropped)
    static constexpr std::size_t MaximumPendingGunReloads = 16;  // not answered yet (more: dropped)
    static constexpr std::size_t MaximumPendingDialogRequests = 16;  // not answered yet (more: dropped)
    static constexpr std::size_t MaximumPendingVoteCasts = 16;  // not answered yet (more: dropped)
    static constexpr double SceneProgressReportSeconds = 1.0;  // a report at least this often
    static constexpr double ActivityReportSeconds = 30.0;

    ClientSession();

    // Connects to the server at serverAddress (a server list's entry) and says Hello. Starting again ends the session
    // before.
    void Start(const NetworkAddress& serverAddress, NetworkTransport& transport, LogFunction log);

    // (a stopped session is connected to nothing: the server's answers before Stop are not a connection)
    bool IsConnected() const override { return IsStarted() && connection.serverReachable; }
    bool IsLocalPlayerDestroyed() const override;
    bool IsLocalAdmin() const override { return started && connection.localAdmin; }
    // what the server's Welcome gave (until one came: HostRoleOnly, Disabled, 0, off)
    NetworkProtocol::CinematicSkipMode GetServerCinematicSkipMode() const override { return connection.serverCinematicSkipMode; }
    NetworkProtocol::VoiceChatMode GetServerVoiceChatMode() const override { return connection.serverVoiceChatMode; }
    float GetServerLocalVoiceDistance() const override { return connection.serverLocalVoiceDistance; }
    bool IsSyncInspectorEnabled() const override { return started && connection.serverSyncInspector; }
    // its own truck's teleport and its money too: the server keeps both (where its truck may be, its money) and
    // sends them back to be done here
    bool SendAdminCommand(NetworkProtocol::AdminCommand command) override;
    std::optional<double> GetPing(PlayerId playerId) const override;
    std::vector<PlayerId> GetPlayerIds() const override;
    std::string GetPlayerName(PlayerId playerId) const override;
    PlayerCharacter GetPlayerCharacter(PlayerId playerId) const override;

    // handler gets the server's State of this game's own truck as it arrives (only a server-driven truck's own State
    // comes back).
    using ServerDrivenOwnTruckHandler = std::function<void(const VehicleSnapshot& vehicle)>;
    void SetServerDrivenOwnTruckHandler(ServerDrivenOwnTruckHandler handler) { serverDrivenOwnTruckHandler = std::move(handler); }
    // The server's level this player was let into was held then (its Join).
    bool IsAdmittedLevelHeld() const { return connection.admittedLevelHeld; }

    // The own truck is destroyed and a teammate lives: asks the server for a new one (in its Hello). The place comes
    // like a joining player's: a Spawn (GetSpawn, then SetSpawned).
    void RequestRespawn();
    bool IsRespawnRequested() const { return serverWorld.respawnRequested; }
    // This player has the host role (its Welcome).
    bool IsLocalHostRole() const { return started && connection.localHostRole; }
    // The host role's key (Host Cooperative's server: its command line's -host-key), sent in its Hello. Set before
    // Start.
    void SetHostRoleKey(const std::string& key) { hostRoleKey = key.substr(0, NetworkProtocol::MaximumHostRoleKeyLength); }
    // While it returns true, a connection the server never answered is opened again instead of losing the server:
    // a server on this PC hosts only once its level is loaded, which may take longer than a connection waits.
    void SetKeepConnecting(std::function<bool()> predicate) { keepConnecting = std::move(predicate); }

    // 20 ms of its player's voice (an Opus packet, at most MaximumVoiceFrameBytes) on these channels (VoiceChannels
    // bits; only those the server allows go), to the server. False when it is not sent (no channel left, not
    // connected).
    bool SendVoiceFrame(std::uint8_t channels, std::span<const std::uint8_t> packet);
    // handler gets the other players' voice frames as they come (unreliable: a frame may be lost or come after a
    // newer one).
    void SetVoiceFrameHandler(std::function<void(const VoiceFrame& frame)> handler) { voiceFrameHandler = std::move(handler); }
    // Its player pressed the skip key in a shared cutscene, for the server. False when the session does not run.
    bool RequestCinematicSkip();
    // Its game's copy of the shared cutscene played all of it, for the server. False when the session does not run.
    bool ReportCinematicCopyEnded();
    // A personal trigger fired in its game (its player's own), for the server to run for it. False when the session
    // does not run.
    bool RequestPersonalTrigger(const std::string& triggerName, std::int32_t eventId);
    // This player's personal cutscene of that number ended in its game (PersonalCutsceneEnd).
    bool SendPersonalCutsceneEnd(std::uint32_t number, bool skipped);
    // handler gets the host's end of this player's personal cutscene of that number.
    void SetPersonalCutsceneEndHandler(std::function<void(std::uint32_t number)> handler)
    {
        personalCutsceneEndHandler = std::move(handler);
    }
    // Its player gives amount (above 0) of its money to another player; the server decides (ServerSession::
    // TransferMoney). False when the session does not run or the request is no transfer (itself, nothing).
    bool RequestMoneyTransfer(PlayerId toPlayerId, std::int32_t amount);
    // handler gets each result of its own transfers the server sends it.
    using MoneyTransferResultHandler = std::function<void(const NetworkProtocol::MoneyTransferResultPacket& result)>;
    void SetMoneyTransferResultHandler(MoneyTransferResultHandler handler) { moneyTransferResultHandler = std::move(handler); }
    // Its player pressed the key that gets a truck unstuck, for the server. False when the session does not run.
    bool RequestGetUnstuck();
    // handler gets where the server's routine left its truck's puppet.
    using GetUnstuckResultHandler = std::function<void(const NetworkProtocol::GetUnstuckResultPacket& result)>;
    void SetGetUnstuckResultHandler(GetUnstuckResultHandler handler) { getUnstuckResultHandler = std::move(handler); }
    // With the host role: what the server's game is to do (save, load, a new game, close the server); false when
    // this player has no host role.
    bool SendHostRoleCommand(const HostRoleCommand& command);
    // A quest change its game made and did not do (the server's quests count), for the server to do when its quest
    // is not that way yet; false when not connected.
    bool SendQuestChange(const std::string& questName, std::uint8_t action);
    // Its player's nav point change, its game's level map squares, a town's prices it kept, to the server (false:
    // not sent - not playing, the server not reachable).
    bool SendNavPoint(const NetworkProtocol::NavPointPacket& navPoint);
    bool SendMapCells(const NetworkProtocol::MapCellsPacket& mapCells);
    bool SendTownPrices(const NetworkProtocol::TownPricesPacket& townPrices);
    // Its truck's guns' shots (Shots) to the server (false: not sent - not playing, the server not reachable); the
    // handler gets the server's answer (ShotResults).
    bool SendShots(const NetworkProtocol::ShotsPacket& shots);
    using ShotResultsHandler = std::function<void(const NetworkProtocol::ShotResultsPacket& results)>;
    void SetShotResultsHandler(ShotResultsHandler handler) { shotResultsHandler = std::move(handler); }
    // The server's clock (seconds) at this game's time now, as the server's world states place it (what this game
    // shows of the world is the server's of then); a server time (s) on this clock.
    double EstimateServerTime(double now) const { return now - connection.serverClockOffset; }

    // What the server gives its truck (OwnInventory), until AcknowledgeOwnInventory; kept until the truck spawned
    // (the level's own truck before it is replaced by the spawn's).
    const std::optional<std::vector<NetworkProtocol::InventoryItem>>& GetOwnInventory() const
    {
        return connection.spawned ? connection.ownInventory : noInventory;
    }
    // ... and its item objects, serialized (their affixes, condition)
    const std::vector<NetworkProtocol::SerializedItem>& GetOwnInventoryObjects() const { return connection.ownInventoryObjects; }
    // The truck has it now; objects: which own object each of the server's is.
    void AcknowledgeOwnInventory(std::vector<NetworkProtocol::ObjectPair> objects = {});
    // What its player did in the inventory window (one at a time, in order, each after the one before's result).
    // False when too many wait already (it is dropped).
    bool RequestInventoryChange(NetworkProtocol::InventoryChange change);
    // Some wait for their result.
    bool HasPendingInventoryChanges() const { return !inventoryChanges.IsEmpty(); }
    // A "take" by chests has no result yet, or one that is not in the trunk yet.
    bool IsTakeUnderway() const { return connection.takeWaiting || connection.takeResult.has_value(); }
    // The server's results since the last call, in order.
    std::vector<NetworkProtocol::InventoryChangeResult> TakeInventoryChangeResults();
    // Its player paid for something in a town (one at a time, in order, each after the one before's result; while
    // any waits, the money is not reported: the server decides it). False when too many wait already (it is
    // dropped).
    bool RequestTownDeal(NetworkProtocol::TownDeal deal);
    // Some wait for their result, or have one not taken yet (TakeTownDealResults: the deal is undone or kept in this
    // game only then).
    bool HasPendingTownDeals() const { return !townDeals.IsEmpty() || !connection.townDealResults.empty(); }
    // The server's results since the last call, in order.
    std::vector<NetworkProtocol::TownDealResult> TakeTownDealResults();
    // handler gets the money the server gives, in order, each once: as it arrives once the truck spawned, what came
    // before right after its spawn (the spawn sets the player's money).
    void SetRewardHandler(std::function<void(std::int32_t money)> handler) { rewardHandler = std::move(handler); }
    // The player pressed "take" by chests: the server takes them with its puppet (a newer press while one waits for
    // its result is dropped).
    void RequestTakeChests();
    // The server's answer to the last press (once).
    std::optional<NetworkProtocol::TakeChestsResult> TakeTakeChestsResult();

    // The server's level, once for each level the server loads and lets this player into (Join): this game loads it
    // (fresh) and then calls SetLocalLevel. Nothing while there is none to load.
    std::optional<std::string> TakeLevelToLoad();
    // A level was loaded in this game (by TakeLevelToLoad or not). Not spawned, not ready there yet.
    void SetLocalLevel(const std::string& levelName);
    // The level that was loaded is the server's and the player is in it (its truck exists, no cinematic plays): the
    // server may send its place now.
    void SetLocalReady();
    // The server's place for the own truck, once it is ready or asked for a new truck (nothing otherwise); kept
    // until SetSpawned (a truck that could not be made there tries again).
    std::optional<SpawnOrder> GetSpawn();
    // A Spawn waits to be taken (GetSpawn, SetSpawned).
    bool HasSpawn() const { return connection.receivedSpawn.has_value(); }
    // The truck is at its place (the one GetSpawn gave): from now on its states are sent.
    void SetSpawned();

    // How far joining the server got (for the status line).
    enum class JoinStep
    {
        Connecting,        // no answer from the server yet
        ServerLost,          // the server went away (HasLostServer): this session does not talk to it
        WaitingForLevel,   // the server plays no level (main menu)
        WaitingToJoin,     // the server plays a level and has not let this player in yet
        LoadingLevel,      // this game does not have the server's level (loaded) yet
        WaitingForPlace,   // ready in the server's level, the server has not sent a place yet
        Playing,           // spawned
    };
    JoinStep GetJoinStep() const;
    // The server went away after it had answered (it closed the connection, or the transport heard nothing from it
    // for a while). Not tried again: from then on this session neither sends to the server nor takes what it sends
    // (no joining it again by itself), until Stop. HasServerClosedConnection: it said so (it left the game or closed
    // the server); otherwise it crashed or the network failed.
    bool HasLostServer() const { return connection.serverLost; }
    bool HasServerClosedConnection() const { return connection.serverClosedConnection; }
    // Why the connection to the server never came up (None: it did, or the server closed it).
    NetworkTransport::Failure GetServerFailure() const { return connection.serverFailure; }
    // Why the server closed it, when it said (its nickname taken, kicked, banned).
    std::optional<NetworkProtocol::JoinRefusal> GetJoinRefusal() const { return connection.joinRefusal; }
    const std::string& GetServerLevelName() const { return connection.serverLevelName; }
    const NetworkAddress& GetServerAddress() const { return serverAddress; }
    // Its player did something (a key, the mouse): the server hears it at most every ActivityReportSeconds, at once
    // while the player is AFK.
    void ReportActivity(double now);
    // handler gets the server's word on this player's popup at a level's exit as it arrives (total 0: hidden).
    void SetLocationExitWaitHandler(std::function<void(std::uint8_t present, std::uint8_t total)> handler)
    {
        locationExitWaitHandler = std::move(handler);
    }

    // The own truck's appearance as the server has it (null: none sent since the truck spawned - the Spawn's),
    // counted by its version.
    const VehicleAppearance* GetOwnAppearance() const { return connection.ownAppearance ? &*connection.ownAppearance : nullptr; }
    unsigned GetOwnAppearanceVersion() const { return connection.ownAppearanceVersion; }
    // The own truck's health, fuel and shells the server sent last (nothing before the first since spawned), and how
    // many have come (a new one: the server's count changed).
    const std::optional<ServerHealthReport>& GetServerHealthReport() const { return serverWorld.healthReport; }
    unsigned GetServerHealthVersion() const { return serverHealthVersion; }

    // handler gets the server's game time when a newer one arrives.
    void SetServerGameTimeHandler(std::function<void(std::int64_t gameTime)> handler) { serverGameTimeHandler = std::move(handler); }
    // Its own clock jumped (set by a script, or runs again after a cinematic or a pause): asks the server for its
    // game time. Nothing before its truck spawned (the spawn brings the server's game time).
    void RequestGameTime();
    // The server's weather in its level and the part of the day it shows (-1: not known yet); handler is told when a
    // newer one arrives.
    std::int32_t GetServerWeather() const { return serverWorld.weather; }
    std::int32_t GetServerDayTime() const { return serverWorld.dayTime; }
    void SetServerWeatherHandler(std::function<void()> handler) { serverWeatherHandler = std::move(handler); }
    // handler gets the server's radar settings when newer ones arrive.
    void SetServerRadarHandler(std::function<void(const RadarSettings& radar)> handler) { serverRadarHandler = std::move(handler); }
    // handler gets the server's caravan when a newer one arrives.
    void SetServerCaravanHandler(std::function<void(const CaravanState& caravan)> handler)
    {
        serverCaravanHandler = std::move(handler);
    }
    // This player leads the caravan and gives the leadership to that member: the server is asked (it decides).
    void RequestLeaderChange(PlayerId newLeaderId);

    // Its truck at a town, for the server to decide (one at a time, in order, each after the one before's answer). False when
    // too many wait already (it is dropped).
    bool RequestTown(NetworkProtocol::TownRequest request);
    // The server's answers that arrived since the last call, in order, each once.
    std::vector<TownAnswer> TakeTownAnswers();
    // The guns of its truck its player reloaded (weapons: bit i is weapon i), for the server to reload with the
    // puppet (one at a time, in order, each after the one before's answer). False when too many wait already (it is
    // dropped).
    bool RequestGunReload(std::uint32_t weapons);
    // handler gets the server's answers as they arrive, in order, each once.
    void SetGunReloadAnswerHandler(std::function<void(const GunReloadAnswer& answer)> handler)
    {
        gunReloadAnswerHandler = std::move(handler);
    }
    // A talk's start (may its player talk?), a reply it ran, the reply line under its player's mouse or its end, for
    // the server (one at a time, in order, each after the one before's answer; a Hover waiting behind the one on its
    // way is replaced by a newer Hover). False when too many wait already (it is dropped).
    bool RequestDialog(NetworkProtocol::Dialog request);
    // handler gets the server's answers as they arrive, in order, each once.
    void SetDialogAnswerHandler(std::function<void(const DialogAnswer& answer)> handler)
    {
        dialogAnswerHandler = std::move(handler);
    }
    // Its player's choice in a vote of its walker, for the server (one at a time, in order, each after a VoteState
    // answered the one before). False when the session does not run or too many wait (dropped).
    bool CastVote(std::uint32_t voteId, VoteChoice choice);
    // handler gets the votes of its walker as the server has them when newer ones arrive (VoteState), and none when
    // the server's world is forgotten.
    using ServerVotesHandler = std::function<void(const std::vector<SharedVote>& votes)>;
    void SetServerVotesHandler(ServerVotesHandler handler) { serverVotesHandler = std::move(handler); }

    // A chat line this player wrote (SanitizeChatText first): to every other player through the server; the chat
    // handler gets it too. False when nothing is left of it or the session does not run.
    bool SendChat(std::string_view text);
    // All the health the own truck gained in this game (repairs), sent with its states.
    void SetLocalHealing(float healing) { localHealing = healing; }
    // Where the own camera looks (the aim), sent with its states for the server to keep.
    void SetLocalCamera(const CameraAngles& camera) { connection.localCamera = camera; }

    // The handler gets each of the server's message box questions as it arrives; AnswerMessageBox sends its player's
    // answer to one.
    struct MessageBoxQuestion
    {
        std::uint32_t question = 0;
        std::int32_t messageId = 0;
        bool pause = false;
    };
    using MessageBoxQuestionHandler = std::function<void(const MessageBoxQuestion& question)>;
    void SetMessageBoxQuestionHandler(MessageBoxQuestionHandler handler) { messageBoxQuestionHandler = std::move(handler); }
    void AnswerMessageBox(std::uint32_t question, std::int32_t answer);
    // The server's last ServerStats (-1: none yet; an admin gets them).
    float GetServerTicksPerSecond() const { return connection.serverTicksPerSecond; }
    bool IsServerViewExposed() const { return connection.serverViewExposed; }

    // The scene events from the server since the last call, in the server's order, each once.
    std::vector<SceneEvent> TakeSceneEvents();
    // prototype-redirection on: the ids it receives and sends are redirected when the server's list differs
    // (PrototypeRedirectionMap).
    void SetPrototypeRedirection(bool enabled) { prototypeRedirectionEnabled = enabled; }
    bool IsPrototypeRedirectionActive() const { return prototypeRedirection.IsActive(); }
    // The server's turrets' aims come to the handler (in the server's level only).
    using StaticAutoGunAimsHandler = std::function<void(const NetworkProtocol::StaticAutoGunAimsPacket& aims)>;
    void SetStaticAutoGunAimsHandler(StaticAutoGunAimsHandler handler) { staticAutoGunAimsHandler = std::move(handler); }

    // The world vehicles the server sent (by the server's object id), and the ids the server reported removed since
    // the last call.
    const std::map<std::int32_t, RemoteWorldVehicle>& GetWorldVehicles() const { return serverWorld.worldVehicles; }
    // The server reported this world vehicle removed in this level.
    bool IsWorldVehicleRemoved(std::int32_t objectId) const { return serverWorld.removedWorldVehicleIds.contains(objectId); }
    std::vector<RemovedWorldVehicle> TakeRemovedWorldVehicles();
    // The moves of the server's physics objects of this kind since the last call, in their order of arrival
    // (datagrams can come out of order: see their sequence).
    std::vector<ReceivedPhysicsMove> TakePhysicsMoves(PhysicsMove::Kind kind);

private:
    void UpdateRole(double now, const VehicleSnapshot* localVehicle) override;
    void SendLeave() override;
    void OnLocalPlayerChanged() override;
    void HandleMessage(const NetworkAddress& source, NetworkProtocol::Message& message, double now) override;
    void OnConnectionClosed(const NetworkTransport::Closed& closed) override;
    void OnFirstState(RemotePlayer& player) override;
    // the ids of what goes to the server are the server's (prototype-redirection)
    void SendTo(const NetworkAddress& destination, const NetworkProtocol::Message& message,
                Delivery delivery = Delivery::Reliable) override;

    void ReportSceneProgress(double now);
    void StoreAfk(const NetworkProtocol::AfkPlayersPacket& message);
    void StoreAdminTruckStates(const NetworkProtocol::AdminTruckStatesPacket& message);
    void StoreWorldVehicles(const NetworkProtocol::WorldVehiclesPacket& message, double now);
    void StoreWorldVehicleSpawn(const NetworkProtocol::WorldVehicleSpawnPacket& message, double now);
    bool StoreAppearance(const NetworkProtocol::AppearancePacket& message);
    void StoreSceneEvent(const NetworkProtocol::SceneEventPacket& message);
    void StoreWeather(const NetworkProtocol::WeatherPacket& message);
    void StoreLives(const NetworkProtocol::PlayerLivesPacket& message);
    void StoreRadar(const NetworkProtocol::RadarSettingsPacket& message);
    void StoreCaravan(const NetworkProtocol::CaravanStatePacket& message);
    void StoreServerVotes(const NetworkProtocol::VoteStatePacket& message);
    void HandleChat(const NetworkProtocol::ChatMessagePacket& message);
    static NetworkProtocol::Message MakeTownDeal(std::uint32_t sequence, const NetworkProtocol::TownDeal& deal);
    // the server's messages that take more than a line (HandleMessage)
    void HandleWelcome(const NetworkProtocol::WelcomePacket& packet);
    void HandleJoin(const NetworkProtocol::JoinPacket& packet);
    void HandleSpawn(const NetworkProtocol::SpawnPacket& packet);
    void HandleState(const NetworkProtocol::StatePacket& packet, double now);
    void HandleLeave(const NetworkProtocol::LeavePacket& packet);
    void HandlePlayerName(const NetworkProtocol::PlayerNamePacket& packet);
    void HandleWorldVehicleRemoved(const NetworkProtocol::WorldVehicleRemovedPacket& packet);
    void HandleWorldVehicleDestroyed(const NetworkProtocol::WorldVehicleDestroyedPacket& packet);
    void HandlePhysicsMoves(const NetworkProtocol::PhysicsMovesPacket& packet, double now);
    void HandleAppearance(const NetworkProtocol::AppearancePacket& packet);
    void HandlePlayerHealth(const NetworkProtocol::PlayerHealthPacket& packet);
    void HandleGameTime(const NetworkProtocol::GameTimePacket& packet);
    void HandleServerStats(const NetworkProtocol::ServerStatsPacket& packet);
    void HandleOwnInventory(const NetworkProtocol::OwnInventoryPacket& packet);
    void HandlePlayerReward(const NetworkProtocol::PlayerRewardPacket& packet);
    void HandleTakeChestsResult(const NetworkProtocol::TakeChestsResultPacket& packet);
    void HandleGunReloadResult(const NetworkProtocol::GunReloadResultPacket& packet);
    void HandleDialogAnswer(const NetworkProtocol::DialogPacket& packet);
    void SendHello();
    void ForgetServerWorld();
    // this game has the server's level loaded: what the server sends of its world is taken, whether the own truck
    // spawned or not
    bool IsInServerLevel() const { return connection.localLevelNumber != 0 && connection.localLevelNumber == connection.serverLevelNumber; }
    void ApplyServerLevel(const std::string& newLevelName, std::uint32_t newLevelNumber);
    void SendLocalVehicle(const VehicleSnapshot* localVehicle);
    void LoseServer(bool closedConnection, NetworkTransport::Failure failure = NetworkTransport::Failure::None);
    // the server's prototypes' list is complete: the redirection for this connection
    void ReceivePrototypeNames(const NetworkProtocol::PrototypeNamesPacket& packet);

    NetworkAddress serverAddress;
    std::string hostRoleKey;  // SetHostRoleKey
    std::function<bool()> keepConnecting;  // SetKeepConnecting
    ServerDrivenOwnTruckHandler serverDrivenOwnTruckHandler;
    bool prototypeRedirectionEnabled = true;
    PrototypeRedirectionMap prototypeRedirection;  // for the connection to its server
    StaticAutoGunAimsHandler staticAutoGunAimsHandler;
    MoneyTransferResultHandler moneyTransferResultHandler;
    std::function<void(std::uint32_t)> personalCutsceneEndHandler;
    GetUnstuckResultHandler getUnstuckResultHandler;
    ShotResultsHandler shotResultsHandler;
    static constexpr std::size_t MaximumReceivedPhysicsMoves = 4096;  // not taken (nobody follows them): dropped
    unsigned serverHealthVersion = 0;
    // the requests to the server, each kind one at a time (their messages: the constructor)
    RequestLink requestLink;
    RequestQueue<NetworkProtocol::TownRequest> townRequests;
    RequestQueue<std::uint32_t> gunReloads;  // their weapons
    RequestQueue<NetworkProtocol::Dialog> dialogRequests;
    RequestQueue<VoteCast> voteCasts;  // answered by a VoteState
    ServerVotesHandler serverVotesHandler;
    float localHealing = 0.0f;
    MessageBoxQuestionHandler messageBoxQuestionHandler;
    static inline const std::optional<std::vector<NetworkProtocol::InventoryItem>> noInventory;  // GetOwnInventory
    RequestQueue<NetworkProtocol::InventoryChange> inventoryChanges;
    RequestQueue<NetworkProtocol::TownDeal> townDeals;  // a deal or an exchange window's step
    std::function<void(std::int64_t)> serverGameTimeHandler;
    std::function<void()> serverWeatherHandler;
    std::function<void(const RadarSettings&)> serverRadarHandler;
    std::function<void(const CaravanState&)> serverCaravanHandler;
    std::function<void(const VoiceFrame&)> voiceFrameHandler;
    std::function<void(std::int32_t)> rewardHandler;
    std::function<void(const DialogAnswer&)> dialogAnswerHandler;
    std::function<void(const GunReloadAnswer&)> gunReloadAnswerHandler;
    std::function<void(std::uint8_t present, std::uint8_t total)> locationExitWaitHandler;

    // One connection to a server: what it told and what this client asked of it, and this game's own state toward
    // it. A new connection (Start) begins with a fresh one, so nothing of a server before lives on. (The request
    // queues above are made with their senders: Start clears them apart.)
    struct ServerConnection
    {
        std::uint32_t localSequence = 0;
        std::vector<std::string> serverPrototypeNames;   // the server's list while its parts come
        bool serverReachable = false;
        bool serverLost = false;
        bool serverClosedConnection = false;
        NetworkTransport::Failure serverFailure = NetworkTransport::Failure::None;
        std::optional<NetworkProtocol::JoinRefusal> joinRefusal;
        std::vector<RemovedWorldVehicle> removedWorldVehicles;
        std::vector<ReceivedPhysicsMove> receivedPhysicsMoves;
        std::uint32_t leaderRequestSequence = 0;  // counts its requests
        std::vector<TownAnswer> townAnswers;  // not taken yet
        std::uint32_t localChatStream = 0;          // its chat lines' stream (new at each Start)
        std::uint32_t nextLocalChatSequence = 1;
        std::uint32_t serverChatStream = 0;           // the server's lines to this player: their stream
        std::uint32_t serverChatSequence = 0;         // ... the newest taken
        std::uint32_t localLife = 0;      // the own truck's life (its Spawn's)
        std::uint32_t takenSpawnLife = 0; // the life of the spawn GetSpawn gave last
        CameraAngles localCamera;
        bool localAdmin = false;               // the server's Welcome said so
        float serverTicksPerSecond = -1.0f;    // the server's last ServerStats
        double serverClockOffset = 0.0;          // this clock minus the server's (its world states)
        double serverClockArrival = -1.0;        // ... the last world state's arrival (-1: none yet)
        double physicsClockOffset = 0.0;       // this clock minus the server's (its PhysicsMoves)
        double physicsClockArrival = -1.0;     // ... the last PhysicsMoves' arrival (-1: none yet)
        bool serverViewExposed = false;        // ... this player may show the server's window
        std::map<PlayerId, double> serverPlayerPings;  // ... the other clients' pings to the server (s)
        bool localHostRole = false;            // the server's Welcome said so
        NetworkProtocol::CinematicSkipMode serverCinematicSkipMode = NetworkProtocol::CinematicSkipMode::HostRoleOnly;  // its Welcome's
        NetworkProtocol::VoiceChatMode serverVoiceChatMode = NetworkProtocol::VoiceChatMode::Disabled;  // its Welcome's
        float serverLocalVoiceDistance = 0.0f;                                                          // its Welcome's
        bool serverSyncInspector = false;                                                               // its Welcome's
        std::uint32_t nextVoiceSequence = 1;  // its player's voice frames
        std::uint32_t cinematicSkipSequence = 0;  // the last one asked
        AdminCommandChannel serverAdminCommands; // to the server (and the newest from it)
        std::uint32_t afkSequence = 0;     // the newest AfkPlayers taken
        double lastActivityReport = -1.0e9;  // when PlayerActivity went last
        // the last SceneProgress sent (stream, count, time)
        std::uint32_t reportedSceneStream = 0;
        std::uint32_t reportedSceneEvents = 0;
        double sceneProgressTime = -1.0;
        std::optional<std::vector<NetworkProtocol::InventoryItem>> ownInventory;  // OwnInventory, not in the truck yet
        std::vector<NetworkProtocol::SerializedItem> ownInventoryObjects;            // ... its item objects
        std::uint32_t ownInventorySequence = 0;       // ... its sequence
        std::uint32_t appliedOwnInventorySequence = 0;  // the newest in the truck
        std::uint32_t appliedRewards = 0;            // PlayerReward: the newest taken
        std::vector<std::int32_t> receivedRewards;   // before the truck spawned (SetRewardHandler)
        std::uint32_t takeSequence = 0;        // counts its presses
        bool takeWaiting = false;              // the newest has no result yet
        std::optional<NetworkProtocol::TakeChestsResult> takeResult;  // not taken yet
        std::vector<NetworkProtocol::InventoryChangeResult> inventoryChangeResults;  // not taken yet
        std::vector<NetworkProtocol::TownDealResult> townDealResults;  // not taken yet
        std::string serverLevelName;            // the server's level (Welcome, LevelChange)
        std::uint32_t serverLevelNumber = 0;    // 0: not known yet
        std::uint32_t admittedLevelNumber = 0;  // the server's level this player was let into (Join)
        bool admittedLevelHeld = false;         // that level was held then (Join)
        std::uint32_t takenLevelNumber = 0;   // the server level handed to TakeLevelToLoad last
        bool levelLoadPending = false;        // handed out, its SetLocalLevel not there yet
        std::uint32_t localLevelNumber = 0;   // the server level this game has loaded (0: not the server's)
        bool localReady = false;
        bool spawned = false;
        std::optional<SpawnOrder> receivedSpawn;
        std::optional<VehicleAppearance> ownAppearance;    // the own truck's, as the server has it
        unsigned ownAppearanceVersion = 0;                 // counts the server's changes
    };
    ServerConnection connection;
    // The server's world as this game follows it in the server's level: its world vehicles, its counted states, its
    // scene events. Forgotten with the level and with the connection (ForgetServerWorld).
    struct ServerWorld
    {
        bool respawnRequested = false;  // the own truck's (Hello)
        std::map<std::int32_t, RemoteWorldVehicle> worldVehicles;
        // the server's world vehicles removed in this level: a state of one that comes later (unreliable) is dropped
        std::set<std::int32_t> removedWorldVehicleIds;
        std::optional<ServerHealthReport> healthReport;
        std::uint32_t healthSequence = 0;
        std::uint32_t gameTimeSequence = 0;
        std::int32_t weather = -1;
        std::int32_t dayTime = -1;
        std::uint32_t weatherSequence = 0;
        std::uint32_t radarSequence = 0;
        std::uint32_t caravanSequence = 0;
        std::uint32_t votesSequence = 0;
        std::uint32_t livesSequence = 0;
        std::uint32_t sceneStream = 0;
        std::uint32_t nextSceneSequence = 1;
        // arrived before an earlier one (none: one this game could not read, skipped in its turn)
        std::map<std::uint32_t, std::optional<SceneEvent>> earlySceneEvents;
        std::vector<SceneEvent> receivedSceneEvents;
        std::map<PlayerId, VehicleAppearance> earlyAppearances;  // before the player's first State
        std::map<PlayerId, std::string> playerNames;  // the names the server sent
        std::map<PlayerId, PlayerCharacter> playerCharacters;  // the characters the server sent
    };
    ServerWorld serverWorld;
};
