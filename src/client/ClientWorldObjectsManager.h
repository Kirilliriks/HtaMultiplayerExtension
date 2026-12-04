// ClientWorldObjectsManager.h
//
// A client's breakable objects (WorldObjectsManager): while connected its own hits, explosions and scripts do not
// change them; the server's changes do (Apply), and with the server's names it removes its own the server does not
// have (broken and gone, or not in the server's saved game). The pieces applying the server's change made are kept for
// the server's debris event (TakeOwnPieces).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/WorldObjectsManager.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>
#include <unordered_set>

class ClientWorldObjectsManager final : public WorldObjectsManager
{
public:
    explicit ClientWorldObjectsManager(ClientSession& session) : WorldObjectsManager(session) {}

    // This game's pieces of the breakable object of that name, made by applying the server's change (taken once;
    // none: that change made none here).
    std::optional<BreakablePieces> TakeOwnPieces(const std::string& objectName);
    // A scene event of the server's breakable objects (Breakables, PresentBreakables).
    void Apply(const SceneEvents::Breakables& sceneEvent);
    void Apply(const SceneEvents::PresentBreakables& sceneEvent);

    void ForgetAll() override;

private:
    void UpdateRole() override;
    void ApplyChange(const SceneBreakable& breakable);
    void RemoveAbsent();

    std::unordered_set<std::uint32_t> serverPresent;     // the server's names so far (PresentBreakables)
    std::map<std::string, BreakablePieces> ownPieces;  // by the object's name, until the server's debris takes them
};
