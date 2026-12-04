// PhysicsCopies.cpp

#include "client/PhysicsCopies.h"

#include <algorithm>
#include <utility>

int PhysicsCopies::Find(std::int32_t serverObjectId) const
{
    const auto copy = copies.find(serverObjectId);
    return copy != copies.end() ? copy->second : -1;
}

std::optional<std::int32_t> PhysicsCopies::FindServerId(int objectId) const
{
    const auto copy = std::ranges::find(copies, objectId, &std::map<std::int32_t, int>::value_type::second);
    return copy != copies.end() ? std::optional<std::int32_t>(copy->first) : std::nullopt;
}

PhysicsPuppetController& PhysicsCopies::Add(std::int32_t serverObjectId, int objectId, std::string logName,
                                            std::optional<std::uint32_t> sequence)
{
    copies[serverObjectId] = objectId;
    if (sequence)
    {
        moveOrder.Set(serverObjectId, *sequence);
    }
    else
    {
        moveOrder.Forget(serverObjectId);
    }
    return puppets.insert_or_assign(serverObjectId, PhysicsPuppetController(objectId, std::move(logName))).first->second;
}

void PhysicsCopies::Remove(std::int32_t serverObjectId)
{
    copies.erase(serverObjectId);
    puppets.erase(serverObjectId);
    moveOrder.Forget(serverObjectId);
}

void PhysicsCopies::ForgetObjects(const std::vector<int>& objectIds)
{
    for (const int objectId : objectIds)
    {
        std::erase_if(copies, [objectId](const auto& copy) { return copy.second == objectId; });
        std::erase_if(puppets, [objectId](const auto& puppet) { return puppet.second.GetObjectId() == objectId; });
    }
}

void PhysicsCopies::Clear()
{
    copies.clear();
    puppets.clear();
    moveOrder.Clear();
}

PhysicsPuppetController* PhysicsCopies::TakeLater(std::int32_t serverObjectId, std::uint32_t sequence)
{
    const auto puppet = puppets.find(serverObjectId);
    if (puppet == puppets.end() || !moveOrder.Take(serverObjectId, sequence))
    {
        return nullptr;
    }
    return &puppet->second;
}

void PhysicsCopies::Follow(const ReceivedPhysicsMove& received)
{
    const PhysicsMove& move = received.move;
    PhysicsPuppetController* const puppet = TakeLater(move.serverObjectId, received.sequence);
    if (puppet == nullptr)
    {
        return;  // not made here yet (its scene event brings its place), or older than what the copy has
    }
    if (move.moving)
    {
        puppet->AddPose(received.time, move.position, move.rotation);
    }
    else
    {
        puppet->AddRest(move.position, move.rotation);
    }
}

void PhysicsCopies::Update(double now)
{
    for (auto& [serverObjectId, puppet] : puppets)
    {
        puppet.Update(now);
    }
}
