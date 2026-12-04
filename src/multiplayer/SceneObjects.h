// SceneObjects.h
//
// The level's barricades (EngineBarricade: sandbag walls and a turret) too: a game that loads the
// level fresh keeps or removes each by chance, so a client makes none of the level's own
// (GameMode::OnObjectCreating) and gets the host's, serialized, kept without a roll.
//
// The buildings and effects a level's scripts create (data\scripts\server.lua
// CreateNewDummyObject: a DummyObject with a model, CreateNewSgNodeObject: an SgNodeObj with a
// scene-graph node). A client loads the host's level fresh and none of its own scripts runs
// (SceneManager), so it lacks what the host's scripts made before it joined - r1m1: the houses
// of the first town (trigger CreateGloohoe), or their ruins once the town was destroyed. The host
// sends its objects when a client's truck spawns (ServerSession::
// SetSceneObjectsSource), the client makes its own match them; after that the host's scene
// scripts, which the client runs too, change both the same way.

#pragma once

#include "network/packets/SceneEventPackets.h"

#include <vector>

class SceneObjects
{
public:
    SceneObjects() = delete;

    // host: the level's top objects of these classes (not parts of another object) that have a
    // name - the scripts find them by it - and are saved with the game (not the mod's own).
    static std::vector<SceneObject> Collect();

    // client: makes this game's objects of these classes match the host's: one of the same name,
    // kind, prototype and model stays (moved to the host's place), a missing one is created, and
    // the others are removed (those the host's scripts removed, or one with another model).
    static void Mirror(const std::vector<SceneObject>& serverObjects);

    // client: Mirror makes one of the host's barricades now (its load must keep it: no roll).
    static bool IsCreatingBarricade() { return creatingBarricade; }

private:
    static inline bool creatingBarricade = false;
};
