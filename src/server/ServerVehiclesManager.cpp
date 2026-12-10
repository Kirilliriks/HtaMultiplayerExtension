// ServerVehiclesManager.cpp

#include "server/ServerVehiclesManager.h"

#include "data/VehiclePrototypes.h"
#include "listeners/PuppetListener.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"
#include "objects/EngineObject.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"
#include "server/ServerTownStoragesManager.h"
#include "server/objects/WrappedServerPlayerVehicle.h"

#include <algorithm>
#include <optional>
#include <string>
#include <utility>
#include <vector>

// controlled by its player again: back under the mod's control at its player's place (a town's path driver may have
// driven it meanwhile)
void ServerVehiclesManager::BeforeSynchronize()
{
    for (const PlayerId playerId : std::exchange(resumedPuppets, {}))
    {
        const auto puppet = puppets.find(playerId);
        const auto player = session.GetRemotePlayers().find(playerId);
        if (puppet != puppets.end() && player != session.GetRemotePlayers().end() && player->second.hasVehicle)
        {
            puppet->second.GetController().TakeControl(player->second.vehicle);
        }
    }
}

void ServerVehiclesManager::UpdatePuppet(PlayerId playerId, Puppet& puppet, const RemotePlayer& player, double now)
{
    PuppetState& state = states[playerId];
    TakeNewTruckAppearance(playerId, puppet, state, player);
    if (!state.suppliesTaken)
    {
        TakeSupplies(playerId, puppet, state);
    }
    if (state.suppliesTaken)
    {
        UpdateClientHealth(playerId, puppet, state, player, now);
    }
    else
    {
        puppet.GetController().UpdateHealth(player.vehicle.health);
    }
}

// its player does not control it now: what its game sends does not move it
bool ServerVehiclesManager::IsHeld(PlayerId playerId, Puppet& puppet)
{
    if (!playersWithoutControl.contains(playerId))
    {
        return false;
    }
    if (stoppedPuppets.insert(playerId).second)
    {
        puppet.GetController().StopInPlace();
    }
    return true;
}

// A new puppet (a joined, respawned or traded truck) is made as the server's record of that truck (its spawn's, a
// checked truck trade's); after that its parts change only by what the server checks (the inventory window, chests,
// town deals), which then share the puppet's (SharePuppetAppearance).
void ServerVehiclesManager::TakeNewTruckAppearance(PlayerId playerId, Puppet& puppet, PuppetState& state,
                                                   const RemotePlayer& player)
{
    if (state.appearanceTaken)
    {
        return;
    }
    if (puppet.vehicle.IsSerialized())
    {
        // made of its spawn's serialized truck: its parts are that truck's
        state.appearanceTaken = true;
        SharePuppetAppearance(serverSession, playerId, puppet.vehicle);
        return;
    }
    if (!player.puppetAppearance)
    {
        return;
    }
    puppet.GetController().ApplyAppearance(*player.puppetAppearance);
    state.appearanceTaken = true;
    SharePuppetAppearance(serverSession, playerId, puppet.vehicle);
}

// A new puppet made again of its prototype takes the fuel and shells counted on the puppet before it (the game
// deleted that one); none: its own. One made of its spawn's serialized truck has that truck's own. Its guns may come
// a tick later (its appearance): tried for MaximumSupplyTries ticks.
void ServerVehiclesManager::TakeSupplies(PlayerId playerId, Puppet& puppet, PuppetState& state)
{
    constexpr int MaximumSupplyTries = 20;
    if (puppet.vehicle.IsSerialized())
    {
        state.suppliesTaken = true;
        return;
    }
    const TruckSupplies supplies = serverSession.GetPlayerSupplies(playerId);
    if (puppet.vehicle.ApplySupplies(supplies))
    {
        if (supplies.fuel >= 0.0f || !supplies.weaponsAmmunition.empty())
        {
            Log::Write("player {}: puppet has the host's fuel {:.1f} and shells of {} gun(s)", playerId, supplies.fuel,
                       supplies.weaponsAmmunition.size());
        }
        state.suppliesTaken = true;
    }
    else if (++state.suppliesTries >= MaximumSupplyTries)
    {
        Log::Write("player {}: puppet's guns are not the {} the host counted; its own shells kept", playerId,
                   supplies.weaponsAmmunition.size());
        state.suppliesTaken = true;
    }
}

