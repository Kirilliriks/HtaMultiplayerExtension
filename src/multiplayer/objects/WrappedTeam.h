// WrappedTeam.h
//
// A team in the running game: the group every vehicle of the game's scripts and generators
// belongs to (EngineClasses::Team, or a kind of it). The game's AI and scripts expect a vehicle's
// team to be a real team object; the engine checks it.
//
// A team can delete itself (e.g. after its only vehicle was destroyed), and the game's Lua object of a deleted team points to freed memory:
// calling a method on it crashes the game. So the team's object id is kept, and nothing is
// done with a team that is gone (EngineObject::Find checks the id as the game's own
// lookup by id does).

#pragma once

#include "lua/LuaGameObject.h"
#include "network/WorldVehicleSnapshot.h"

#include <string_view>
#include <utility>

class WrappedVehicle;

class WrappedTeam
{
public:
    WrappedTeam() = default;

    // The object as a team: not valid when it is none, or not of a team class.
    static WrappedTeam FromObject(LuaGameObject object);

    // This game's team with this object name; not valid when there is none.
    static WrappedTeam FindByName(std::string_view teamName);

    // A new empty team with the description's name and prototype (the plain "team" prototype
    // when that one cannot be created here); not valid when the game could not create it.
    static WrappedTeam Create(const VehicleTeam& description, int belong);

    // A team the caller knows to be one (e.g. what server.lua CreateTeam returned).
    explicit WrappedTeam(LuaGameObject object);

    // Holds a team (it may have been deleted by the game since, see Exists).
    bool IsValid() const { return object.IsValid(); }

    // The team still exists in the game.
    bool Exists() const;

    bool GetId(int& teamObjectId) const;

    // Its name, prototype and object id (what the host sends with each world vehicle). False when it
    // no longer exists.
    bool ReadDescription(VehicleTeam& description) const;

    // team:AddChild(vehicle); false when the team is gone.
    bool AddVehicle(const WrappedVehicle& vehicle) const;

    // team:Remove(); nothing (false) when the game has already deleted it.
    bool Remove() const;

private:
    LuaGameObject object;
    int objectId = -1;
};
