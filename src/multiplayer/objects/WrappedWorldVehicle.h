// WrappedWorldVehicle.h - a world vehicle: any vehicle that is not a player's truck (map
// vehicles, script and engine spawns). The host's game runs them; on a client each is the puppet
// of the host's vehicle (ObtainPuppet): the client's own vehicle of the same name (from its own
// map or scripts) is taken over if there is one.

#pragma once

#include "multiplayer/objects/WrappedTeam.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "network/WorldVehicleSnapshot.h"

#include <optional>
#include <set>
#include <string_view>

class WrappedWorldVehicle : public WrappedVehicle
{
public:
    using WrappedVehicle::WrappedVehicle;

    // Takes over this game's vehicle with the snapshot's object name (unless its id is in
    // takenObjectIds: already the puppet of another vehicle), or creates one with the host's
    // prototype, name and side in team (this game's copy of the host vehicle's team; without
    // one, in a team of its own), and makes it the puppet of the host's vehicle. Nothing if
    // neither works. adopted tells which happened.
    static std::optional<WrappedWorldVehicle> ObtainPuppet(const WorldVehicleSnapshot& snapshot,
                                                           const std::set<int>& takenObjectIds,
                                                           const WrappedTeam& team, bool& adopted);

private:
    // Creates the vehicle (a fallback prototype if this one cannot be created) and puts it into
    // the team; without a team, into a team of its own (LuaGame::CreateVehicle). Not valid if the
    // game cannot create any. Not reported as a world vehicle.
    static LuaVehicle Create(std::string_view prototypeName, std::string_view objectName, int belong,
                             const WrappedTeam& team, std::string_view logName);
};
