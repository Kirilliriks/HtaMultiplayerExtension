// ServerSession.h
//
// The server's session (multiplayer/Session.h tells the whole): it hosts on the co-op port, takes the clients'
// Hellos, States and requests, decides and answers them, relays what one client's game does to the others, and
// sends the world of its game - the world vehicles, the scene events, its time, weather, radar and caravan - to the
// clients in its level.

#pragma once

#include "multiplayer/Session.h"
#include "network/TruckMoveCheck.h"

#include <algorithm>
#include <cstdint>
#include <deque>
#include <functional>
#include <map>
#include <optional>
#include <span>
#include <set>
#include <string>
#include <string_view>
#include <vector>

// a client's request to give the caravan's leadership to another member
struct LeaderChangeRequest
{
    PlayerId fromPlayerId = NetworkProtocol::UnassignedPlayerId;  // the client that asks (it leads)
    PlayerId toPlayerId = NetworkProtocol::UnassignedPlayerId;    // the member it gives it to
};

// a client's "take" by chests (TakeChests), to answer with AnswerTakeChests
struct TakeChestsRequest
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
};

// a client's inventory window work (InventoryChange), in the order they came
struct InventoryChangeRequest
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
    NetworkProtocol::InventoryChange change;
};

// a client's deal in a town (TownDeal), in the order they came
struct TownDealRequest
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
    NetworkProtocol::TownDeal deal;
};

// a client's town request (TownRequest), to be answered (AnswerTownRequest)
struct ReceivedTownRequest
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
    NetworkProtocol::TownRequest request;
};

// a client's reload of its truck's guns (GunReloadRequest), to be answered (AnswerGunReload)
struct ReceivedGunReload
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
    std::uint32_t weapons = 0;  // bit i: weapon i
};

// a client's dialog request (Dialog Start, Reply, Hover or End), to be answered (AnswerDialog)
struct ReceivedDialogRequest
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::uint32_t sequence = 0;
    NetworkProtocol::Dialog request;
};

// a client's player's choice in a vote of its story walker
struct ReceivedVoteCast
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    VoteCast cast;
};

// a player whose truck left the session (it left, timed out or loaded another level), with its last state
struct RemovedPlayer
{
    // Level: it left the server's level only (it waits for a place, or loads the level: it plays on); Quit: it left
    // the session (said so, or was removed); LostConnection: its connection timed out (a network's failure, a crash)
    enum class Leave
    {
        Level,
        Quit,
        LostConnection,
    };

    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::string name;
    RemotePlayer player;
    std::int32_t money = -1;  // the player's money (-1: not known)
    Leave leave = Leave::Level;
};

// a client that left the session (its connection removed)
struct LeftPlayer
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::string name;
    bool timedOut = false;  // false: it said it leaves
};

// a client whose game has the server's level loaded and waits for its place there, or a player whose truck was
// destroyed and who asked for a new one (respawn)
struct WaitingPlayer
{
    PlayerId playerId = NetworkProtocol::UnassignedPlayerId;
    std::string name;
    bool respawn = false;
};

class ServerSession final : public Session
{
public:
    static constexpr std::size_t MaximumPlayers = 16;  // what max-players may be at most
    // a change of its game time in one tick beyond this (or backwards) is a jump (a script set the time, the player
    // slept): sent to the clients
    static constexpr std::int64_t GameTimeJumpMilliseconds = 5 * 60 * 1000;
    // its game time stood still this long (the game paused) and runs again: sent too
    static constexpr double GameTimeStillSeconds = 1.0;
    static constexpr float FuelStep = 1.0f;          // a smaller change of the fuel is not sent
    static constexpr float HealthTolerance = 0.01f;  // a smaller change of the health is not sent
    static constexpr double StatesHoldSeconds = 5.0;  // HoldStatesUntilSceneSeen
    static constexpr double BehindSeconds = 2.0;      // IsPlayerBehind

    // Hosts on the transport (it listens on the co-op port), for at most maximumPlayers clients. Starting again ends
    // the session before.
    void Start(std::size_t maximumPlayers, NetworkTransport& transport, LogFunction log);

    bool IsConnected() const override { return !clients.empty(); }
    bool IsLocalAdmin() const override { return false; }  // no player of its own
    NetworkProtocol::CinematicSkipMode GetServerCinematicSkipMode() const override { return cinematicSkipMode; }
    NetworkProtocol::VoiceChatMode GetServerVoiceChatMode() const override { return voiceChatMode; }
    float GetServerLocalVoiceDistance() const override { return localVoiceDistance; }
    bool IsSyncInspectorEnabled() const override { return started && syncInspector; }
    // the server's own (it has no player): done here or sent as an admin's would be
    bool SendAdminCommand(NetworkProtocol::AdminCommand command) override;
    std::optional<double> GetPing(PlayerId playerId) const override;
    std::vector<PlayerId> GetPlayerIds() const override;
    std::string GetPlayerName(PlayerId playerId) const override;
    PlayerCharacter GetPlayerCharacter(PlayerId playerId) const override;

    // The server drives that client's truck now (a town gate's passage, by its town), or not any more. While it
    // does, the client's own States move nothing: each one is relayed to every client, that one too, with the
    // server's snapshot of the truck (the reader's, read as the State arrives) in place of the client's.
    void SetServerDriven(PlayerId playerId, bool driven);
    bool IsServerDriven(PlayerId playerId) const { return hosting.serverDrivenPlayers.contains(playerId); }
    // A client's truck's places and velocities of its States taken in the last RecentStateSeconds (as its puppet gets
    // them: at places it could drive to, at most the allowed speed), oldest first, each with the time it was taken.
    struct TimedState
    {
        double time = 0.0;
        Vector3 position;
        Vector3 velocity;
    };
    static constexpr double RecentStateSeconds = 1.0;
    std::deque<TimedState> GetRecentStates(PlayerId playerId) const;
    using ServerDrivenTruckReader = std::function<std::optional<VehicleSnapshot>(PlayerId playerId)>;
    void SetServerDrivenTruckReader(ServerDrivenTruckReader reader) { serverDrivenTruckReader = std::move(reader); }
    // The server's copy of that client's truck, where it is and its top speed (m/s; 0: not known); none without a
    // copy. With it, a client's State is taken only at a place its truck could have got to (TruckMoveCheck), its
    // speed at most the one that allows; another one is not taken nor relayed, and the client's truck is sent back to
    // the copy (an admin's teleport, at most once a second).
    struct ServerTruck
    {
        Vector3 position;
        float topSpeed = 0.0f;
    };
    using ServerTruckReader = std::function<std::optional<ServerTruck>(PlayerId playerId)>;
    void SetServerTruckReader(ServerTruckReader reader) { serverTruckReader = std::move(reader); }

