// SceneListener.cpp

#include "listeners/SceneListener.h"

#include "listeners/PausedScripts.h"
#include "listeners/PersonalScriptRuns.h"
#include "multiplayer/objects/WrappedTrigger.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <iterator>
#include <optional>
#include <utility>

bool SceneListener::Start()
{
    const bool starting = RegisterListener<&SceneListener::OnTriggerScript>();
    const bool finished = RegisterListener<&SceneListener::OnTriggerScriptFinished>();
    if (!RegisterListener<&SceneListener::OnMessageBox>())
    {
        Log::Write("scene: the scripts' message boxes show in every game (each answers its own)");
    }
    if (!RegisterListener<&SceneListener::OnTriggerActivation>())
    {
        Log::Write("scene: the triggers' activations are not available: a personal run changes the level's triggers");
    }
    if (!RegisterListener<&SceneListener::OnScriptCinematic>())
    {
        Log::Write("scene: the scripts' cinematic calls are not available: the host plays its players' personal cutscenes");
    }
    return starting && finished;
}

void SceneListener::SetRecording(bool newRecording)
{
    const std::lock_guard lock(mutex);
    recording = newRecording;
}

void SceneListener::SetBlocking(bool newBlocking)
{
    const std::lock_guard lock(mutex);
    blocking = newBlocking;
}

void SceneListener::SetStoryVehicle(int objectId)
{
    const std::lock_guard lock(mutex);
    storyVehicleId = objectId;
}

void SceneListener::SetMovedTruckHandler(MovedTruckHandler handler)
{
    movedTruckHandler = std::move(handler);
}

void SceneListener::NoteTruckPlaced(int truckId)
{
    const EnginePhysicObject* const truck = EnginePhysicObject::Find(truckId);
    for (RunningScript& running : runningScripts)
    {
        if (running.playerTruckId == truckId && running.playerTruckPlace && truck != nullptr)
        {
            running.playerTruckPlace = truck->GetPosition();
        }
    }
}

void SceneListener::SetSharedCutsceneCallHandler(SharedCutsceneCallHandler handler)
{
    sharedCutsceneCallHandler = std::move(handler);
}

namespace
{
    // the call's camera item or line into calls; false for another call (its update, its game mode, its start)
    bool AddCutsceneCall(CutsceneCalls& calls, const ScriptCinematicEvent& event)
    {
        switch (event.kind)
        {
        case EngineProtocolScriptCinematicKind_Item:
            calls.items.push_back({event.time, event.fadeInTime, event.fadeOutTime, event.waitWhenStop != 0});
            return true;
        case EngineProtocolScriptCinematicKind_Line:
            calls.lines.push_back({event.lineId, event.time});
            return true;
        default:
            return false;
        }
    }
}

void SceneListener::SetMessageBoxAsker(MessageBoxAsker asker)
{
    const std::lock_guard lock(mutex);
    messageBoxAsker = std::move(asker);
}

void SceneListener::AnswerNextRun(int triggerObjectId, std::vector<std::int8_t> answers)
{
    const std::lock_guard lock(mutex);
    answeredRuns.insert_or_assign(triggerObjectId, std::move(answers));
}

void SceneListener::SetDeferring(bool newDeferring)
{
    const std::lock_guard lock(mutex);
    deferring = newDeferring;
}

std::vector<int> SceneListener::GetDeferred()
{
    const std::lock_guard lock(mutex);
    return deferredTriggers;
}

std::vector<int> SceneListener::TakeDeferred()
{
    const std::lock_guard lock(mutex);
    return std::exchange(deferredTriggers, {});
}

bool SceneListener::IsBlocking()
{
    return blocking;
}

bool SceneListener::Run(int triggerObjectId, std::vector<std::string> allowedVehicles,
                        std::vector<std::int8_t> messageBoxAnswers, bool personal)
{
    EngineTrigger* const trigger = EngineTrigger::Find(triggerObjectId);
    if (trigger == nullptr)
    {
        return false;
    }
    {
        const std::lock_guard lock(mutex);
        RequestedRun& run = requestedRuns[triggerObjectId];
        run.allowedVehicles.insert(run.allowedVehicles.end(), allowedVehicles.begin(), allowedVehicles.end());
        run.messageBoxAnswers.insert(run.messageBoxAnswers.end(), messageBoxAnswers.begin(), messageBoxAnswers.end());
        run.personal = run.personal || personal;
    }
    trigger->Fire();
    return true;
}

bool SceneListener::IsPersonalScriptRunning()
{
    return !runningScripts.empty() && runningScripts.back().personal;
}

SceneListener::Events SceneListener::TakeEvents()
{
    const std::lock_guard lock(mutex);
    Events taken;
    std::swap(taken, events);
    return taken;
}

