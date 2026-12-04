// PlayerControls.h
//
// Who controls each player's truck: its player, or nobody for a while. The server decides
// (ServerPlayerControls), for every player, why a player does not control its truck now:
//  - Cutscene: a member of the story walker whose shared cutscene plays, except its story teller
//    (the cutscene's scripts drive the teller's truck);
//  - Talk: every member of the walker while one of them talks with an npc;
//  - Town: a truck from its town's entry cutscene, through the town's window, to its exit
//    cutscene and its passing the gate on the way out;
//  - ServerDriven: a client whose truck the server drives (its passage through a town's gate,
//    TownsManager's passage handler): its game puts its truck where the server's States say from
//    this reason's start to its end, nothing else decides when;
//  - Ghost: a truck still a ghost after its passage through a town's gate (it touches another
//    one, TownsManager): its player drives it, but its guns, its inventory and its taking from
//    the ground are off (a ghost is not hit by the others' trucks: it gets no advantage of it).
// Each client's game takes its own player's control of its truck away meanwhile (ClientPlayerControls:
// PlayerVehicleControl::SetActionsBlocked: driving, the guns, the inventory; a key held then is released; the
// menus, the map, the camera and a cutscene's skip stay) and stops the truck at once where it is
// (WrappedVehicle::StopInPlace): its player cannot steer it out of trouble. A Ghost only: its game blocks the guns
// and the inventory, and shows its own popup (ClientMode's ghostPopup: ui\ghostwnd.xml).

#pragma once

#include "EngineProtocolApi.h"
#include "multiplayer/Session.h"
#include "network/packets/SceneEventPackets.h"
#include "tools/EngineProtocolScheduler.h"

#include <cstdint>
#include <string>

class StoryManager;

class PlayerControls
{
public:
    enum Reason : std::uint8_t
    {
        Cutscene = 1,
        Talk = 2,
        Town = 4,
        ServerDriven = 8,
        Ghost = 16,  // drives, without guns and inventory
    };
    static constexpr std::uint8_t NoControlReasons = Cutscene | Talk | Town | ServerDriven;

    explicit PlayerControls(Session& session) : session(session) {}
    virtual ~PlayerControls() = default;

    void Start(StoryManager& newStoryManager, EngineProtocolScheduler& newScheduler)
    {
        storyManager = &newStoryManager;
        scheduler = &newScheduler;
    }

    // The session's state changed (GameMode's refresh).
    virtual void OnSessionChanged() = 0;
    // A level is being loaded, or another session starts: every player controls its truck.
    virtual void ForgetAll() = 0;

    // A player's game's own reasons (ClientPlayerControls): one of the game's pausing windows is open (true) or
    // none is left (false); this game plays a cutscene (true) or its cutscene ended (false).
    virtual void SetOwnWindowOpen([[maybe_unused]] bool open) {}
    virtual void SetOwnCutscene([[maybe_unused]] bool playing) {}

protected:
    static constexpr int AllActions =
        EngineProtocolPlayerAction_Drive | EngineProtocolPlayerAction_Fire | EngineProtocolPlayerAction_Inventory;
    // a ghost: the guns, the inventory window and the taking from chests (EngineProtocol's Inventory)
    static constexpr int GhostActions = EngineProtocolPlayerAction_Fire | EngineProtocolPlayerAction_Inventory;
    // a player's game's own reasons, never sent
    static constexpr std::uint8_t OwnCutscene = 32;      // no guns
    static constexpr std::uint8_t OwnWindowOpen = 64;    // brakes
    static constexpr std::uint8_t OwnTruckWaiting = 128;  // no control
    // "... its truck" for the log
    static std::string DescribeState(std::uint8_t reasons);

    Session& session;
    StoryManager* storyManager = nullptr;
    EngineProtocolScheduler* scheduler = nullptr;
};
