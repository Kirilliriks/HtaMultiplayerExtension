// ClientPlayerControls.h
//
// A client's own player's control of its truck (PlayerControls): the reasons the server gives it (SceneEvent
// PlayerControls, Apply), and its own besides, never sent:
//  - while one of the game's pausing windows is open (the inventory, journal, map and town panel, a talk, a message
//    box: GamePauseEvent; not the Esc menu alone), which in co-op do not stop the world, its driving and its guns are
//    off, the truck stops at once where it is (WrappedVehicle::StopInPlace) and the game's hand brake is held
//    (PlayerVehicleControl::SetHandBrakeHeld), as with its key held, so it stays there;
//  - while this game plays a cutscene (CinematicEvent: a story cutscene, a town's entry or exit drive) its guns are
//    off - the story teller keeps its truck for the cutscene's scripts, and a fire key held when it starts would go
//    on firing through it;
//  - while its truck waits for its place in the server's level.
// Without a server (alone, or a client that lost it) its player controls its truck.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/PlayerControls.h"

#include <functional>
#include <vector>

class ClientPlayerControls final : public PlayerControls
{
public:
    explicit ClientPlayerControls(ClientSession& session) : PlayerControls(session) {}

    // handler gets whether this game's own truck has the Ghost reason, when that changes.
    void SetOwnGhostHandler(std::function<void(bool ghost)> handler) { ownGhostHandler = std::move(handler); }

    // This game's own truck waits for its place in the server's level (hidden, the player watches the story
    // teller): no control of it, this game's own (not the server's).
    void SetOwnTruckWaiting(bool waiting);
    void SetOwnWindowOpen(bool open) override;
    void SetOwnCutscene(bool playing) override;

    // The server drives this game's own truck now (its ServerDriven reason).
    bool IsOwnTruckServerDriven() const { return (ownReasons & ServerDriven) != 0; }

    // The server's players without control (SceneEvent PlayerControls).
    void Apply(const std::vector<ScenePlayerControl>& withoutControl);

    void OnSessionChanged() override;
    void ForgetAll() override { ApplyOwn(0); }

private:
    void ApplyOwn(std::uint8_t reasons);

    std::function<void(bool)> ownGhostHandler;
    std::uint8_t ownReasons = 0;  // this game's own player's, as applied
    std::uint8_t receivedReasons = 0;  // ... as the server gave them
    bool ownTruckWaiting = false;
    bool ownWindowOpen = false;
    bool ownCutscene = false;
    bool ownApplied = false;  // ownReasons are what the game blocks
};
