// WorldObjectsListener.h
//
// Every scene object of the level, for WorldObjectsManager, from its creation (ObjectCreatedEvent:
// the level file's, a script's, a saved game's) to its removal (ObjectRemovedEvent): the
// breakable objects (trees, fences, barrels, posts, lampposts, walls) and the buildings and
// effects the scripts create (DummyObject, SgNodeObj); a level load (LevelLoadedEvent) ends them
// all. Of the breakable objects with a name
// (every copy of the level has the same names):
//  - recording (host): every change of their state (BreakableObjectStateEvent: a hit, an
//    explosion, a script) and their removal is reported (TakeChanges);
//  - blocking (client): their state does not change in this game; only SetState changes it
//    (the host's). Unnamed ones (the cables between posts) break in each game on their own;
//  - the object that moves after a change (TakeBroken: host, recorded; client, while the mod applies the host's
//    change, SetApplying): the breakable object itself when it is not destroyable and was knocked loose, else the
//    broken model (CompositeObj) its SetState makes in its place - right after the state event, before the game
//    goes on, so the next CompositeObj created is that object's.

#pragma once

#include "listeners/EngineListener.h"
#include "network/packets/SceneEventPackets.h"

#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>
#include <utility>
#include <vector>

class WorldObjectsListener : public EngineListener
{
public:
    enum class Kind : std::uint8_t
    {
        Breakable,  // BreakableObject
        Dummy,      // DummyObject (a script's building)
        SgNode,     // SgNodeObj (a script's effect)
    };

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();

    void SetRecording(bool newRecording) { recording = newRecording; }
    void SetBlocking(bool newBlocking) { blocking = newBlocking; }

    // recording: the changes of named breakable objects since the last call, in their order.
    std::vector<SceneBreakable> TakeChanges() { return std::exchange(changes, {}); }
    // blocking: the changes this game did not make since the last call.
    unsigned TakeBlockedCount() { return std::exchange(blockedCount, 0); }

    // The scene objects of the level now, by object id.
    const std::unordered_map<int, Kind>& GetObjects() const { return objects; }

    // The breakable object of this name; -1 when there is none.
    int FindBreakable(const std::string& objectName);

    // The changes not taken yet are dropped (the host's session before).
    void ForgetChanges() { changes.clear(); }

    // A named breakable object's change that made a moving object: the object itself (not destroyable, knocked loose)
    // or the broken model that took its place.
    struct Broken
    {
        std::string objectName;
        int objectId = -1;
    };
    std::vector<Broken> TakeBroken()
    {
        pendingName.clear();  // (a change that made no broken model)
        return std::exchange(broken, {});
    }
    // client: the mod sets the host's state of the object of this name (empty: done); EngineBreakableObject::SetState
    // raises no BreakableObjectStateEvent, so the broken model it makes is noted for this name.
    void SetApplying(std::string objectName) { pendingName = std::move(objectName); }

private:
    void OnLevelLoaded(const LevelLoadedEvent& event);
    void OnObjectCreated(const ObjectCreatedEvent& event);
    void OnObjectRemoved(const ObjectRemovedEvent& event);
    EventResult OnBreakableObjectState(const BreakableObjectStateEvent& event);

    // Game thread: the engine raises these on it, and the manager runs on its ticks.
    std::unordered_map<int, Kind> objects;
    std::unordered_map<std::string, int> breakablesByName;  // made when asked for, after a creation
    bool breakableNamesKnown = false;
    bool recording = false;
    bool blocking = false;
    std::vector<SceneBreakable> changes;
    unsigned blockedCount = 0;
    std::vector<Broken> broken;
    std::string pendingName;  // the object whose SetState runs: the next CompositeObj created is its broken model
};