bool ServerVehiclesManager::ExchangeTruck(PlayerId playerId, EngineTown& town, const EngineVehicle& truck,
                                          const EngineTradeWindow& window)
{
    const auto puppet = puppets.find(playerId);
    const auto player = session.GetRemotePlayers().find(playerId);
    EngineVehicle* const oldVehicle = puppet != puppets.end() ? puppet->second.vehicle.GetEngineVehicle() : nullptr;
    if (oldVehicle == nullptr || player == session.GetRemotePlayers().end())
    {
        return false;
    }
    const int oldId = puppet->second.vehicle.GetObjectId();
    const int truckId = truck.GetId();
    {
        // the truck leaving the storage is the mod's (the puppet), no world vehicle; so is the town's new one
        const WorldVehiclesListener::OwnCreationScope ownCreation;
        if (!window.Deal(town, *oldVehicle))
        {
            return false;
        }
        ServerTownStoragesManager::RestockBought(town, {truckId});
    }
    VehicleSnapshot state = player->second.vehicle;
    state.prototypeName = EnginePrototype::GetName(truck.GetPrototypeId());
    // the puppet itself takes the trade (its team goes to the new truck)
    WrappedServerPlayerVehicle old(std::move(puppet->second.vehicle));
    std::optional<WrappedPlayerVehicle> taken = old.TakeOverTruck(truckId, state);
    // the old truck is the town's now; one the town did not take is nobody's (as in the game)
    if (const EngineObject* const oldObject = EngineObject::Find(oldId); oldObject != nullptr && !oldObject->IsInRepository())
    {
        Log::Write("player {}: traded truck {} is in no storage; removed", playerId, oldId);
        old.Remove();
    }
    if (!taken)
    {
        Log::Write("player {}: truck {} it traded for is no vehicle here; a new puppet follows", playerId, truckId);
        puppets.erase(puppet);
        OnPuppetGone(playerId);
        ReportPuppetsChanged();
        return true;
    }
    Puppet& traded = puppet->second;
    traded.vehicle = std::move(*taken);
    PuppetListener::AddPlayerTruck(traded.vehicle.GetObjectId());
    ReportPuppetsChanged();
    traded.vehicle.SetImmortalMode(false);  // so this game's damage to it shows (and is sent)
    traded.failedUpdates = 0;
    traded.shownName.clear();
    PuppetState& tradedState = states[playerId];
    tradedState.appearanceTaken = true;  // the truck itself is the server's record
    tradedState.suppliesTaken = true;    // its own fuel and shells
    return true;
}

void ServerVehiclesManager::SharePuppetAppearance(ServerSession& session, PlayerId playerId,
                                                  const WrappedPlayerVehicle& puppet)
{
    if (VehicleAppearance appearance; ReadPuppetAppearance(puppet, appearance))
    {
        session.SharePuppetAppearance(playerId, appearance);
    }
}

bool ServerVehiclesManager::ReadPuppetAppearance(const WrappedPlayerVehicle& puppet, VehicleAppearance& appearance)
{
    const EngineVehicle* const vehicle = puppet.GetEngineVehicle();
    if (vehicle == nullptr || !puppet.ReadAppearance(appearance))
    {
        return false;
    }
    for (VehicleAppearance::Part& part : appearance.parts)
    {
        // the body parts (chassis, cabin, basket) carry the guns: only the guns and gadgets
        if (std::ranges::find(VehiclePrototypes::BodySlotNames, part.slotName) != VehiclePrototypes::BodySlotNames.end())
        {
            continue;
        }
        const EngineObject* const object = vehicle->GetPart(part.slotName);
        // a part's own fields carry its truck's gadgets (the game puts their changes on a part entering a slot and
        // takes them off one leaving it), and so does its SaveXml: serialized with them taken off, as it would be on
        // no truck, so the game that puts the copy on a slot of its truck adds that truck's gadgets once
        const bool gadgetsOff = object != nullptr && vehicle->ApplyGadgetsToPart(*object, false);
        const std::optional<std::string> text = object != nullptr ? object->SaveXml() : std::nullopt;
        if (gadgetsOff)
        {
            vehicle->ApplyGadgetsToPart(*object, true);
        }
        if (std::vector<std::uint8_t> serialized = text ? ObjectXmlCodec::Encode(*text) : std::vector<std::uint8_t>();
            serialized.size() <= NetworkProtocol::MaximumSerializedPartBytes)
        {
            part.serialized = std::move(serialized);
        }
    }
    return true;
}

