// ServerInventoryManager.h
//
// The server's part of the trunks (InventoryManager). It gives a client's truck its trunk (session
// GiveInventory) whenever the client gets a new puppet: the trunk the player had (a new truck
// bought, a puppet made again), none after its truck was destroyed (a destroyed truck's trunk is
// gone); a puppet made of its spawn's serialized truck keeps that truck's own trunk (the client's
// truck, made of the same text, has it too); and after a refusal. It records a puppet's trunk wherever the server
// changes or gives it (RecordTrunk: the window's moves, a take, a deal, a reward, a script's change), not on a
// timer (GetKnownInventory: a puppet made again carries it, the game's save gives it to the level's truck).
// A story's reward object for a member without a truck (destroyed, not placed yet) waits for its next truck.
// Taking chests: its game takes them with the client's puppet (EngineVehicle::TakeFromChests: its
// room, first come first served) and tells the client what it got (kinds into the trunk, guns onto
// slots).
// The inventory window: it checks a client's change (CheckInventoryChange: nothing made up, the chests
// still there and near the puppet as the game finds them) and does it with the puppet as the game's window does
// (MoveWithPuppet): the puppet's ground fills as the window's opening fills it (EngineVehicle::FillGround), each
// item moves itself (its affixes, condition) between the ground, the trunk, the gun slots and the cabin's gadget slots, and the
// ground closes again after each request (EngineVehicle::CloseGround: the chests get back what is left
// of theirs, what was put down goes into the first of them or the game's own box by the puppet), so
// its chests are right between two moves. Refused or closing: the client gets those chests again
// (refused: and the puppet's trunk and slots back).

#pragma once

#include "multiplayer/CoopSave.h"
#include "multiplayer/InventoryManager.h"
#include "server/ServerChestsManager.h"
#include "server/ServerSession.h"

#include <string_view>

class WrappedPlayerVehicle;

class ServerInventoryManager final : public InventoryManager
{
public:
    ServerInventoryManager(ServerSession& session, ServerChestsManager& chests)
        : InventoryManager(session), serverSession(session), chests(chests)
    {
        serverSession.SetInventoryAppliedHandler([this](PlayerId playerId,
                                                        const std::vector<NetworkProtocol::ObjectPair>& objects)
                                                 { PairObjects(playerId, objects); });
    }

    // Which of the server's objects a client's own object of its truck is (its trunk's, a part its inventory window
    // took off a slot, an item it took from a chest); nothing: none known. The client names its objects by its own
    // ids, and every message that puts an object into its truck pairs it, in the order the client sent them.
    std::optional<std::int32_t> FindServerObject(PlayerId playerId, std::int32_t objectId) const;
    void PairObjects(PlayerId playerId, const std::vector<NetworkProtocol::ObjectPair>& objects);

    // The players whose trucks are ghosts after a gate (PlayerControls Ghost): their takes take nothing and their
    // inventory windows' moves are refused.
    void SetPlayersWithoutInventory(std::set<PlayerId> players) { playersWithoutInventory = std::move(players); }

    // A truck's trunk item objects (guns, gadgets), each serialized, for OwnInventory.
    static std::vector<NetworkProtocol::SerializedItem> SerializeTrunkObjects(const EngineVehicle* vehicle);
    // The number of items in a puppet's trunk for a result, its list in the log (-1: the sync inspector is off, or
    // it cannot be read).
    std::int32_t ReadTrunkCount(PlayerId playerId, const EngineVehicle* puppet) const;
    // What that client's truck carries, as the server has it (its puppet's trunk, recorded last); nothing: not known.
    std::optional<std::vector<SavedItem>> GetKnownInventory(PlayerId playerId) const;
    // That client left (after its record was made).
    void Forget(PlayerId playerId);
    // The puppet's trunk as it is now is the server's record of it (GetKnownInventory): the server changed it, the
    // client's game the same (a deal, a window's move). Nothing: it cannot be read.
    std::optional<std::vector<NetworkProtocol::InventoryItem>> RecordTrunk(PlayerId playerId,
                                                                           const WrappedPlayerVehicle& puppet);
    // The client gets its trunk as the puppet has it now (after a deal the game's own code did on the puppet: the
    // client's trunk follows the server's, not what its own game made of it), recorded (RecordTrunk).
    void GiveServerTrunk(PlayerId playerId, const WrappedPlayerVehicle& puppet);
    // The puppet's trunk items put at the cells the client's window left them at (cells by the client's ids): the
    // game's windows keep an item where it was dropped, and the host's moves put each at its first free place, so
    // without it a place free in the client's trunk can be taken in the host's. False: one is not at its cell.
    bool ArrangeTrunk(PlayerId playerId, const WrappedPlayerVehicle& puppet,
                      const std::vector<NetworkProtocol::TrunkCell>& cells) const;
    // What that client's open inventory window put down with no chest near (held on its puppet's ground until the
    // window closes) goes back into its puppet's trunk, so the truck recorded now carries it (a leave, a save, the next
    // location); what the trunk has no room for goes into the game's box by the puppet, as the window's closing puts
    // it. giveTrunk: a client that plays on gets its trunk as the server has it then.
    void TakeBackWindowGround(PlayerId playerId, const VehiclesManager& vehiclesManager, bool giveTrunk);
    // A story reward for that client (count below 0: what its talk took): its puppet's trunk gets count more of
    // that prototype as the game gives the player's truck items (what does not fit: in the game's box by the
    // puppet; held until the client's open inventory window closes), and the client its trunk as the server has
    // it. False when it has no puppet or it could not be done (the trunk as it was is given all the same).
    bool GiveReward(const VehiclesManager& vehiclesManager, PlayerId playerId, std::int32_t prototypeId,
                    std::int32_t count);
    // A copy of a story's reward object (its serialization: affixes, condition) for that client's puppet, given as
    // the game gives a truck an item object (EngineVehicle::AddObject: its trunk, else the game's box by it). The
    // caller gives the client its trunk. Without a truck now (none, destroyed, its trunk still to be given) the copy
    // waits for its next one (GivePendingRewards). False when the copy cannot be made or given.
    bool GiveRewardObject(const VehiclesManager& vehiclesManager, PlayerId playerId, std::int32_t objectId);

