// ServerPartDamageManager.h
//
// The server's part damage (PartDamageManager): each hit on a part of a vehicle the clients know (PartDamageListener:
// the hit as the part took it and what did it) goes to them as a scene event (SceneManager's stream: in order,
// acknowledged), then the parts whose health changed (a hit, a repair; nothing is read on a timer) are compared with
// what it last sent, and the changed ones go too - the part's own health (not the chassis': it is the vehicle's health,
// sent with its state) and every group's health and state. It keeps each part's last hits (until a repair) for a
// client whose truck spawns: it gets every damaged part of every such vehicle (CollectDamages), then those hits without
// their damage (CollectHits); the shot wheels go with the vehicle's damage and to a spawned truck.

#pragma once

#include "multiplayer/PartDamageManager.h"
#include "server/ServerSession.h"

#include <cstdint>
#include <deque>
#include <map>
#include <set>
#include <string>

class ServerPartDamageManager final : public PartDamageManager
{
public:
    explicit ServerPartDamageManager(ServerSession& session) : PartDamageManager(session), serverSession(session) {}

    // Every damaged part of the vehicles the clients know, for a client whose truck spawns.
    std::vector<SceneVehicleDamage> CollectDamages();
    // Each part's kept hits (without their damage and source) of the vehicles the clients know, for a client whose
    // truck spawns (after CollectDamages).
    std::vector<SceneVehicleHits> CollectHits();

    void ForgetAll() override;

private:
    void UpdateRole() override;
    void UpdateServer();
    void SendHits(const std::vector<PartDamageListener::Hit>& hits);

    ServerSession& serverSession;
    // each vehicle's parts as the clients last got them (by object id, then slot)
    std::map<int, std::map<std::string, ScenePartDamage>> sent;
    std::map<int, std::uint32_t> sentWheels;  // ... and its shot wheels
    // each vehicle's parts' last hits since their last repair, without damage and source
    std::map<int, std::map<std::string, std::deque<ScenePartHit>>> keptHits;
    std::set<int> loggedVehicles;  // each vehicle's first damage sent in a level is logged
};
