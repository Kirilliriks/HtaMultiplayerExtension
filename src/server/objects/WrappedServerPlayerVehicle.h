// WrappedServerPlayerVehicle.h
//
// The server's part of a player's puppet (WrappedPlayerVehicle): its truck traded in a town. It takes the puppet over
// (moved from the puppets' list) for the trade and gives the new puppet back.

#pragma once

#include "multiplayer/objects/WrappedPlayerVehicle.h"

#include <optional>

class WrappedServerPlayerVehicle final : public WrappedPlayerVehicle
{
public:
    explicit WrappedServerPlayerVehicle(WrappedPlayerVehicle&& puppet) : WrappedPlayerVehicle(std::move(puppet)) {}

    // This puppet's truck was traded for another truck of this game that the puppet's team holds now
    // (EngineTown::ExchangeVehicle, the game's own truck deal): a puppet of that one in the same team, made as
    // SpawnPuppet makes one (at the snapshot, of its prototype); this one is a puppet no more (StopPuppet; no
    // physics anchor, its hits anger no side) and stays where the deal put it. Nothing when the object is no vehicle
    // here (this one is then as it was).
    std::optional<WrappedPlayerVehicle> TakeOverTruck(int objectId, const VehicleSnapshot& state);

private:
    using WrappedPlayerVehicle::WrappedPlayerVehicle;
};