    void ForgetAll() override;

private:
    struct PendingGive
    {
        std::vector<SavedItem> inventory;
        double since = 0.0;
    };

    void UpdateRole(const VehiclesManager& vehiclesManager, const std::set<int>& changedAppearances, double now) override;
    // a client's new puppet (its id changed) gets the player's trunk, and so does the client.
    void GiveNewPuppets(const VehiclesManager& vehiclesManager, double now);
    void GivePendingTrunks(const VehiclesManager& vehiclesManager, double now);
    void ChangeForClients(const VehiclesManager& vehiclesManager);
    NetworkProtocol::InventoryChangeResult ChangeWithPuppet(PlayerId playerId, const WrappedPlayerVehicle& puppet,
                                                            const NetworkProtocol::InventoryChange& change);
    static bool MoveWithPuppet(EngineVehicle& vehicle, EngineRepository& ground,
                               const std::map<std::int32_t, std::int32_t>& clientObjects,
                               const NetworkProtocol::InventoryChange& change,
                               std::vector<NetworkProtocol::ObjectPair>& pairs, std::string& reason);
    // False when what the window put down could not go into a box (it is back in the trunk).
    bool CloseWindowGround(PlayerId playerId, const WrappedPlayerVehicle* puppet, bool accepted);
    // The ground given back as the game's window does (PutGroundBack's comment); false: items were left (back in the
    // trunk now).
    static bool PutGroundBack(PlayerId playerId, EngineVehicle& vehicle, EngineRepository& ground);
    // Before the put-back: each item on the ground whose chest the ground does not list becomes one of no chest
    // (PutGroundBack's comment).
    static void ForgetUnlistedChests(EngineRepository& ground);
    // What lies on the ground goes into the truck's trunk, as far as it has room; what is left on the ground.
    static std::vector<NetworkProtocol::InventoryItem> MoveGroundIntoTrunk(EngineVehicle& vehicle, EngineRepository& ground);
    // the reward objects that waited for their players' trucks, given to those that have one now
    void GivePendingRewards(const VehiclesManager& vehiclesManager);
    // a copy of the serialized item object given to the vehicle as the game gives it one (false: not made or given)
    bool AddObjectCopy(EngineVehicle& vehicle, const std::string& serialized);
    void TakeForClients(const VehiclesManager& vehiclesManager);
    EventResult OnItemsChange(const RepositoryItemsChangeEvent& event) override;
    // the clients whose puppets' trunks a script changed get their trunks
    void GiveScriptChangedTrunks(const VehiclesManager& vehiclesManager);
    static NetworkProtocol::TakeChestsResult TakeWithPuppet(const WrappedPlayerVehicle& puppet);

    ServerSession& serverSession;
    ServerChestsManager& chests;  // the chests a window or a take opens
    std::map<PlayerId, PendingGive> pendingGives;
    std::map<PlayerId, std::vector<std::string>> pendingRewards;  // serialized reward objects waiting for a truck
    std::map<PlayerId, std::vector<NetworkProtocol::InventoryItem>> known;  // the puppets' trunks
    std::map<PlayerId, int> puppetIds;  // each client's puppet the trunk was given to
    std::map<PlayerId, int> destroyedPuppets;  // ... the one seen destroyed (its trunk is gone)
    // each client's own objects -> the server's that they are (FindServerObject)
    std::map<PlayerId, std::map<std::int32_t, std::int32_t>> clientObjects;
    // the clients' takes and window moves not done yet
    std::vector<TakeChestsRequest> waitingTakes;
    std::set<PlayerId> playersWithoutInventory;
    std::vector<InventoryChangeRequest> waitingChanges;
    // the vehicles and repositories a script changed the items of (game thread; GiveScriptChangedTrunks)
    std::vector<std::pair<const void*, const void*>> scriptChanges;
};
