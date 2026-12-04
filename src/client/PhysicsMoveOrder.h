// PhysicsMoveOrder.h
//
// client: the newest PhysicsMoves sequence each copy of a server's object took (a loot chest, a piece of debris). The
// moves come unreliable and may arrive out of order: one older than what the copy has is dropped. The same sequence
// is taken again: a scene event's rest of an object names the sequence of the object's last move. The sequences wrap
// around.

#pragma once

#include <cstdint>
#include <map>

class PhysicsMoveOrder
{
public:
    // Taken (and noted as the object's newest) unless older than the newest it has.
    bool Take(std::int32_t objectId, std::uint32_t sequence)
    {
        const auto [newest, first] = sequences.try_emplace(objectId, sequence);
        if (!first && static_cast<std::int32_t>(sequence - newest->second) < 0)
        {
            return false;
        }
        newest->second = sequence;
        return true;
    }
    // A new copy starts at its object's sequence.
    void Set(std::int32_t objectId, std::uint32_t sequence) { sequences[objectId] = sequence; }
    void Forget(std::int32_t objectId) { sequences.erase(objectId); }
    void Clear() { sequences.clear(); }

private:
    std::map<std::int32_t, std::uint32_t> sequences;  // by the server's object id
};
