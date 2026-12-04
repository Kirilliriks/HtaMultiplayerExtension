// PuppetListener.h
//
// Keeps the engine's AI off the puppets (the mod's copies of another game's vehicles).
//
// A puppet must be in a team like every vehicle of the game, but only the mod drives it:
//  - VehicleDestinationEvent: the AI drives a vehicle by giving it a destination (teams do that
//    to their members every few frames: move, attack, formation). Orders to the vehicles given
//    to IgnoreOrders are dropped.
//  - TeamDecisionStepEvent: a team's AI steps its decision matrix every frame. The teams given
//    to IgnoreTeam do not think: they stay in their first state (defend / idle); their
//    bookkeeping (members, removal when empty) still runs.
//  - VehicleAiFireEvent: the AI orders a vehicle to shoot at a target from the vehicle's own
//    behaviours, which run whatever its team decides (e.g. firing back when shot at). Orders to
//    the vehicles given to IgnoreOrders are dropped (a puppet fires only as the other game's truck
//    does).
//  - VehicleHeadlightsEvent: the engine turns the headlights of every vehicle that is not the
//    player's on at night and off by day. The vehicles given to IgnoreOrders keep the lights the
//    mod gives them (the other vehicle's).
//  - VehicleHornEvent: the same for the horn (the player's controls, a script's vehicle:SetHorn).
//  - RadioFirstSeeEvent: when a vehicle on the player's side first sees another one, the game makes
//    the player's character speak of a hostile one, and the seen one's side speak in any case
//    ([radio] first-see). A puppet (a vehicle given to IgnoreOrders, or its team) is on the player's
//    side, but its sightings are another player's: they make this player say nothing. Another
//    player's truck (AddPlayerTruck) is on the player's own side too, so the game has this player's
//    character greet it as its own side: a sighting of it makes no phrase either.
//  - VehicleCustomControlEvent: a script turning the custom control of a vehicle given to
//    IgnoreOrders off is blocked. Without it the vehicle's gunners aim and fire by themselves; the
//    level's cutscenes turn it off on GetPlayerVehicle(), which on a host is the story teller's
//    puppet while a client tells the story.

#pragma once

#include "listeners/EngineListener.h"

#include <atomic>
#include <map>
#include <mutex>
#include <set>

class PuppetListener : public EngineListener
{
public:
    // Registers the events. False when one of them is not available (logged).
    bool Start();

    // The AI's driving orders to this vehicle (object id) are dropped / taken again.
    static void IgnoreOrders(int vehicleObjectId);
    static void AcceptOrders(int vehicleObjectId);

    // The team (object id) stops / may start thinking again. Counted: a team several puppets
    // share thinks again only when each of them gave it back.
    static void IgnoreTeam(int teamObjectId);
    static void AcceptTeam(int teamObjectId);

    // Another player's truck in this game (object id): a puppet, then its wreck, until the level is
    // loaded (AcceptAll). Its being seen makes no phrase.
    static void AddPlayerTruck(int vehicleObjectId);

    // This game's player is inside a town (its truck at the entry's end, the town's windows up): nothing
    // first seen makes a phrase, the player's character's among them. A game played alone stands still
    // there; in co-op the world goes on around the truck.
    static void SetRadioSilent(bool silent) { radioSilent.store(silent, std::memory_order_relaxed); }

    // A level is being loaded: the game deletes its objects.
    static void AcceptAll();

    // Counted since the last call, for the status line.
    static unsigned TakeIgnoredOrderCount() { return ignoredOrderCount.exchange(0); }
    static unsigned TakeSkippedStepCount() { return skippedStepCount.exchange(0); }
    static unsigned TakeIgnoredFireCount() { return ignoredFireCount.exchange(0); }

private:
    EventResult OnVehicleDestination(const VehicleDestinationEvent& event);
    EventResult OnTeamDecisionStep(const TeamDecisionStepEvent& event);
    EventResult OnVehicleAiFire(const VehicleAiFireEvent& event);
    EventResult OnVehicleHeadlights(const VehicleHeadlightsEvent& event);
    EventResult OnVehicleHorn(const VehicleHornEvent& event);
    EventResult OnVehicleCustomControl(const VehicleCustomControlEvent& event);
    EventResult OnRadioFirstSee(const RadioFirstSeeEvent& event);

    // The engine may run AI on another thread. Most calls find nothing ignored: one atomic load.
    static inline std::mutex mutex;
    static inline std::set<int> ignoredVehicles;    // object ids
    static inline std::map<int, int> ignoredTeams;  // team object id -> how many puppets ignore it
    static inline std::atomic<bool> anyIgnored = false;
    static inline std::atomic<bool> radioSilent = false;  // SetRadioSilent
    static inline std::set<int> playerTrucks;       // object ids (AddPlayerTruck)
    static inline std::atomic<unsigned> ignoredOrderCount = 0;
    static inline std::atomic<unsigned> skippedStepCount = 0;
    static inline std::atomic<unsigned> ignoredFireCount = 0;
};