void SceneListener::Forget()
{
    {
        const std::lock_guard lock(mutex);
        requestedRuns.clear();
        answeredRuns.clear();
        deferredTriggers.clear();
        events = Events();
        blocking = false;
        storyVehicleId = -1;  // (object ids start again with every level)
    }
    PersonalScriptRuns::Forget();
    PausedScripts::Forget();
}

void SceneListener::BeginRun(RunningScript running, std::string_view triggerName)
{
    if (running.personalPlayer >= 0)
    {
        PersonalScriptRuns::Begin(running, triggerName);
    }
    running.playerTruckId = EngineGame::GetPlayerVehicleStandIn();
    const EnginePhysicObject* const truck = EnginePhysicObject::Find(running.playerTruckId);
    running.playerTruckPlace = truck != nullptr ? truck->GetPosition() : std::nullopt;
    runningScripts.push_back(std::move(running));
}

bool SceneListener::CheckMovedTruck(const RunningScript& running)
{
    const EnginePhysicObject* const truck = running.playerTruckPlace ? EnginePhysicObject::Find(running.playerTruckId) : nullptr;
    const std::optional<Vector3> place = truck != nullptr ? truck->GetPosition() : std::nullopt;
    const bool moved = place && (*place - *running.playerTruckPlace).Length() > MovedTruckDistance;
    if (moved && movedTruckHandler)
    {
        movedTruckHandler(running.playerTruckId, running.personalPlayer >= 0, *running.playerTruckPlace);
    }
    return moved;
}

// A fired trigger is about to run its script.
EventResult SceneListener::OnTriggerScript(const TriggerScriptEvent& event)
{
    if (event.resumedScript != 0)
    {
        // host: its paused run goes on (PausedScripts::Resume), in a vehicle scope of its own again
        std::optional<RunningScript> resumed = PausedScripts::TakeResumed(event.resumedScript);
        if (resumed)
        {
            resumed->scope = std::make_unique<WorldVehiclesListener::ScriptScope>(std::vector<std::string>());
            resumed->pauseKey = 0;
            BeginRun(std::move(*resumed), event.triggerName);
        }
        return EventResult::Continue;  // (not taken: another listener's)
    }
    if (PausedScripts::HasSharedRun(event.triggerObjectId))
    {
        return EventResult::Block;  // host: a shared run of it waits at its box (fired again meanwhile)
    }
    const bool personalTrigger = WrappedTrigger(event.triggerObjectId).IsPersonal();
    std::optional<RequestedRun> requested;
    std::optional<PersonalScriptRuns::Request> personalRun = PersonalScriptRuns::Take(event.triggerObjectId);
    std::vector<std::int8_t> answers;
    bool report = false;
    int storyVehicle = -1;
    {
        const std::lock_guard lock(mutex);
        if (const auto run = requestedRuns.find(event.triggerObjectId); run != requestedRuns.end())
        {
            requested = std::move(run->second);
            requestedRuns.erase(run);
        }
        if (!requested && !personalRun && personalTrigger && (IsBlocking() || recording))
        {
            if (recording && event.eventObjectId >= 0)
            {
                // the host's own: its object may be a player's truck (its location's event)
                events.personalObserved.push_back({event.triggerName, event.eventObjectId, event.eventId});
            }
            else
            {
                events.personalFired[event.triggerName] = event.eventId;  // this game's own fire: one player's
            }
            return EventResult::Block;
        }
        if (!requested && IsBlocking())
        {
            ++events.blocked[event.triggerName];
            return EventResult::Block;
        }
        if (!requested && !personalRun && deferring)
        {
            if (std::ranges::find(deferredTriggers, event.triggerObjectId) == deferredTriggers.end())
            {
                deferredTriggers.push_back(event.triggerObjectId);
                Log::Write("scene: '{}' fired in the lobby: its script waits until the players are in", event.triggerName);
            }
            return EventResult::Block;
        }
        report = requested || recording;
        if (personalRun)
        {
            answers = std::move(personalRun->messageBoxAnswers);
        }
        if (auto answered = answeredRuns.extract(event.triggerObjectId))
        {
            answers = std::move(answered.mapped());  // the answers its run takes first, as a personal run's
        }
        storyVehicle = storyVehicleId;
    }
    if (!report)
    {
        return EventResult::Continue;
    }
    RunningScript running;
    running.trigger = event.trigger;
    running.triggerObjectId = event.triggerObjectId;
    running.eventObjectId = event.eventObjectId;
    running.requested = requested.has_value();
    running.scope = std::make_unique<WorldVehiclesListener::ScriptScope>(requested ? std::move(requested->allowedVehicles)
                                                                                   : std::vector<std::string>());
    running.answers = requested ? std::move(requested->messageBoxAnswers) : std::move(answers);
    running.personal = personalRun.has_value() || (requested && requested->personal);
    if (personalRun)
    {
        running.personalPlayer = personalRun->playerId;
        running.stateBefore = personalRun->stateBefore;
    }
    else if (requested && !requested->personal && storyVehicle >= 0)
    {
        // the host's script moves the story teller's truck (its cutscene, its path): here its copy. A personal
        // trigger's run is this player's own: on its own truck.
        running.mainPlayer = std::make_unique<MainPlayerBorrower>(storyVehicle);
        if (!running.mainPlayer->IsBorrowed())
        {
            running.mainPlayer.reset();
            Log::Write("scene: '{}' runs on the own truck (the story teller's copy {} cannot be the player's)",
                       event.triggerName, storyVehicle);
        }
    }
    BeginRun(std::move(running), event.triggerName);
    return EventResult::Continue;
}

