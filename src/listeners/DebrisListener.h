// DebrisListener.h
//
// The vehicles' debris, for DebrisManager: the parts a vehicle loses (VehiclePartLostEvent: a
// dying vehicle's wheels fly off, its parts break into splinters, its chassis is blown off) and
// the objects that fly from each - the wheel itself, the splinters created during the loss
// (ObjectCreatedEvent between its stages) - until they are removed (ObjectRemovedEvent); a level
// load (LevelLoadedEvent) ends them all. Blocking (a co-op client): this game's vehicles lose no
// part of their own; only the losses DebrisManager mirrors from the host (SetLosingOwn) happen.
// Watched debris (Watch, the host's): PhysicsObjectMovedEvent after every update in which a
// piece moved and when it came to rest; the last of each per tick is kept.

#pragma once

#include "listeners/BodyMove.h"
#include "listeners/EngineListener.h"
#include "math/MathTypes.h"
#include "network/packets/SceneEventPackets.h"

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <utility>
#include <vector>

class DebrisListener : public EngineListener
{
public:
    // A part a vehicle lost, with this game's debris of it.
    struct Loss
    {
        int vehicleObjectId = -1;
        ScenePartLoss::Kind kind = ScenePartLoss::Kind::BrokenOff;
        std::string slotName;  // empty: a wheel
        int wheelIndex = -1;
        float force = 0.0f;
        std::vector<int> debrisIds;  // the wheel itself, then the splinters, in their order
    };

    // A watched piece's body moved (or came to rest) in an update of the game.
    using Move = BodyMove;

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetBlocking(bool newBlocking) { blocking = newBlocking; }

    // The losses while this is set are the mod's own (DebrisManager's mirrors of the host's).
    void SetLosingOwn(bool losing) { losingOwn = losing; }

    // The losses since the last call, in their order.
    std::vector<Loss> TakeLosses() { return std::exchange(losses, {}); }
    // Follows this piece's moves (TakeMoves); false (logged) when it cannot.
    bool Watch(int objectId);
    // The watched pieces' last moves since the last call, by object id.
    std::map<int, Move> TakeMoves() { return std::exchange(moves, {}); }
    // The debris removed since the last call.
    std::vector<int> TakeRemoved() { return std::exchange(removed, {}); }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    EventResult OnVehiclePartLost(const VehiclePartLostEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);
    void OnObjectRemoved(const ObjectRemovedEvent& event);
    void OnPhysicsObjectMoved(const PhysicsObjectMovedEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    std::vector<Loss> openLosses;  // between their stages (innermost last)
    std::vector<Loss> losses;
    std::set<int> debris;
    std::set<int> watched;
    std::map<int, Move> moves;
    std::vector<int> removed;
    bool blocking = false;
    bool losingOwn = false;
};