    // The level it plays now (empty: none, the main menu), on every level load - also a reload of the same level:
    // every client loads it again and waits for a new place.
    void SetLevel(const std::string& levelName);
    // The clients that wait to be let into its level (they have not loaded it), in the order they came; nothing
    // while it plays no level.
    std::vector<WaitingPlayer> GetPlayersWaitingToJoin() const;
    // That client may load its level now (Join).
    void AdmitPlayer(PlayerId playerId);
    // Its level is held (a dedicated server's lobby): the Joins say so.
    void SetLevelHeld(bool held) { levelHeld = held; }
    // The players waiting for a place, in the order they came: the clients that were let in and have its level
    // loaded, and the players whose truck was destroyed and who asked for a new one (respawn).
    std::vector<WaitingPlayer> GetPlayersWaitingForPlace() const;
    // A player in the level whose truck is not there yet (waiting for its place, or placed and its first State not
    // arrived).
    bool IsAnyTruckComing() const;
    // That waiting client's truck goes there (it plays with its first State). It is the player's next truck (life).
    // Its money is the spawn's (a co-op save record), else the one the client reported last.
    void SendSpawn(PlayerId playerId, const SpawnOrder& spawn);
    // An admin's truck change: the playing player's living truck is replaced by the spawn's (its next truck, in a
    // Spawn as every truck comes), the player plays on meanwhile. False when the player has no living truck in the
    // level.
    bool SendTruckChange(PlayerId playerId, const SpawnOrder& spawn);
    // The player's truck (the one it has now) is destroyed by damageSource: everyone is told (PlayerLives), its
    // states are not taken and it is not in the co-op save as it is now (the record before stays: where it
    // respawns). Nothing when it is destroyed already.
    void SetPlayerDestroyed(PlayerId playerId, const SharedVehicleReference& damageSource, std::uint8_t deathKind = 1);
    // The player's game is ready in the server's level (it gets the world and sees what plays there, a cutscene
    // too), with a truck or not.
    bool IsInLevel(PlayerId playerId) const;

    // Whether every player may give admin commands ([coop] all-player-admins); the host-role player always may.
    // Each client is told in its Welcome.
    void SetAllPlayersAdmins(bool allPlayersAdmins);
    // The client with the host role (the one with the key; none before, or once it left).
    PlayerId GetHostRolePlayerId() const { return hosting.hostRolePlayerId; }
    // The player with the host role left (the server is done).
    bool HasHostRoleLeft() const { return started && hosting.hostRoleLeft; }
    // The host role's key (Host Cooperative's server: its command line's -host-key): only the client whose Hello has
    // it gets the host role (empty: nobody). Set before Start.
    void SetHostRoleKey(const std::string& key) { hostRoleKey = key.substr(0, NetworkProtocol::MaximumHostRoleKeyLength); }

    // Who may skip a shared cutscene ([coop] cinematic-skip). Each client is told in its Welcome.
    void SetCinematicSkipMode(NetworkProtocol::CinematicSkipMode mode) { cinematicSkipMode = mode; }
    // The voice chat of its players ([coop] voice-chat-mode, local-voice-distance in metres). Each client is told
    // in its Welcome.
    void SetVoiceChat(NetworkProtocol::VoiceChatMode mode, float localDistance)
    {
        voiceChatMode = mode;
        localVoiceDistance = localDistance;
    }
    // The server's [server] sync-inspector. Each client is told in its Welcome.
    void SetSyncInspector(bool enabled) { syncInspector = enabled; }

    // That client's States are not taken (nor sent on) until its game has the scene events sent from now on: a
    // script of the server's moved its truck here, and its game runs that script after them (SceneProgress tells).
    // StatesHoldSeconds at most: the script's run may never be sent to it (a run that failed, its player left).
    void HoldStatesUntilSceneSeen(PlayerId playerId, double now);

    // handler gets a client's skip press when it arrives, each once.
    using CinematicSkipHandler = std::function<void(PlayerId playerId)>;
    void SetCinematicSkipHandler(CinematicSkipHandler handler) { cinematicSkipHandler = std::move(handler); }
    // handler gets a client's word that its copy of the playing shared cutscene played all of it (not one about a
    // cutscene that ended before: its game had not heard of that end).
    using CinematicCopyEndedHandler = std::function<void(PlayerId playerId)>;
    void SetCinematicCopyEndedHandler(CinematicCopyEndedHandler handler) { cinematicCopyEndedHandler = std::move(handler); }
    // handler gets a playing client's personal trigger when it arrives, each once.
    using PersonalTriggerHandler =
        std::function<void(PlayerId playerId, const std::string& triggerName, std::int32_t eventId)>;
    void SetPersonalTriggerHandler(PersonalTriggerHandler handler) { personalTriggerHandler = std::move(handler); }
    // handler gets a client's end of its player's personal cutscene of that number (PersonalCutsceneEnd).
    void SetPersonalCutsceneEndHandler(std::function<void(PlayerId playerId, std::uint32_t number, bool skipped)> handler)
    {
        personalCutsceneEndHandler = std::move(handler);
    }
    // The host ended the player's personal cutscene of that number: its game ends its copy. False: it does not play.
    bool SendPersonalCutsceneEnd(PlayerId playerId, std::uint32_t number);

