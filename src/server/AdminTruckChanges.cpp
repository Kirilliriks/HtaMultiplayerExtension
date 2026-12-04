// AdminTruckChanges.cpp

#include "server/AdminTruckChanges.h"

#include "data/VehiclePrototypes.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "multiplayer/VehiclesManager.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "objects/EnginePrototype.h"
#include "server/ServerInventoryManager.h"
#include "server/ServerSession.h"
#include "server/ServerTownsManager.h"
#include "server/ServerVehiclesManager.h"
#include "server/UserJoinQueue.h"

#include <algorithm>
#include <format>
#include <functional>
#include <string_view>

namespace
{
    // The first prototype a truck of that kind is made of (one that names the kind its ParentPrototype; the
    // kind itself is abstract, the game makes no object of it); empty: none.
    std::string FindKindTruck(std::string_view kind)
    {
        for (int prototypeId = 0, count = EnginePrototype::GetCount(); prototypeId < count; ++prototypeId)
        {
            const std::string_view name = EnginePrototype::GetName(prototypeId);
            if (!EnginePrototype::IsAbstract(prototypeId) && EnginePrototype::IsKindOf(prototypeId, EngineClasses::Vehicle) &&
                EnginePrototype::GetParentName(prototypeId) == kind)
            {
                return std::string(name);
            }
        }
        return {};
    }

    // A kind's truck with its default parts: on its cabin and basket slots the first cabin and basket the game
    // lets on, in the game's prototype order (the data files list a kind's "...Cab01" and "...Cargo01" first),
    // and no guns.
    void PutDefaultParts(const WrappedVehicle& truck)
    {
        const EngineVehicle* const vehicle = truck.GetEngineVehicle();
        if (vehicle == nullptr)
        {
            return;
        }
        for (const std::string_view bodySlot : {VehiclePrototypes::CabinSlot, VehiclePrototypes::BasketSlot})
        {
            const std::string slotName(bodySlot);
            for (int prototypeId = 0, count = EnginePrototype::GetCount(); prototypeId < count; ++prototypeId)
            {
                if (vehicle->PartFitsSlot(slotName, prototypeId) && truck.SetNewPart(slotName, EnginePrototype::GetName(prototypeId)))
                {
                    break;
                }
            }
        }
        for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
        {
            if (std::ranges::find(VehiclePrototypes::BodySlotNames, slotName) == VehiclePrototypes::BodySlotNames.end() &&
                vehicle->GetPartPrototypeId(slotName) >= 0)
            {
                truck.RemovePart(slotName);
            }
        }
    }
}