// The puppet's health is the client's truck's (the hits in this game decide it). It starts from the client's own,
// then takes the client's repairs (the State's healing) as far as the client paid for them (ApproveHealing), and is
// sent to the client every tick.
void ServerVehiclesManager::UpdateClientHealth(PlayerId playerId, Puppet& puppet, PuppetState& state,
                                               const RemotePlayer& player, double now)
{
    float health = 0.0f;
    if (!puppet.vehicle.GetHealth(health))
    {
        return;
    }
    if (!state.healthStarted)  // a new puppet (a new truck, connection or level: OnPuppetGone made a new state)
    {
        // a new puppet made of its Spawn's serialized truck has that truck's health, as the client's truck
        // made of the same text: the client's States may still be of the truck before (a truck change)
        if (!puppet.vehicle.IsSerialized())
        {
            health = std::max(player.vehicle.health, VehiclePuppetController::MinimumHealth);
            puppet.vehicle.SetHealth(health);
        }
        state.healthStarted = true;
        state.appliedHealing = player.healing;
        state.healingAllowance = 0.0f;
        state.unpaidHealingSince = -1.0;
    }
    else if (player.healing < state.appliedHealing)
    {
        // the client took back a repair the server had not added (its deal refused, OnOwnRepairUndone): its count
        // goes down, the puppet's health stays the server's (the client's reported health is never taken here)
        Log::Write("player {}: its healing count went down to {:.1f} (was {:.1f}); the puppet's health stays", playerId,
                   player.healing, state.appliedHealing);
        state.appliedHealing = player.healing;
        state.unpaidHealingSince = -1.0;
    }
    else if (player.healing > state.appliedHealing && health > 0.0f)
    {
        // its workshop repaired the puppet already (ServerTownDealsManager's repair): the client's report of its own
        // repair is counted against it, not added again
        const float healing = std::min(player.healing - state.appliedHealing, state.healingAllowance);
        if (healing > 0.0f)
        {
            state.appliedHealing += healing;
            state.healingAllowance -= healing;
        }
        if (player.healing > state.appliedHealing + VehiclePuppetController::HealthTolerance)
        {
            if (state.unpaidHealingSince < 0.0)
            {
                state.unpaidHealingSince = now;
            }
            else if (now - state.unpaidHealingSince > UnpaidHealingSeconds)
            {
                Log::Write("player {}: healing of {:.1f} not paid for; not added", playerId,
                           player.healing - state.appliedHealing);
                state.appliedHealing = player.healing;  // its truck takes the puppet's health again
                state.unpaidHealingSince = -1.0;
            }
        }
        else
        {
            state.unpaidHealingSince = -1.0;
        }
    }
    // its count of the fuel and shells (the puppet keeps its own)
    serverSession.SetPlayerHealth(playerId, health, state.appliedHealing, puppet.vehicle.ReadSupplies(),
                                  lastShotFunction ? lastShotFunction(playerId) : 0);
}

bool ServerVehiclesManager::ApproveHealing(PlayerId playerId, float health)
{
    if (!puppets.contains(playerId) || !(health > 0.0f))
    {
        return false;
    }
    states[playerId].healingAllowance += health;
    return true;
}

std::vector<ServerVehiclesManager::DestroyedPuppet> ServerVehiclesManager::TakeDestroyedPlayers()
{
    std::vector<DestroyedPuppet> destroyed;
    destroyed.swap(destroyedPuppets);
    return destroyed;
}

bool ServerVehiclesManager::IsDestroyedHere(PlayerId playerId, const Puppet& puppet, const RemotePlayer& player)
{
    return IsClientTruckDestroyed(playerId, puppet, player);
}

// Whether the client's truck is destroyed in this game: its puppet died (the hits here decide it), lost its chassis
// (nothing left to drive), or the client's State says it has no health left (it died in the client's game first).
// Reported once (TakeDestroyedPlayers).
bool ServerVehiclesManager::IsClientTruckDestroyed(PlayerId playerId, const Puppet& puppet, const RemotePlayer& player)
{
    const EngineVehicle* const engineVehicle = puppet.vehicle.GetEngineVehicle();
    float health = 0.0f;
    const char* reason = nullptr;
    const auto state = states.find(playerId);
    if (engineVehicle->GetChassis() == nullptr)
    {
        reason = "its puppet lost its chassis";
    }
    else if (puppet.vehicle.GetHealth(health) && health <= 0.0f)
    {
        reason = "its puppet died";
    }
    else if (state != states.end() && state->second.healthStarted && player.vehicle.health <= 0.0f)
    {
        reason = "it died in the player's game";
    }
    if (reason == nullptr)
    {
        return false;
    }
    destroyedPuppets.push_back({playerId, engineVehicle->GetLastDamageSource(), engineVehicle->GetDeathKind()});
    Log::Write("player {}: truck destroyed ({})", playerId, reason);
    return true;
}

void ServerVehiclesManager::SetPlayersWithoutControl(std::set<PlayerId> players)
{
    for (const PlayerId playerId : stoppedPuppets)
    {
        if (!players.contains(playerId))
        {
            resumedPuppets.insert(playerId);
        }
    }
    std::erase_if(stoppedPuppets, [&players](PlayerId playerId) { return !players.contains(playerId); });
    playersWithoutControl = std::move(players);
}