    // from's money to to, as the server's record of from's money allows (both playing, from not to, amount above 0
    // and at most what from has): two PlayerRewards move it, then MoneyTransferResult tells the giver and the money
    // transferred handler gets a done one. True: done.
    bool TransferMoney(PlayerId fromPlayerId, PlayerId toPlayerId, std::int32_t amount);
    // handler gets each transfer done (the mode tells its receiver)
    using MoneyTransferredHandler = std::function<void(PlayerId fromPlayerId, PlayerId toPlayerId, std::int32_t amount)>;
    void SetMoneyTransferredHandler(MoneyTransferredHandler handler) { moneyTransferredHandler = std::move(handler); }
    // handler gets, as each OwnInventoryApplied arrives (before any later request of that client is taken), which of
    // the client's own objects each of the server's is
    using InventoryAppliedHandler =
        std::function<void(PlayerId playerId, const std::vector<NetworkProtocol::ObjectPair>& objects)>;
    void SetInventoryAppliedHandler(InventoryAppliedHandler handler) { inventoryAppliedHandler = std::move(handler); }

    // handler gets a playing client's unstuck key press when it arrives; SendGetUnstuckResultTo answers it.
    using GetUnstuckRequestHandler = std::function<void(PlayerId playerId)>;
    void SetGetUnstuckRequestHandler(GetUnstuckRequestHandler handler) { getUnstuckRequestHandler = std::move(handler); }
    void SendGetUnstuckResultTo(PlayerId playerId, const NetworkProtocol::GetUnstuckResultPacket& result);

    // handler gets the commands of the player with the host role (others' are refused, logged).
    using HostRoleCommandHandler = std::function<void(const HostRoleCommand& command)>;
    void SetHostRoleCommandHandler(HostRoleCommandHandler handler) { hostRoleCommandHandler = std::move(handler); }

    // handler gets a client's chat line that starts with '/' (a chat command), which is not relayed.
    using ChatCommandHandler = std::function<void(PlayerId playerId, const std::string& text)>;
    void SetChatCommandHandler(ChatCommandHandler handler) { chatCommandHandler = std::move(handler); }
    // check says whether a joining client (its cleaned name, its address) is banned: its Hello is refused. The
    // client with the host role's key is never refused.
    using BanCheck = std::function<bool(std::string_view name, const NetworkAddress& address)>;
    void SetBanCheck(BanCheck check) { banCheck = std::move(check); }
    // The client is told why (JoinRefused) and removed as one that quit. Not inside this session's handling of a
    // message (it ends the client's connection): a frame's task.
    void KickPlayer(PlayerId playerId, NetworkProtocol::JoinRefusal reason, std::string_view why);
    // The client of that name but except, in any case and in the game's windows-1251 too (nicknames compare so).
    std::optional<PlayerId> FindPlayerByName(std::string_view name,
                                             PlayerId except = NetworkProtocol::UnassignedPlayerId) const;
    // Its Steam ID when it came over Steam, else 0.
    std::uint64_t GetPlayerSteamId(PlayerId playerId) const;

    // The caravan's nav point, a level map's squares, a town's prices to that client in its level (the handlers:
    // Session::SetNavPointHandler, ...).
    void SendNavPointTo(PlayerId playerId, const NetworkProtocol::NavPointPacket& navPoint);
    void SendMapCellsTo(PlayerId playerId, const NetworkProtocol::MapCellsPacket& mapCells);
    void SendTownPricesTo(PlayerId playerId, const NetworkProtocol::TownPricesPacket& townPrices);
    // handler gets a playing client's shots (Shots); SendShotResultsTo is the answer to that player.
    using ShotsHandler = std::function<void(PlayerId playerId, const NetworkProtocol::ShotsPacket& shots)>;
    void SetShotsHandler(ShotsHandler handler) { shotsHandler = std::move(handler); }
    void SendShotResultsTo(PlayerId playerId, const NetworkProtocol::ShotResultsPacket& results);
    // handler gets each playing client's quest change its game made and did not do (the server's quests count).
    using QuestChangeHandler = std::function<void(PlayerId playerId, const std::string& questName, std::uint8_t action)>;
    void SetQuestChangeHandler(QuestChangeHandler handler) { questChangeHandler = std::move(handler); }

    // A client's money as it reported it last (nothing: not known).
    std::optional<std::int32_t> GetPlayerMoney(PlayerId playerId) const;
    // That client's truck is to carry this (as the server keeps it); the client answers once its truck has it
    // (OwnInventoryApplied).
    void GiveInventory(PlayerId playerId, std::vector<NetworkProtocol::InventoryItem> inventory,
                       std::vector<NetworkProtocol::SerializedItem> objects);
    // What GiveInventory gave is not in the client's truck yet.
    bool IsGivingInventory(PlayerId playerId) const;
    // The clients' inventory window changes that arrived since the last call, each once.
    std::vector<InventoryChangeRequest> TakeInventoryChanges();
    // What became of that change.
    void AnswerInventoryChange(const InventoryChangeRequest& request, const NetworkProtocol::InventoryChangeResult& result);
    // Each client's deal (and exchange window step) as it arrives, once, in the client's order; it is answered by
    // AnswerTownDeal (in the handler or later).
    using TownDealHandler = std::function<void(const TownDealRequest& request)>;
    void SetTownDealHandler(TownDealHandler handler) { townDealHandler = std::move(handler); }
    // What became of that deal.
    void AnswerTownDeal(const TownDealRequest& request, const NetworkProtocol::TownDealResult& result);
    // The client's money is this now (the server decided it: a deal); its later reports change it again.
    void SetPlayerMoney(PlayerId playerId, std::int32_t money);
    // That much more or less in the player's record (never below 0), when it has one.
    void AddPlayerMoney(PlayerId playerId, std::int32_t amount);
    // That client's player gets this money (below 0: pays) from its story walker's dialogs and quests
    // (PlayerReward), in order.
    void GiveReward(PlayerId playerId, std::int32_t money);
    // The clients' "take" presses since the last call, each once.
    std::vector<TakeChestsRequest> TakeTakeChestsRequests();
    // What that press took.
    void AnswerTakeChests(const TakeChestsRequest& request, const NetworkProtocol::TakeChestsResult& result);