void AdminTruckChanges::Run(const NetworkProtocol::AdminCommand& command)
{
    using Action = NetworkProtocol::AdminAction;
    const PlayerId playerId = command.GetTargetPlayerId();
    const WrappedPlayerVehicle* const puppet = vehicles.FindPuppet(playerId);
    const EngineVehicle* const vehicle = puppet != nullptr && puppet->IsValid() ? puppet->GetEngineVehicle() : nullptr;
    const int prototypeId = EnginePrototype::FindByName(command.prototypeName);
    std::string refusal;
    if (vehicle == nullptr || serverSession.IsPlayerDestroyed(playerId))
    {
        refusal = "the player has no living truck here";
    }
    else if (command.action == Action::ChangeTruck)
    {
        refusal = ChangeTruck(playerId, command.prototypeName);
    }
    else if (command.action == Action::SetPart)
    {
        const std::vector<std::string>& slotNames = VehiclePrototypes::GetPartSlotNames();
        const bool body = std::ranges::find(VehiclePrototypes::BodySlotNames, command.slotName) !=
                          VehiclePrototypes::BodySlotNames.end();
        const bool takeOff = command.prototypeName.empty();
        if (std::ranges::find(slotNames, command.slotName) == slotNames.end() ||
            command.slotName == VehiclePrototypes::ChassisSlot)
        {
            refusal = "no such slot (the chassis is the truck itself)";
        }
        else if (takeOff ? body : !vehicle->PartFitsSlot(command.slotName, prototypeId))
        {
            refusal = takeOff ? "a cabin or a basket is not taken off" : "the game does not let that part on the slot";
        }
        else if (!(takeOff ? puppet->RemovePart(command.slotName) : puppet->SetNewPart(command.slotName, command.prototypeName)))
        {
            refusal = "the game did not do it: " + LuaScript::GetLastError();
        }
        else
        {
            // a new basket changes the trunk too (what it does not hold goes into the box by the truck)
            ServerVehiclesManager::SharePuppetAppearance(serverSession, playerId, *puppet);
            inventory.GiveServerTrunk(playerId, *puppet);
        }
    }
    else
    {
        const int count = static_cast<int>(std::clamp(command.amount, 1.0f, 10000.0f));
        if (prototypeId < 0)
        {
            refusal = "no such prototype";
        }
        else if (!inventory.GiveReward(vehicles, playerId, prototypeId,
                                         command.action == Action::AddItems ? count : -count))
        {
            refusal = "the trunk did not take it";
        }
    }
    Log::Write("admin {} ('{}'): player {}'s truck: {} '{}'{}{}", command.adminPlayerId,
               serverSession.GetPlayerName(command.adminPlayerId), playerId,
               command.action == Action::ChangeTruck ? "new truck"
               : command.action == Action::SetPart   ? "part"
               : command.action == Action::AddItems  ? std::format("{:.0f} item(s) in", command.amount)
                                                     : std::format("{:.0f} item(s) out", command.amount),
               command.prototypeName, command.action == Action::SetPart ? " on " + command.slotName : std::string(),
               refusal.empty() ? std::string() : " NOT done: " + refusal);
}

// a new truck of the prototype as the game makes one (its own parts, an
// empty trunk; a kind's, an abstract prototype's: one of its trucks with the kind's default parts) replaces
// the player's where it stands. It comes as every truck does: the player's game gets it in a Spawn (its
// next truck), and the puppet here is made again of the same serialized truck. Empty when it is sent, else
// why not.
std::string AdminTruckChanges::ChangeTruck(PlayerId playerId, const std::string& prototypeName)
{
    const int prototypeId = EnginePrototype::FindByName(prototypeName);
    const auto player = serverSession.GetRemotePlayers().find(playerId);
    if (prototypeId < 0 || !EnginePrototype::IsKindOf(prototypeId, EngineClasses::Vehicle))
    {
        return "no truck prototype of that name";
    }
    const bool kind = EnginePrototype::IsAbstract(prototypeId);
    const std::string madeName = kind ? FindKindTruck(prototypeName) : prototypeName;
    if (madeName.empty())
    {
        return "no truck of that kind in the game's data";
    }
    if (player == serverSession.GetRemotePlayers().end() || !player->second.hasVehicle)
    {
        return "its truck's place is not known";
    }
    SpawnOrder spawn;
    if (!UserJoinQueue::MakeNewTruck(madeName, std::format("MultiplayerExtensionPlayer{}_truck", playerId), spawn,
                                     kind ? std::function<void(const WrappedVehicle&)>(PutDefaultParts)
                                          : std::function<void(const WrappedVehicle&)>()))
    {
        return "the game did not make that truck";
    }
    spawn.position = player->second.vehicle.position;
    spawn.rotation = player->second.vehicle.rotation;
    spawn.camera = player->second.camera;
    spawn.townName = towns.GetTownInside(playerId);
    if (!serverSession.SendTruckChange(playerId, spawn))
    {
        return "the player has no living truck in the level";
    }
    // the next puppet is made of the Spawn's truck, its trunk empty
    vehicles.Remove(playerId, "an admin changed its truck");
    inventory.Forget(playerId);
    return {};
}
