// TownsListener.cpp

#include "listeners/TownsListener.h"

#include "listeners/SceneListener.h"
#include "logging/Log.h"

#include "objects/EngineObject.h"
#include "objects/EngineWindow.h"

#include <cstdint>

bool TownsListener::Start()
{
    const bool gate = RegisterListener<&TownsListener::OnTownGate>();
    const bool entering = RegisterListener<&TownsListener::OnTownEntering>();
    const bool entered = RegisterListener<&TownsListener::OnTownEntered>();
    const bool leaving = RegisterListener<&TownsListener::OnTownLeaving>();
    const bool leaveAsked = RegisterListener<&TownsListener::OnTownLeaveAsked>();
    if (!RegisterListener<&TownsListener::OnWindowToFront>())
    {
        Log::Write("towns: the town window's slide stays off after a leave (the window event is not available)");
    }
    if (!RegisterListener<&TownsListener::OnCinematic>())
    {
        Log::Write("towns: a client's skip key skips its own town drive (the cinematic event is not available)");
    }
    if (!RegisterListener<&TownsListener::OnVehicleGhostRemoved>())
    {
        Log::Write("towns: a ghost's end is not heard: a truck stays a ghost until it is moved to a free place");
    }
    return gate && entering && entered && leaving && leaveAsked;
}

void TownsListener::ForgetAll()
{
    gateChanges.clear();
    blockedGates.clear();
    blockedEntries.clear();
    refusedEntries.clear();
    entered.clear();
    leaving.clear();
    heldLeaves.clear();
    removedGhosts.clear();
    townSkipAsked = false;
    townCinematicStarted = false;
    townCinematicEnds.clear();
}

// A client's town drive is the host's (its truck follows the host's copy): its skip too.
EventResult TownsListener::OnCinematic(const CinematicEvent& event)
{
    if (!blocking || event.townCinematic == 0)
    {
        return EventResult::Continue;
    }
    if (event.stage == EngineProtocolCinematicStage_Started)
    {
        townCinematicStarted = true;
        return EventResult::Continue;
    }
    if (event.stage == EngineProtocolCinematicStage_Ended || event.stage == EngineProtocolCinematicStage_Skipped)
    {
        townCinematicEnds.push_back(event.stage == EngineProtocolCinematicStage_Skipped);
        return EventResult::Continue;
    }
    if (event.stage != EngineProtocolCinematicStage_SkipAsked)
    {
        return EventResult::Continue;
    }
    townSkipAsked = true;
    return EventResult::Block;
}

void TownsListener::OnVehicleGhostRemoved(const VehicleGhostRemovedEvent& event)
{
    if (recording)
    {
        removedGhosts.push_back(event.objectId);
    }
}

namespace
{
    std::string TownName(void* town)
    {
        return std::string(EngineObject::At(reinterpret_cast<std::uintptr_t>(town))->GetName());
    }
}

EventResult TownsListener::OnTownGate(const TownGateEvent& event)
{
    if (!recording && !blocking)
    {
        return EventResult::Continue;
    }
    GateChange change{TownName(event.town), static_cast<SceneTownGate::State>(event.state)};
    if (change.townName.empty())
    {
        return EventResult::Continue;
    }
    if (blocking)
    {
        blockedGates.push_back(std::move(change));
        return EventResult::Block;
    }
    if (gateFilter && !gateFilter(change.townName, change.state))
    {
        return EventResult::Block;
    }
    gateChanges.push_back(std::move(change));
    return EventResult::Continue;
}

EventResult TownsListener::OnTownEntering(const TownEnteringEvent& event)
{
    Entry entry{TownName(event.town), event.vehicleObjectId};
    if (blocking)
    {
        blockedEntries.push_back(std::move(entry));
        return EventResult::Block;
    }
    if (filtering && entryFilter && !entryFilter(entry.townName, entry.vehicleObjectId))
    {
        refusedEntries.push_back(std::move(entry));
        return EventResult::Block;
    }
    return EventResult::Continue;
}

EventResult TownsListener::OnTownEntered(const TownEnteredEvent& event)
{
    if (blocking)
    {
        entered.push_back({TownName(event.town), event.vehicleObjectId});
    }
    return EventResult::Continue;
}

EventResult TownsListener::OnTownLeaving(const TownLeavingEvent& event)
{
    if (blocking)
    {
        leaving.push_back({TownName(event.town), event.vehicleObjectId, SceneListener::IsPersonalScriptRunning()});
    }
    return EventResult::Continue;
}

EventResult TownsListener::OnTownLeaveAsked(const TownLeaveAskedEvent& event)
{
    const bool quick = event.quick != 0;
    if (blocking && !SceneListener::IsPersonalScriptRunning())
    {
        heldLeaves.push_back(quick);
        // The leave button hides the panel all the same. A layout may slide the town's window out with it (the
        // 16:9 interface's does, across the screen); its page swaps keep the slide (OnWindowToFront).
        if (EngineWindow* const townWindow = EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(EngineWindows::TownName)))
        {
            townWindow->SetHideAnimationSkipped(true);
        }
        return EventResult::Block;
    }
    return EventResult::Continue;
}

void TownsListener::OnWindowToFront(const WindowToFrontEvent& event)
{
    auto* const window = static_cast<EngineWindow*>(event.window);
    // the town window's and the in-game panel's animations as they come to front (the 16:9 interface's town
    // window slides in on a client), alone and in co-op
    for (const char* const name : {EngineWindows::TownName, EngineWindows::MotherPanelName})
    {
        if (detailedLogs && window != nullptr && window == EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(name)))
        {
            Log::Write("diagnostic: window '{}' to front (in {}): {}", name,
                       event.parent != nullptr ? "a parent" : "no parent", window->DescribeAnimations());
        }
    }
    if (window != nullptr && window == EngineUserInterface::GetWindow(EngineUserInterface::GetWindowId(EngineWindows::TownName)))
    {
        window->SetHideAnimationSkipped(false);
    }
}
