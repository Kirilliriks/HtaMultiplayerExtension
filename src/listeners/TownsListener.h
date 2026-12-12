// TownsListener.h
//
// The towns' gates and the trucks they let in, for TownsManager:
//  - a gate that starts to open or to close (TownGateEvent: the town let the player's truck in,
//    the leaving truck has passed it): recording (host) notes each change (TakeGateChanges)
//    unless SetGateFilter's filter keeps the gate as it is; blocking (client) keeps the gate as it
//    is in this game (a client's gates are the host's) and notes the change it did not make (its
//    truck has passed: the host closes the gate);
//  - a town about to let a truck in (TownEnteringEvent: the player honked at it and passed the
//    town's checks): blocking (client) notes it instead (the host decides); otherwise it goes on
//    unless, while filtering (a host), SetEntryFilter's filter says no (every one: a host has no player);
//    a game played alone keeps the game's own entry;
//  - this game's truck is inside a town (TownEnteredEvent: the entry cinematic ended) or leaves
//    one (TownLeavingEvent): noted while blocking;
//  - the town window's leave (TownLeaveAskedEvent): held while blocking (the host decides), but the one a
//    personal trigger's script makes (SceneListener::IsPersonalScriptRunning: the host's run of this player's
//    own trigger, e.g. Pesht's leave), which the host decided already: it goes on, its leave noted as such.

#pragma once

#include "listeners/EngineListener.h"
#include "network/packets/SceneEventPackets.h"

#include <functional>
#include <string>
#include <utility>
#include <vector>

class TownsListener : public EngineListener
{
public:
    struct GateChange
    {
        std::string townName;
        SceneTownGate::State state = SceneTownGate::State::Opening;  // Opening or Closing
    };

    struct Entry
    {
        std::string townName;
        int vehicleObjectId = -1;
        bool byPersonalScript = false;  // leaving: a personal trigger's script leaves the town
    };

    // Registers the events. False when they are not available (logged by EngineProtocol).
    bool Start();
    // detailed logs: the town window's and the in-game panel's animations as they come to front
    void SetDetailedLogs(bool on) { detailedLogs = on; }

    void SetRecording(bool newRecording) { recording = newRecording; }
    void SetBlocking(bool newBlocking) { blocking = newBlocking; }
    void SetFiltering(bool newFiltering) { filtering = newFiltering; }
    // not blocking: true lets the town take the vehicle in (town name, the vehicle's object id)
    using EntryFilter = std::function<bool(const std::string& townName, int vehicleObjectId)>;
    void SetEntryFilter(EntryFilter filter) { entryFilter = std::move(filter); }
    // The town window's leave (TownLeaveAskedEvent, quick: no exit cinematic): while blocking it is
    // held (TakeHeldLeaves).
    std::vector<bool> TakeHeldLeaves() { return std::exchange(heldLeaves, {}); }
    // blocking: the player pressed the skip key in its town's entry / exit drive (CinematicEvent
    // SkipAsked of a town cinematic, blocked: the host skips it) since the last call.
    bool TakeTownSkipAsked() { return std::exchange(townSkipAsked, false); }
    // blocking: a town's entry / exit cutscene started here (CinematicEvent Started) since the last call.
    bool TakeTownCinematicStarted() { return std::exchange(townCinematicStarted, false); }
    // blocking: the town entry / exit cutscenes that ended here since the last call (CinematicEvent Ended or Skipped):
    // each one's skipped.
    std::vector<bool> TakeTownCinematicEnds() { return std::exchange(townCinematicEnds, {}); }
    // recording: the vehicles whose ghosts ended since the last call (VehicleGhostRemovedEvent).
    std::vector<int> TakeRemovedGhosts() { return std::exchange(removedGhosts, {}); }

    // recording: true lets the gate change (town name, Opening or Closing); false keeps it as it is
    using GateFilter = std::function<bool(const std::string& townName, SceneTownGate::State state)>;
    void SetGateFilter(GateFilter filter) { gateFilter = std::move(filter); }

    // recording: the gates' changes since the last call, in their order.
    std::vector<GateChange> TakeGateChanges() { return std::exchange(gateChanges, {}); }
    // blocking: the gates' changes this game did not make since the last call, in their order.
    std::vector<GateChange> TakeBlockedGates() { return std::exchange(blockedGates, {}); }
    // blocking: the entries this game did not make since the last call, in their order.
    std::vector<Entry> TakeBlockedEntries() { return std::exchange(blockedEntries, {}); }
    // the entries the filter refused since the last call.
    std::vector<Entry> TakeRefusedEntries() { return std::exchange(refusedEntries, {}); }
    // blocking: this game's trucks inside a town (entry cinematic ended) / leaving one.
    std::vector<Entry> TakeEntered() { return std::exchange(entered, {}); }
    std::vector<Entry> TakeLeaving() { return std::exchange(leaving, {}); }

    void ForgetAll();

private:
    EventResult OnTownGate(const TownGateEvent& event);
    EventResult OnTownEntering(const TownEnteringEvent& event);
    EventResult OnTownEntered(const TownEnteredEvent& event);
    EventResult OnTownLeaving(const TownLeavingEvent& event);
    EventResult OnTownLeaveAsked(const TownLeaveAskedEvent& event);
    void OnWindowToFront(const WindowToFrontEvent& event);
    void OnVehicleGhostRemoved(const VehicleGhostRemovedEvent& event);
    EventResult OnCinematic(const CinematicEvent& event);

    bool recording = false;
    bool filtering = false;
    bool blocking = false;
    bool detailedLogs = false;
    EntryFilter entryFilter;
    GateFilter gateFilter;
    std::vector<GateChange> gateChanges;
    std::vector<GateChange> blockedGates;
    std::vector<Entry> blockedEntries;
    std::vector<Entry> refusedEntries;
    std::vector<Entry> entered;
    std::vector<Entry> leaving;
    std::vector<bool> heldLeaves;  // the held leaves' quick
    std::vector<int> removedGhosts;
    bool townSkipAsked = false;
    bool townCinematicStarted = false;  // TakeTownCinematicStarted
    std::vector<bool> townCinematicEnds;  // TakeTownCinematicEnds
};