    // A player is AFK after afkSeconds without activity; removed from the server after kickSeconds more of it (0:
    // never); protection: the AFK players' trucks are protected (the clients are told, AfkPlayers).
    void SetAfkSettings(double afkSeconds, double kickSeconds, bool protection);
    // That player's popup at a level's exit (LocationExitWait; total 0: hidden).
    void SendLocationExitWait(PlayerId playerId, std::uint8_t present, std::uint8_t total);
    // That client's game is behind: a scene event sent to it more than BehindSeconds ago is not among those it
    // reported (SceneProgress). The way to a client may stall while its own messages arrive.
    bool IsPlayerBehind(PlayerId playerId) const;
    // handler gets each client that fell behind (true) or caught up (false).
    void SetBehindHandler(std::function<void(PlayerId playerId, bool behind)> handler) { behindHandler = std::move(handler); }
    // The clients connected to it (playing, waiting or loading its level).
    std::size_t GetClientCount() const { return clients.size(); }

    // A world vehicle is in its world (reliably, before its first state, with its appearance), kept and given to
    // every client that comes into the level later with its last state and appearance.
    void SendWorldVehicleSpawn(const WorldVehicleSnapshot& vehicle, const VehicleAppearance& appearance);
    // The world vehicles' states (to every client), and a world vehicle that is gone.
    void SendWorldVehicles(const std::vector<WorldVehicleSnapshot>& vehicles);
    void SendWorldVehicleRemoved(std::int32_t objectId);
    // The world vehicle died (reliably, before its removal: a client whose snapshots of it were lost destroys its
    // copy all the same).
    void SendWorldVehicleDestroyed(std::int32_t objectId, const SharedVehicleReference& damageSource, std::uint8_t deathKind);
    // The moves of its physics objects in one update, at once to every playing client (not sent again); the sequence
    // of their datagrams (0: nothing sent).
    std::uint32_t SendPhysicsMoves(const std::vector<PhysicsMove>& moves);
    // (every time it is read: sent only when it changed, and to a client whose truck spawns)
    void SendWorldVehicleAppearance(std::int32_t objectId, const VehicleAppearance& appearance);
    // That client's truck's appearance as the server has it (its puppet's, RemotePlayer::puppetAppearance), sent to
    // every playing client when it changed - its owner too, whose own truck takes it (ClientSession::
    // GetOwnAppearance).
    void SharePuppetAppearance(PlayerId playerId, const VehicleAppearance& appearance);
    // That client's truck is now this one (a truck trade the server checked): its puppet is made of it, the others
    // see it, the co-op save keeps it.
    void SetPlayerTruck(PlayerId playerId, const std::string& prototypeName, const VehicleAppearance& appearance);

    // handler gets each client that starts getting the world (it is sent the whole world).
    void SetClientJoinedHandler(std::function<void(PlayerId playerId)> handler) { clientJoinedHandler = std::move(handler); }
    // handler gets each player whose truck leaves the session (it left, or loads the level again), with its last
    // state, for the co-op save.
    void SetPlayerRemovedHandler(std::function<void(const RemovedPlayer& removed)> handler)
    {
        playerRemovedHandler = std::move(handler);
    }
    // handler gets each client that leaves the session (said so or timed out).
    void SetPlayerLeftHandler(std::function<void(const LeftPlayer& left)> handler) { playerLeftHandler = std::move(handler); }

    // A client's truck's health, fuel and shells (its puppet's: the server decides them, the client's own word is
    // not taken) and how much of that client's healing it has added, every tick. Sent (PlayerHealth) only when they
    // changed (the fuel by FuelStep at least, or by any amount once it stands: a truck that stopped, in a town, has
    // the server's fuel exactly, which a refuel's price is worked out from). The fuel and shells are also what the
    // others get of that truck (its relayed State), and the co-op save's. lastShot: the latest of the client's shots
    // the server fired before it read them (ShotsManager), so the client compares its shells only once its own shots
    // are all in them.
    void SetPlayerHealth(PlayerId playerId, float health, float healing, const TruckSupplies& supplies,
                         std::uint32_t lastShot = 0);
    // That client gets its truck's health, fuel and shells again, changed or not.
    void ResendPlayerHealth(PlayerId playerId);
    // The server's record of a client's truck's fuel and shells: the last set, or the co-op save's from its spawn
    // until then (not known: none).
    TruckSupplies GetPlayerSupplies(PlayerId playerId) const;
    // The serialized truck a client's spawn was given (SpawnOrder::serializedTruck), for its new puppet: taken once;
    // empty once taken.
    std::string TakeSerializedTruck(PlayerId playerId);

    // Its game time (milliseconds, EngineGame::GetGameTime; -1: none), every tick (the clock runs). Sent only to a
    // client that gets the world, to a client that asks (GameTimeRequest) and to all when the clock jumps. The jumps:
    // ReportGameTimeChange once SetGameTimeChangesReported is on, else what this sees of the game time
    // (GameTimeJumpMilliseconds, GameTimeStillSeconds).
    void SendGameTime(std::int64_t gameTime, double now);
    // The game tells of its clock's jumps (GameTimeChangedEvent): only ReportGameTimeChange makes them, SendGameTime
    // looks for none.
    void SetGameTimeChangesReported(bool reported) { gameTimeChangesReported = reported; }
    // Its game's clock jumped to gameTime (set, or runs again after standing still): it goes to every playing client
    // at once.
    void ReportGameTimeChange(std::int64_t gameTime);
    // Its weather (index, EngineGame::GetWeather; -1: none) and the part of the day its world shows (EngineGame::
    // GetDayTime), when the game applied them (WeatherAppliedEvent). Sent when one changed and to a client that gets
    // the world.
    void SetWeather(std::int32_t weather, std::int32_t dayTime);
    // What its radar shows, when its scripts changed it (RadarChangedEvent). A change goes to every playing client.
    void SetRadar(const RadarSettings& radar);
    // What its radar shows now (none: no radar), asked for when a client's truck spawns (a saved game brings its own
    // radar without a script): that client gets it too.
    using RadarSource = std::function<std::optional<RadarSettings>()>;
    void SetRadarSource(RadarSource source) { radarSource = std::move(source); }
    // Its caravan, when it changed. A change goes to every playing client (and the caravan as it is then to a client
    // whose truck spawns).
    void SetCaravan(const CaravanState& caravan);
    // handler gets each client's leadership request as it arrives, each once.
    void SetLeaderChangeHandler(std::function<void(const LeaderChangeRequest& request)> handler)
    {
        leaderChangeHandler = std::move(handler);
    }