// host: a run paused at its box: what it did so far kept for its report (its vehicle scope closed: the scopes
// nest), its player's truck, money and variables given back meanwhile.
void SceneListener::ParkRun(RunningScript running, const TriggerScriptFinishedEvent& event, bool movedPlayerTruck)
{
    running.movedBeforePause = running.movedBeforePause || movedPlayerTruck;
    std::ranges::move(running.scope->TakeCreated(), std::back_inserter(running.createdBeforePause));
    std::ranges::move(running.scope->TakeReused(), std::back_inserter(running.reusedBeforePause));
    running.scope.reset();
    const int pauseKey = running.pauseKey;
    PausedScripts::Park(pauseKey, event.pausedScript, std::move(running));
    Log::Write("scene: '{}' paused at its message box (script {})", event.triggerName, event.pausedScript);
}

void SceneListener::OnTriggerScriptFinished(const TriggerScriptFinishedEvent& event)
{
    if (runningScripts.empty() || runningScripts.back().trigger != event.trigger)
    {
        return;  // not reported (or blocked by this listener)
    }
    RunningScript running = std::move(runningScripts.back());
    runningScripts.pop_back();
    const bool paused = event.pausedScript != 0 && running.pauseKey != 0;
    const bool movedPlayerTruck = CheckMovedTruck(running);
    const std::int32_t personalMoney = running.personalPlayer >= 0 ? PersonalScriptRuns::End(running, paused) : -1;
    running.mainPlayer.reset();  // the game's player truck as before the run
    if (paused)
    {
        ParkRun(std::move(running), event, movedPlayerTruck);
        return;
    }
    if (running.ended)
    {
        if (EngineTrigger* const trigger = EngineTrigger::Find(event.triggerObjectId))
        {
            trigger->SetHasScript(true);
            if (!running.stateBefore && trigger->GetState() == EngineTrigger::State::Deactivated)
            {
                trigger->SetState(EngineTrigger::State::Waiting);
            }
        }
        running.scope.reset();
        return;
    }
    if (event.blocked != 0 || (event.ran == 0 && !running.requested && running.personalPlayer < 0))
    {
        return;  // another extension blocked it, or not updated yet: it runs on a later update
    }
    ScriptRun run;
    run.triggerName = event.triggerName;
    run.startedCutscene = running.startedCutscene;
    run.cutscene = std::move(running.cutscene);
    run.movedPlayerTruck = movedPlayerTruck || running.movedBeforePause;
    run.personalActivations = std::move(running.activations);
    run.triggerObjectId = event.triggerObjectId;
    run.requested = running.requested;
    run.ran = event.ran != 0;
    run.createdVehicles = std::move(running.createdBeforePause);
    std::ranges::move(running.scope->TakeCreated(), std::back_inserter(run.createdVehicles));
    run.reusedVehicles = std::move(running.reusedBeforePause);
    std::ranges::move(running.scope->TakeReused(), std::back_inserter(run.reusedVehicles));
    if (!running.requested)
    {
        run.messageBoxAnswers = std::move(running.answers);
        run.personalPlayer = running.personalPlayer;
        run.personalMoney = personalMoney;
    }
    running.scope.reset();
    const std::lock_guard lock(mutex);
    events.runs.push_back(std::move(run));
}

// host: a personal trigger activated or deactivated by a personal run is that player's own: the level's trigger
// stays as it is (also the running one's own trigger:Deactivate), the change goes with the run (an ended run's is
// dropped: it runs again). By a script that is no personal run (a story script, a level's start runs none) it is the
// level's, reported so that every player's is the level's again. A client's game changes its own triggers.
EventResult SceneListener::OnTriggerActivation(const TriggerActivationEvent& event)
{
    if (runningScripts.empty() || !WrappedTrigger(event.triggerObjectId).IsPersonal())
    {
        return EventResult::Continue;
    }
    RunningScript& running = runningScripts.back();
    if (running.personalPlayer >= 0)
    {
        running.activations.push_back({event.triggerName, event.active != 0});
        return EventResult::Block;
    }
    const std::lock_guard lock(mutex);
    if (recording)
    {
        events.levelActivations.emplace_back(event.triggerName);
    }
    return EventResult::Continue;
}

