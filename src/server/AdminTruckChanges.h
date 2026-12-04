// AdminTruckChanges.h
//
// An admin's change of a player's truck (the ImGui window's Truck Change; the session lets only an admin's
// through): a new truck of a type, a part on a slot (only what the game itself lets on it), items into or out of its
// trunk. The puppet is the server's record of the truck, and the player's game follows it: a new truck comes as every
// truck does, in a Spawn; a part and the trunk as after the player's own inventory window (the puppet's appearance and
// trunk given to the player's game).

#pragma once

#include "network/NetworkProtocol.h"

#include <string>

class ServerInventoryManager;
class ServerSession;
class ServerTownsManager;
class VehiclesManager;

class AdminTruckChanges
{
public:
    AdminTruckChanges(ServerSession& serverSession, VehiclesManager& vehicles, ServerInventoryManager& inventory,
                      ServerTownsManager& towns)
        : serverSession(serverSession), vehicles(vehicles), inventory(inventory), towns(towns)
    {
    }

    // The command (ChangeTruck, SetPart, AddItems, RemoveItems) done on its target player's truck, or why not (logged).
    void Run(const NetworkProtocol::AdminCommand& command);

private:
    // a new truck of the prototype in place of the player's: empty when it is sent, else why not
    std::string ChangeTruck(PlayerId playerId, const std::string& prototypeName);

    ServerSession& serverSession;
    VehiclesManager& vehicles;
    ServerInventoryManager& inventory;
    ServerTownsManager& towns;
};