    // The clients' town requests that arrived since the last call, each once; each needs an AnswerTownRequest (the
    // client's next one waits for it). queued: the request waits in its gate's line (its turn is told another way).
    std::vector<ReceivedTownRequest> TakeTownRequests();
    void AnswerTownRequest(PlayerId playerId, std::uint32_t sequence, bool allowed, bool queued = false);
    // handler gets the clients' reloads as they arrive, each once; each needs an AnswerGunReload with the guns the
    // puppet could not reload (in the handler or later; the client's next one waits for it).
    void SetGunReloadHandler(std::function<void(const ReceivedGunReload& reload)> handler)
    {
        gunReloadHandler = std::move(handler);
    }
    void AnswerGunReload(PlayerId playerId, std::uint32_t sequence, std::uint32_t refusedWeapons);
    // handler gets the clients' dialog requests as they arrive, each once; each needs an AnswerDialog (in the handler
    // or later; the client's next one waits for it).
    void SetDialogRequestHandler(std::function<void(const ReceivedDialogRequest& request)> handler)
    {
        dialogRequestHandler = std::move(handler);
    }
    void AnswerDialog(PlayerId playerId, std::uint32_t sequence, NetworkProtocol::Dialog answer);
    // The votes of client playerId's story walker as its player is to see them (Votes::Describe): when they differ
    // from the ones it has, they go to it (VoteState). An unknown client: nothing.
    void SetClientVotes(PlayerId playerId, std::vector<SharedVote> votes);
    // handler gets each client's choice when it arrives, in order, each once (each answered by the client's next
    // VoteState).
    using VoteCastHandler = std::function<void(const ReceivedVoteCast& cast)>;
    void SetVoteCastHandler(VoteCastHandler handler) { voteCastHandler = std::move(handler); }

    // A scene script it ran, to every connected client (reliably, in order). Sent at once, ahead of the world
    // vehicle states of this tick (the client's copies wait for its script).
    void SendSceneEvent(const SceneEvent& sceneEvent);
    // A scene event for one client only, in its stream with the rest (reliably, in order). False when that client
    // does not play (yet): it gets nothing then.
    bool SendSceneEventTo(PlayerId playerId, const SceneEvent& sceneEvent);
    // Its level ticks per second and each client's ping, to every admin client, with whether that admin may show the
    // server's window (serverViewExposedTo) (ServerStats).
    void SendServerStats(float ticksPerSecond, const std::function<bool(PlayerId)>& serverViewExposedTo);
    // A message box of the level's scripts for that player (the story teller, a personal trigger's player) to answer
    // (MessageBoxQuestion): the question's number, 0 when that player does not play. Several may be open at once,
    // each for its player: its answer, once it arrived (only that player's counts), GetMessageBoxAnswer and the answer
    // handler, until ForgetMessageBox.
    std::uint32_t AskMessageBox(PlayerId playerId, std::int32_t messageId, bool pause);
    std::optional<std::int32_t> GetMessageBoxAnswer(std::uint32_t question) const;
    void ForgetMessageBox(std::uint32_t question) { hosting.messageBoxQuestions.erase(question); }
    void SetMessageBoxAnswerHandler(std::function<void(std::uint32_t question, std::int32_t answer)> handler)
    {
        messageBoxAnswerHandler = std::move(handler);
    }

    // What a client whose truck spawns gets in its scene events, before the events that follow (CoopMode adds them in
    // this order): the scene objects (the buildings and effects its level's scripts created, for it to create the ones its fresh
    // level lacks), the breakable objects (to break and remove its own as the server's are), the loot chests (copies
    // of them, none of its own), the towns' gates, the players inside the towns (TownPlayers), the turrets' states,
    // the towns' shops (their articles), the towns' storages, the quests' states (PresentQuests, or ShareQuests for a
    // player that joined the caravan), the rest of the story (quest items, spoken counts, story variables, records),
    // the sides' relationships, the vehicles' damage and their parts' hits, the towns' jobs.
    // One of them: its scene events for the spawned player, split into parts (NetworkProtocol::Split*), and what they
    // are (the log names it).
    using SceneSource = std::function<std::vector<SceneEvent>(PlayerId spawnedPlayerId)>;
    // Sent in the order they are added.
    void AddSceneSource(std::string name, SceneSource source) { sceneSources.push_back({std::move(name), std::move(source)}); }
    void ClearSceneSources() { sceneSources.clear(); }
    // Its turrets' aims in this update (StaticAutoGunAims, unreliable), to the clients in its level.
    void SendStaticAutoGunAims(const std::vector<StaticAutoGunAim>& aims);

private:
    enum class JoinState
    {
        Waiting,   // not in the server's level: admitted or not, loading it
        InLevel,   // ready in the server's level: gets the world (EnterLevel), watches, waits for a place
        SpawnSent, // place sent, no State yet
        Playing,   // its truck is in the server's level
    };

    // A client's numbered requests of one kind (from 1, one at a time: each after the answer to the one before). The
    // connection is reliable, so the next one has the next number; what has another is not a request of now.
    struct RequestChannel
    {
        std::uint32_t taken = 0;  // the newest taken

        bool TakeNext(std::uint32_t sequence)
        {
            if (sequence != taken + 1)
            {
                return false;
            }
            taken = sequence;
            return true;
        }
        // An answer is for the newest request taken only.
        bool IsNewest(std::uint32_t sequence) const { return sequence == taken; }
    };

