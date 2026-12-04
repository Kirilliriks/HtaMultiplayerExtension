// PhysicsCopies.h
//
// client: this game's copies of one kind of the server's physics objects (the loot chests, the pieces of debris):
// which object of this game copies which of the server's, each copy's PhysicsPuppetController, and the newest of the
// server's moves each copy took (PhysicsMoveOrder). A copy and its puppet are added and forgotten together.

#pragma once

#include "client/ClientSession.h"
#include "client/PhysicsMoveOrder.h"
#include "client/objects/PhysicsPuppetController.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <vector>

class PhysicsCopies
{
public:
    // This game's copy of the server's object (-1: none).
    int Find(std::int32_t serverObjectId) const;
    // The server's object this game's object copies (nothing: not a copy).
    std::optional<std::int32_t> FindServerId(int objectId) const;
    // The server's object id -> this game's copy, for every copy.
    const std::map<std::int32_t, int>& GetAll() const { return copies; }
    // objectId copies the server's object from now on, with a new puppet. It takes the server's moves after sequence
    // (the server's object's when the copy was made), or any of them without one.
    PhysicsPuppetController& Add(std::int32_t serverObjectId, int objectId, std::string logName,
                                 std::optional<std::uint32_t> sequence = std::nullopt);
    void Remove(std::int32_t serverObjectId);
    // This game's objects the game removed: their copies are forgotten.
    void ForgetObjects(const std::vector<int>& objectIds);
    void Clear();

    // The copy's puppet when the move or rest of this sequence is later than the last one it took (taken from now
    // on); null for an older one, or without a copy.
    PhysicsPuppetController* TakeLater(std::int32_t serverObjectId, std::uint32_t sequence);
    // A move of the server's object: its copy goes through the pose in its time, or ends at the rest.
    void Follow(const ReceivedPhysicsMove& received);
    // Once a tick: every copy where the server's object was PhysicsPuppetController::DelaySeconds ago.
    void Update(double now);

private:
    std::map<std::int32_t, int> copies;                       // the server's object id -> this game's copy
    std::map<std::int32_t, PhysicsPuppetController> puppets;  // the server's object id -> its copy's
    PhysicsMoveOrder moveOrder;                               // the newest move each copy took
};