// host: a personal run's cutscene is its player's, played in its game alone: the host plays none of it - its one
// camera would mix the players' cutscenes, and its game mode would put the world of every player in the cinematic's
// update. The calls are kept with the run (ServerPersonalTriggers times the cutscene's longest by them); the script
// goes on as if they were done.
EventResult SceneListener::OnScriptCinematic(const ScriptCinematicEvent& event)
{
    if (runningScripts.empty() || runningScripts.back().personalPlayer < 0)
    {
        if (CutsceneCalls call; sharedCutsceneCallHandler && AddCutsceneCall(call, event))
        {
            sharedCutsceneCallHandler(call);
        }
        return EventResult::Continue;
    }
    RunningScript& running = runningScripts.back();
    // its update and game mode: the cinematic's in the player's game
    const bool camera = AddCutsceneCall(running.cutscene, event) && event.kind == EngineProtocolScriptCinematicKind_Item;
    if (camera || event.kind == EngineProtocolScriptCinematicKind_Start)
    {
        running.startedCutscene = true;
    }
    return EventResult::Block;
}

// A message box a reported script shows: a script the host ran shows none here, it gets the host's
// answer. The host is no player: nobody reads a box there, so it opens none either (one opened and
// closed unread left a stale window in its end-modal message) - the asker gets the answer (the
// story teller's player answers the box in its own game), else the script goes on with No (what
// declines an offer; an OK box's script reads no answer); reported with the run. The tutorial's offer
// of help windows (EngineMessages::HelpOffer) sets a player's own profile: the host answers No without
// asking, and each player's game shows it as it runs the script and goes on with its player's answer.
EventResult SceneListener::OnMessageBox(MessageBoxEvent& event)
{
    if (runningScripts.empty())
    {
        return EventResult::Continue;  // not a trigger's script (or a client's own, which does not run)
    }
    RunningScript& running = runningScripts.back();
    const bool before = event.stage == EngineProtocolWorkshopServiceStage_Before;
    if (running.requested)
    {
        if (!before)
        {
            return EventResult::Continue;
        }
        const bool given = running.nextAnswer < running.answers.size();
        if (event.messageId == EngineMessages::HelpOffer)
        {
            // the tutorial's offer sets this player's own profile: the player answers it here
            running.nextAnswer += given ? 1 : 0;
            Log::Write("scene: message box {} shown here: this player answers it", event.messageId);
            return EventResult::Continue;
        }
        event.result = given ? running.answers[running.nextAnswer++] : NoAnswer;
        Log::Write("scene: message box {} answered {} as on the host{}", event.messageId, event.result,
                   given ? "" : " (the host's script showed fewer)");
        return EventResult::Block;
    }
    if (!before)
    {
        return EventResult::Continue;
    }
    if (running.nextAnswer < running.answers.size())
    {
        // a box the players answered for an earlier run of it (PersonalScriptRuns::RunFor, AnswerNextRun)
        event.result = running.answers[running.nextAnswer++];
        Log::Write("scene: message box {} answered {}: the players' answer", event.messageId, event.result);
        return EventResult::Block;
    }
    MessageBoxAsker asker;
    if (event.messageId != EngineMessages::HelpOffer)  // each player's game answers that one itself
    {
        const std::lock_guard lock(mutex);
        asker = messageBoxAsker;
    }
    const int pauseKey = event.pausable != 0 ? PausedScripts::GetNextKey() : 0;
    std::int8_t answer =
        asker ? asker({event.messageId, event.pause != 0, running.triggerObjectId, running.eventObjectId,
                       running.personalPlayer, running.answers, pauseKey})
              : NoAnswer;
    event.result = answer;
    if (answer == EndScriptAnswer)
    {
        running.ended = true;
        return EventResult::Block;
    }
    if (answer == PauseScriptAnswer && pauseKey != 0)
    {
        // the script pauses here (TriggerScriptFinishedEvent pausedScript parks its run), the answer comes to Resume
        PausedScripts::ClaimKey();
        running.pauseKey = pauseKey;
        event.result = EngineProtocolMessageBoxResult_Pause;
        return EventResult::Block;
    }
    if (answer == PauseScriptAnswer)
    {
        answer = NoAnswer;  // an asker's mistake: this box cannot pause
        event.result = answer;
    }
    running.answers.push_back(answer);
    ++running.nextAnswer;
    Log::Write("scene: message box {} not shown here (the host is no player): answered {}", event.messageId, answer);
    return EventResult::Block;
}