    // A client's messages of one kind that the server sends on to others (chat lines, map squares, nav points, town
    // prices, the game time it asks for), at most at a rate: one client must not fill the others' send buffers, which
    // ends their connections. A bucket of tokens that refills at rate a second up to burst; each message takes its cost.
    struct RateLimit
    {
        double tokens = -1.0;     // -1: full (nothing taken yet)
        double filled = 0.0;      // when it was last filled
        std::size_t dropped = 0;  // dropped since the last log line
        double logged = -1.0;     // when the last log line was written (-1: never)

        bool Take(double now, double rate, double burst, double cost)
        {
            tokens = tokens < 0.0 ? burst : std::min(burst, tokens + (now - filled) * rate);
            filled = now;
            if (tokens < cost)
            {
                return false;
            }
            tokens -= cost;
            return true;
        }
    };
    static constexpr double ThrottleLogSeconds = 10.0;

    struct ClientConnection
    {
        NetworkAddress address;
        std::string playerName;
        PlayerCharacter character;      // its Hello's
        std::uint32_t levelNumber = 0;  // the server level it has loaded (its last Hello)
        std::uint32_t admittedLevelNumber = 0;  // the server level it was let into (Join)
        bool ready = false;             // ... and waits there for its place
        JoinState joinState = JoinState::Waiting;
        std::uint32_t joinOrder = 0;    // when it came (the queue's order)
        NetworkProtocol::SpawnPacket spawn;  // its newest place (SpawnSent: until its first State)
        TruckMoveCheck moveCheck;            // the places of its States (SetServerTruckReader)
        std::deque<TimedState> recentStates;  // GetRecentStates
        double lastMoveCorrection = -1.0;    // when its truck was last sent back to the server's copy
        unsigned refusedMoves = 0;           // States refused since then
        double lastActivity = 0.0;  // when its player last did something (PlayerActivity, its truck's spawn)
        bool afk = false;           // away: no activity for afkSeconds
        double afkSince = 0.0;
        // the server's record of its truck (its spawn's, then a truck trade the server checked): what it drives -
        // its States are taken as this type, whatever they say
        std::string truckPrototype;
        // its truck's fuel and shells as the server counts them (its puppet's, SetPlayerHealth; the co-op save's
        // from its spawn until then): what its relayed States carry
        TruckSupplies truckSupplies;
        std::string serializedTruck;  // its new puppet is made of this (SpawnOrder::serializedTruck; taken once)
        // its truck's health as the server decides it (-1: not set since its spawn) and the healing added: what
        // PlayerHealth sends, numbered (healthSequence)
        float truckHealth = -1.0f;
        float truckHealing = 0.0f;
        std::uint32_t truckLastShot = 0;  // what PlayerHealth sent
        float lastFuel = -1.0f;           // SetPlayerHealth's last fuel, sent or not (a standing fuel goes)
        std::uint32_t healthSequence = 0;
        // scene events and the chat lines to it: numbered from 1 in a stream of their own (a client that joins
        // again gets a new stream)
        std::uint32_t sceneStream = 0;
        std::uint32_t nextSceneSequence = 1;
        std::uint32_t cutsceneEndSequence = 0;  // its last scene event that ended a cutscene
        std::uint32_t seenSceneEvents = 0;      // of its stream, how many its game reported having
        std::deque<std::pair<std::uint32_t, double>> unseenSceneEvents;  // sent, not reported yet: sequence, time
        bool behind = false;                    // IsPlayerBehind
        std::uint32_t statesHeldUntil = 0;      // its States not taken until it has this scene event (HoldStatesUntilSceneSeen)
        double statesHeldSince = 0.0;           // ... since then
        std::uint32_t leaderRequestSequence = 0;  // its newest leadership request (CaravanLeader)
        RequestChannel townRequests;  // TownRequest
        RequestChannel gunReloads;    // GunReloadRequest
        // the votes of its walker (SetClientVotes), numbered (VoteState)
        std::vector<SharedVote> votes;
        std::uint32_t votesSequence = 0;
        RequestChannel voteCasts;  // VoteCast (a VoteState names the newest taken)
        std::uint32_t cinematicSkipSequence = 0;  // its newest CinematicSkip taken
        RequestChannel dialogs;  // Dialog
        bool respawnRequested = false;  // destroyed, wants a new truck (its Hello)
        bool respawnSpawnSent = false;  // ... and its place was sent (it plays again with its first State)
        AdminCommandChannel adminCommands;  // to it (and the newest from it)
        std::int32_t money = -1;            // its money: the record that decides it (-1: no spawn yet)
        std::uint32_t givenInventorySequence = 0;  // counts its GiveInventory (OwnInventory)
        std::uint32_t appliedInventorySequence = 0;  // ... the newest its truck has (OwnInventoryApplied)
        std::uint32_t rewardSequence = 0;          // counts its GiveReward (PlayerReward)
        RequestChannel takes;             // TakeChests
        RequestChannel inventoryChanges;  // InventoryChange
        RequestChannel townDeals;         // TownDeal and the exchange window's steps
        std::uint32_t chatStream = 0;          // its chat lines' stream (a restarted client has a new one)
        std::uint32_t chatReceivedSequence = 0;  // ... the newest taken
        std::uint32_t nextChatSequence = 1;  // the other players' lines to it, in its sceneStream
        RateLimit chatLimit;      // its chat lines
        RateLimit mapCellsLimit;  // its map squares (MapCells: a token a square)
        RateLimit mapMarksLimit;  // its nav points and town prices
        RateLimit gameTimeLimit;  // its GameTimeRequests
    };

    void UpdateRole(double now, const VehicleSnapshot* localVehicle) override;
    void SendLeave() override;
    void HandleMessage(const NetworkAddress& source, NetworkProtocol::Message& message, double now) override;
    // that client is gone
    void OnConnectionClosed(const NetworkTransport::Closed& closed) override;

