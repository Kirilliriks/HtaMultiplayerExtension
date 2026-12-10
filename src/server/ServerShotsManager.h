// ServerShotsManager.h
//
// The server's part of the players' shots (ShotsManager): each shot a client sent is checked against
// the puppet's gun (the shot numbers rise, the muzzle is near the puppet gun's, the direction within
// its reach, the shots no faster than the gun's rate, the ammunition the game's) and fired from that
// gun through the game's own shot (EngineGun::FireShot: along the client's direction). A ray: the
// game's ray, its hit and damage, the vehicles near it hit as they were at the client's view time
// (its record of where they were, at most MaximumRewindSeconds ago, the time bounded by the client's
// measured ping) - none of them is moved. A shell: it flies in its world from the client's muzzle (a
// mine lies where the client's lies), a rocket toward the client's target when the game's own lock
// would keep that object (EngineObject::IsLockableTarget; else it flies straight), and hits there. The
// puppet's guns fire nothing of their own (VehiclePuppetController). A rocket's target must also be the
// client's lock as the server follows it from the aim points of its States: the vehicle its aim rested
// on for most of the game's LockTimeout, dropped once it lies far behind where the player aims (the
// game's lock leaves the screen; the server does not see that screen). The tick after, the client gets
// the health of every vehicle its rays could hit; a shell's hit comes with the server's states.
// A player who does not control its truck (PlayerControls: a cutscene, a talk, a town, a gate's passage) or whose
// truck is a ghost after a gate fires nothing: its shots are refused (counted all the same).
// A ram of a client's truck is the same: its puppet's contacts with other vehicles - world vehicles, other players'
// trucks, bots - do nothing here (VehicleContactEvent blocked: the puppet follows States that already carry the truck's
// bounce, so it meets the other late, slow or not at all); the client's game sends the start of each contact its truck
// has with one (Ram), and the game's handler of two touching vehicles runs for it here (EngineVehicle::RunContact): the
// other as it was at the client's view time, the truck near the point in one of its last States and at the velocity of
// the one of them nearest the client's. Two players' trucks: the first of their two games' Rams counts, the other's
// within CoverSeconds is the same ram. Each taken Ram stands for one contact of its pair that the puppet has within
// CoverSeconds (held already, or the next to come); every other contact of the puppet is held (with its velocities
// then) and run here once the client's Ram would have come (its ping and ContactWaitSeconds), so a client that sends no
// Ram - to spare its truck a ram - gets the server's own contact, and its Ram within CoverSeconds after that is that ram.

#pragma once

#include "multiplayer/ShotsManager.h"
#include "server/RocketLock.h"
#include "server/ServerSession.h"
#include "server/ServerWorldVehiclesManager.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

class ServerShotsManager final : public ShotsManager
{
public:
    static constexpr double MaximumRewindSeconds = 0.25;  // no target is taken back further
    static constexpr double HistorySeconds = 1.0;          // its record of where vehicles were

    ServerShotsManager(ServerSession& session, const ServerWorldVehiclesManager& worldVehicles)
        : ShotsManager(session), serverSession(session), serverWorldVehicles(worldVehicles)
    {
    }

    // A player left: its id may go to the next who joins, whose shots count from 1 again.
    void ForgetPlayer(PlayerId playerId) { shooters.erase(playerId); }
    // The players who do not control their trucks now, and those whose trucks are ghosts after a gate
    // (PlayerControls' changed and ghosts changed handlers): their shots are refused.
    void SetPlayersWithoutControl(std::set<PlayerId> players) { playersWithoutControl = std::move(players); }
    void SetPlayersWithoutGuns(std::set<PlayerId> players) { playersWithoutGuns = std::move(players); }
    // The latest of the player's shots taken here (fired, or refused: counted all the same) since this level's start
    // or its join, 0: none.
    std::uint32_t GetLastShot(PlayerId playerId) const
    {
        const auto shooter = shooters.find(playerId);
        return shooter != shooters.end() ? shooter->second.lastShot : 0;
    }