    // A Hello that may not join (its nickname is another client's than except's, or it is banned): the client is told
    // (JoinRefused). The reason for the log; empty: it may.
    std::string RefuseHello(const NetworkAddress& address, const NetworkProtocol::HelloPacket& packet, PlayerId except);
    // Takes cost tokens of that client's bucket of one kind (RateLimit): false when its message is above the rate and
    // dropped; the drops are logged at most every ThrottleLogSeconds.
    bool Throttle(PlayerId playerId, RateLimit& limit, double now, double rate, double burst, double cost, const char* what);
    // a level name of a client's message is the server's level's (any case): what its player can see on its map
    bool IsServerLevel(std::string_view name) const;
    void UpdateAfk(double now);
    void UpdateBehind(double now);
    void SetAdminTruckState(const NetworkProtocol::AdminCommand& command);
    void SendAdminTruckStates();
    // the destroyed players changed (counted by livesSequence): to every client that gets the world
    void ShareLives();
    void PutHealth(PlayerId playerId, const ClientConnection& connection);
    // The server's state as a message, the newest of its kind: to every client that gets the world when it changes,
    // to a client entering the level (EnterLevel) as it is then.
    NetworkProtocol::AfkPlayersPacket MakeAfk() const;
    NetworkProtocol::AdminTruckStatesPacket MakeAdminTruckStates() const;
    NetworkProtocol::PlayerLivesPacket MakeLives() const;
    NetworkProtocol::RadarSettingsPacket MakeRadar() const;  // with a radar (SetRadar)
    NetworkProtocol::CaravanStatePacket MakeCaravan() const;  // with a caravan (SetCaravan)
    NetworkProtocol::GameTimePacket MakeGameTime() const;
    NetworkProtocol::WeatherPacket MakeWeather() const;  // with a level's weather (weather >= 0)
    void PutVotes(const ClientConnection& connection);
    void QueueChatLine(PlayerId playerId, const std::string& text);
    void HandleTownRequest(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::TownRequestPacket& packet);
    void HandleGunReload(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::GunReloadRequestPacket& packet);
    void HandleDialogRequest(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::DialogPacket& packet);
    void HandleVoteCast(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::VoteCastPacket& packet);
    void HandleAdminCommand(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::AdminCommandPacket& packet);
    void HandleTakeChests(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::TakeChestsPacket& packet);
    void HandleInventoryChange(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::InventoryChangePacket& packet);
    void HandleTownDealStep(PlayerId playerId, ClientConnection& connection, std::uint32_t sequence,
                            const NetworkProtocol::TownDeal& deal);
    void HandleGameTimeRequest(PlayerId playerId, ClientConnection& connection,
                               const NetworkProtocol::GameTimeRequestPacket& packet, double now);
    void HandleCinematicSkip(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::CinematicSkipPacket& packet);
    void HandleMessageBoxAnswer(PlayerId playerId, const NetworkProtocol::MessageBoxAnswerPacket& packet);
    void HandleHostRoleCommand(PlayerId playerId, const NetworkProtocol::HostRoleCommandPacket& packet);
    void HandleHello(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::HelloPacket& packet);
    void HandleState(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::StatePacket& packet, double now);
    void RefuseMove(PlayerId playerId, ClientConnection& connection, const Vector3& place,
                    const std::optional<ServerTruck>& serverTruck, double now);
    void HandleChat(PlayerId playerId, ClientConnection& connection, const NetworkProtocol::ChatMessagePacket& message,
                    double now);
    void RelayVoiceFrame(PlayerId playerId, const ClientConnection& connection, const NetworkProtocol::VoiceFramePacket& message);
    void UpdateCaravan();
    // that player's truck is not destroyed: a new one, or the player is gone
    void ForgetDestroyedPlayer(PlayerId playerId);
    void PutSceneEvent(ClientConnection& connection, const SceneEvent& sceneEvent);
    void QueueSceneObjects(PlayerId spawnedPlayerId, ClientConnection& connection);
    // the client loaded its level and is ready in it: it gets the world from now on (InLevel)
    void EnterLevel(PlayerId playerId, ClientConnection& connection);
    // the client gets the world (its level is the server's): InLevel, SpawnSent or Playing
    static bool GetsWorld(const ClientConnection& connection) { return connection.joinState != JoinState::Waiting; }
    void QueueAppearance(const ClientConnection& connection, NetworkProtocol::AppearanceSubject subject, std::int32_t id,
                         const VehicleAppearance& appearance);
    void QueueAppearances(PlayerId spawnedPlayerId);
    void QueueWorldSpawns(const ClientConnection& connection);
    void ForgetRemotePlayer(PlayerId playerId, RemovedPlayer::Leave leave = RemovedPlayer::Leave::Level);
    void QueuePlayerNames(PlayerId spawnedPlayerId);
    void PutPlayerName(const ClientConnection& connection, PlayerId playerId);
    NetworkProtocol::JoinPacket MakeJoin() const;
    void PutSpawn(PlayerId playerId, ClientConnection& connection, const SpawnOrder& spawn);
    NetworkProtocol::WelcomePacket MakeWelcome(PlayerId playerId) const;
    void SetClientWaiting(PlayerId playerId, ClientConnection& connection);
    // an admin's command is done here and / or sent to the clients it concerns
    void RouteAdminCommand(const NetworkProtocol::AdminCommand& command);
    // its prototypes' names, in parts as big as a reliable message may be, after the Welcome and before any message
    // with a prototype id
    void PutPrototypeNames(const NetworkAddress& address);
    PlayerId RegisterClient(const NetworkAddress& address);
    template <class Pick>
    std::vector<WaitingPlayer> CollectWaiting(Pick pick) const;
    // reason: for the log; timedOut: its connection was lost (not closed by its game); connectionEnded: the transport
    // ended its connection already (a Closed), so it is not closed here: its address may have a new connection
    void RemoveClient(PlayerId playerId, std::string_view reason, bool timedOut = false, bool connectionEnded = false);
    // to the clients that get the world (GetsWorld), or (worldOnly false: Leave, LevelChange) to all, but except
    void SendToAllClients(const NetworkProtocol::Message& message, PlayerId exceptPlayerId, bool worldOnly = true,
                          Delivery delivery = Delivery::Reliable);
    // to every client that gets the world (GetsWorld), encoded once
    void SendToWorldClients(const NetworkProtocol::Message& message, Delivery delivery = Delivery::Reliable);
    void SendEncodedToWorldClients(std::span<const std::uint8_t> encoded, Delivery delivery);

    std::size_t maximumPlayers = MaximumPlayers;
    std::map<PlayerId, ClientConnection> clients;
    ServerDrivenTruckReader serverDrivenTruckReader;
    ServerTruckReader serverTruckReader;
    struct NamedSceneSource
    {
        std::string name;
        SceneSource source;
    };
    std::vector<NamedSceneSource> sceneSources;  // AddSceneSource
    std::string levelName;          // the level it plays (empty: none)
    bool levelHeld = false;         // its level is held (SetLevelHeld)
    std::uint32_t levelNumber = 1;  // counts its level loads (1: the main menu at the start)
    std::string hostRoleKey;  // SetHostRoleKey
    bool gameTimeChangesReported = false;  // ReportGameTimeChange makes the jumps
    RadarSource radarSource;
    bool allPlayersAdmins = false;
    NetworkProtocol::CinematicSkipMode cinematicSkipMode = NetworkProtocol::CinematicSkipMode::VotingHalf;
    NetworkProtocol::VoiceChatMode voiceChatMode = NetworkProtocol::VoiceChatMode::Disabled;
    float localVoiceDistance = 0.0f;
    bool syncInspector = false;  // [server] sync-inspector
    struct OpenMessageBox
    {
        PlayerId playerId = NetworkProtocol::UnassignedPlayerId;  // asked of
        std::optional<std::int32_t> answer;                         // once it arrived
    };
    std::function<void(std::uint32_t, std::int32_t)> messageBoxAnswerHandler;
    double afkSeconds = 15.0 * 60.0;  // SetAfkSettings
    double afkKickSeconds = 0.0;
    CinematicSkipHandler cinematicSkipHandler;
    CinematicCopyEndedHandler cinematicCopyEndedHandler;
    PersonalTriggerHandler personalTriggerHandler;
    std::function<void(PlayerId, std::uint32_t, bool)> personalCutsceneEndHandler;
    MoneyTransferredHandler moneyTransferredHandler;
    InventoryAppliedHandler inventoryAppliedHandler;
    GetUnstuckRequestHandler getUnstuckRequestHandler;
    HostRoleCommandHandler hostRoleCommandHandler;
    ChatCommandHandler chatCommandHandler;
    BanCheck banCheck;
    QuestChangeHandler questChangeHandler;
    ShotsHandler shotsHandler;
    VoteCastHandler voteCastHandler;
    TownDealHandler townDealHandler;
    std::function<void(PlayerId, bool)> behindHandler;
    std::function<void(PlayerId)> clientJoinedHandler;
    std::function<void(const RemovedPlayer&)> playerRemovedHandler;
    std::function<void(const LeftPlayer&)> playerLeftHandler;
    std::function<void(const LeaderChangeRequest&)> leaderChangeHandler;
    std::function<void(const ReceivedGunReload&)> gunReloadHandler;
    std::function<void(const ReceivedDialogRequest&)> dialogRequestHandler;

    // What this server shares with its clients and keeps of their requests while it hosts: a new Start begins with a
    // fresh one, so nothing of a hosting before lives on (its settings and handlers above are its game's, set before
    // a Start; its clients are cleared apart).
    struct Hosting
    {
        std::set<PlayerId> serverDrivenPlayers;  // SetServerDriven
        std::uint32_t worldSequence = 0;
        std::uint32_t physicsSequence = 0;  // of the last PhysicsMoves
        std::uint32_t lastSceneStream = 0;
        std::uint32_t staticAutoGunAimsSequence = 0;  // the last update's aims
        std::uint32_t nextJoinOrder = 0;
        PlayerId hostRolePlayerId = NetworkProtocol::UnassignedPlayerId;
        bool hostRoleLeft = false;
        std::uint32_t gameTimeSequence = 0;  // counts its game time's jumps
        std::int64_t gameTime = -1;          // its game time at the last SendGameTime
        double lastGameTimeUpdate = -1.0;    // when (-1: not yet)
        double gameTimeStillSince = -1.0;    // its game time has not changed since then (-1: it runs)
        std::map<std::int32_t, VehicleAppearance> worldAppearances;  // the world vehicles' (sent)
        // the world vehicles spawned to the clients, each with its last state (for a client that comes into the level)
        std::map<std::int32_t, NetworkProtocol::WorldVehicleSpawnPacket> worldSpawns;
        std::int32_t weather = -1;           // -1: none (no level)
        std::int32_t dayTime = -1;           // the part of the day its world shows (-1: none)
        std::uint32_t weatherSequence = 0;   // counts its weather's (and part of the day's) changes
        std::optional<RadarSettings> radar;  // what its radar shows (none: not known yet)
        std::uint32_t radarSequence = 0;     // counts its radar's changes
        std::optional<CaravanState> caravan;  // its caravan (none: not known yet)
        std::uint32_t caravanSequence = 0;    // counts its caravan's changes
        std::vector<TakeChestsRequest> takeRequests;       // not taken yet
        std::vector<ReceivedTownRequest> townRequests;     // not taken yet
        std::vector<InventoryChangeRequest> inventoryChanges;  // not taken yet
        std::map<PlayerId, std::uint32_t> playerLives;  // every player's truck now (counts their trucks)
        std::uint32_t livesSequence = 0;     // counts the changes of destroyedPlayers / caravanDestroyed
        std::uint32_t messageBoxQuestion = 0;  // the newest question's number (AskMessageBox)
        std::map<std::uint32_t, OpenMessageBox> messageBoxQuestions;  // by number, until ForgetMessageBox
        std::uint32_t afkSequence = 0;    // AfkPlayers sent
    };
    Hosting hosting;
};