    void ForgetAll() override;

private:
    struct Pose
    {
        double time = 0.0;
        Vector3 position;
        Quaternion rotation;
    };
    // a client's shots so far
    struct Shooter
    {
        std::uint32_t lastShot = 0;
        std::map<int, double> tokens;        // per gun (object id): shots it may fire now
        std::map<int, double> tokenTimes;    // ... when they were counted
        std::deque<std::pair<std::uint32_t, std::uint32_t>> unanswered;  // (the tick they were fired in, the last shot)
        std::set<int> targets;               // the vehicles they could hit (object ids)
        RocketLock lock;  // its rocket lock, from the aim points of its States (UpdateLocks)
    };

    void StartRole() override;
    void UpdateRole() override;
    bool FiresFromShots() const override { return true; }
    int FindOwnHitTarget(const VehicleDamagedEvent& event) const override;
    void Refuse(const char* reason);
    void TakeShots(PlayerId playerId, const NetworkProtocol::ShotsPacket& shots);
    void FireShot(PlayerId playerId, Shooter& shooter, const NetworkProtocol::Shot& shot);
    void TakeRam(PlayerId playerId, const NetworkProtocol::Ram& ram);
    EventResult OnVehicleContact(const VehicleContactEvent& event);
    // a client's view time (the host's clock, ms, as it sent it): bounded by its ping and MaximumRewindSeconds
    double FindViewTime(PlayerId playerId, std::uint32_t viewTime) const;
    // the held contacts whose Ram did not come: the server's own contact runs
    void RunHeldContacts();
    // where every vehicle a shot may hit was, each tick
    void RecordPoses();
    // each client's rocket lock from its aim points, since the last call (step: seconds)
    void UpdateLocks(double step);
    void SendAnswers();
    // the vehicle's pose at that time from the record (between the two around it)
    bool FindPose(int objectId, double time, Pose& pose) const;

    ServerSession& serverSession;
    const ServerWorldVehiclesManager& serverWorldVehicles;  // the vehicles it records
    std::map<int, std::deque<Pose>> poses;  // by object id
    // a client's puppet's own contact with another vehicle, held for its Ram (OnVehicleContact)
    struct HeldContact
    {
        double time = 0.0;
        PlayerId playerId = 0;  // the puppet's player
        EngineProtocolVehicleContact contact{};  // the puppet first; its slot names point into slot and otherSlot
        std::string slot;
        std::string otherSlot;
    };
    static constexpr double CoverSeconds = 1.0;         // a Ram and a puppet's contact of its pair this near are one ram
    static constexpr double ContactWaitSeconds = 0.2;  // a held contact waits the player's ping and this for its Ram
    static constexpr double ContactGapSeconds = 0.3;   // a pair's contact after this long without one starts another
    struct PairRam
    {
        double time = 0.0;
        std::optional<PlayerId> by;  // the player whose Ram it was; none: the server's own contact
    };
    std::map<std::pair<int, int>, PairRam> rams;  // by the two vehicles' object ids, lower first: its last ram
    std::map<std::pair<int, int>, std::deque<double>> openRams;  // ... the taken Rams no puppet contact matched yet
    std::map<std::pair<int, int>, double> ownContacts;  // ... the puppet's own last contact's time
    std::vector<HeldContact> heldContacts;
    std::map<PlayerId, Shooter> shooters;
    std::set<PlayerId> playersWithoutControl;  // SetPlayersWithoutControl
    std::set<PlayerId> playersWithoutGuns;     // SetPlayersWithoutGuns
    std::uint32_t firedShots = 0;
    std::map<std::string, std::uint32_t> refusedShots;  // by reason, since the last stats line
    double lastStatsTime = 0.0;
    double lastLockTime = -1.0;
    float lockTimeout = 0.0f;  // the game's LockTimeout (0: not read yet; below 0: not known, no hold rule)
};
