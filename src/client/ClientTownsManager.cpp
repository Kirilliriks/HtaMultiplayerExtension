// ClientTownsManager.cpp

#include "client/ClientTownsManager.h"

#include "logging/Log.h"
#include "listeners/PuppetListener.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <optional>
#include <utility>

void ClientTownsManager::ForgetAll()
{
    heldLeave.reset();
    quickLeave = false;
    requested.clear();
    entering.clear();
    driveTown.clear();
    skipEndingUntil = 0.0;
    leaving.clear();
    currentTown.clear();
    TownsManager::ForgetAll();
}

void ClientTownsManager::UpdateRole([[maybe_unused]] double now)
{
    listener.SetRecording(false);
    listener.SetBlocking(session.IsConnected());
    listener.SetFiltering(false);
    UpdateClient();
}

void ClientTownsManager::ApplyTownPlayers(const std::vector<SceneTownWait>& players)
{
    const std::map<PlayerId, std::string> before = std::exchange(townPlayers, {});
    for (const SceneTownWait& player : players)
    {
        townPlayers[player.playerId] = player.townName;
    }
    for (const auto& [playerId, town] : before)
    {
        const auto now = townPlayers.find(playerId);
        if (!town.empty() && (now == townPlayers.end() || now->second != town) && townLeftHandler)
        {
            townLeftHandler(playerId, town);
        }
    }
    if (townPlayersHandler)
    {
        townPlayersHandler();
    }
}

// The game's own entry, its cutscene skipped: the entry saves the camera's mode for the leave to bring
// back and moves the camera to the town, which also takes the truck's engine out of hearing, so a truck
// only put at the entry's end with the town's window open leaves with its camera lost.
void ClientTownsManager::EnterAtSpawn(const std::string& townName)
{
    Enter(townName, true);
    if (entering.contains(townName))
    {
        constexpr double SkipWaitSeconds = 5.0;  // a town without an entry path has no cutscene to skip
        skippedEntry = townName;
        skippedEntryUntil = clock + SkipWaitSeconds;
    }
}

void ClientTownsManager::CancelOwnWait()
{
    if (!ownWait)
    {
        return;
    }
    if (clientSession.RequestTown({ownWait->townName, NetworkProtocol::TownAction::CancelWait}))
    {
        Log::Write("towns: this truck leaves the line at the gate of '{}'; asking the host", ownWait->townName);
    }
}

void ClientTownsManager::ApplyGhosts(const std::vector<std::uint8_t>& ghostPlayerIds)
{
    if (ghostsHandler)
    {
        ghostsHandler(std::vector<PlayerId>(ghostPlayerIds.begin(), ghostPlayerIds.end()));
    }
}

void ClientTownsManager::ApplyHiddenTrucks(const std::vector<std::uint8_t>& hiddenPlayerIds)
{
    localHidden.assign(hiddenPlayerIds.begin(), hiddenPlayerIds.end());
    if (hiddenTrucksHandler)
    {
        hiddenTrucksHandler(localHidden);
    }
}

void ClientTownsManager::ShowOwnTruckNow(PlayerId self)
{
    if (std::erase(localHidden, self) == 0)
    {
        return;
    }
    if (hiddenTrucksHandler)
    {
        hiddenTrucksHandler(localHidden);
    }
    Log::Write("towns: this truck shown again before it leaves the town");
}

void ClientTownsManager::UpdateClient()
{
    const bool townCinematicStarted = listener.TakeTownCinematicStarted();
    if (!skippedEntry.empty())
    {
        if (clock > skippedEntryUntil || !entering.contains(skippedEntry))
        {
            skippedEntry.clear();
        }
        else if (townCinematicStarted)
        {
            Log::Write("towns: this truck starts inside '{}': its entry's cutscene {}", skippedEntry,
                       EngineGame::SkipCinematic(true) ? "skipped" : "not skipped");
            skippedEntry.clear();
        }
    }
    for (const TownsListener::Entry& entry : listener.TakeBlockedEntries())
    {
        if (requested.contains(entry.townName) || entering.contains(entry.townName))
        {
            continue;  // honked again: the host has been asked
        }
        if (!clientSession.RequestTown({entry.townName, NetworkProtocol::TownAction::Enter}))
        {
            Log::Write("towns: '{}' would let this truck in; the host could not be asked", entry.townName);
            continue;
        }
        requested[entry.townName] = entry.vehicleObjectId;
        Log::Write("towns: '{}' would let this truck in; asking the host", entry.townName);
    }
    for (const bool quick : listener.TakeHeldLeaves())
    {
        if (heldLeave)
        {
            continue;  // asked already
        }
        if (currentTown.empty())
        {
            ShowOwnTruckNow(session.GetLocalPlayerId());
            // a town the host did not let it into: no turn to wait for
            const bool left = EngineTown::LeaveFromWindow(quick);
            quickLeave = quick && left;
            continue;
        }
        if (!clientSession.RequestTown({currentTown, NetworkProtocol::TownAction::AskLeave}))
        {
            Log::Write("towns: leaving '{}': the host could not be asked", currentTown);
            ShowTownWindowAgain(currentTown);
            continue;
        }
        heldLeave = quick;
        Log::Write("towns: leaving '{}'; asking the host for the gate", currentTown);
    }
    for (const TownAnswer& answer : clientSession.TakeTownAnswers())
    {
        if (answer.queued)
        {
            // the request stays (honks and leaves ask no more meanwhile): its turn comes as TownTurn
            Log::Write("towns: this truck waits in line at the gate of '{}' to {}", answer.request.townName,
                       answer.request.action == NetworkProtocol::TownAction::AskLeave ? "leave" : "enter");
        }
        else if (answer.request.action == NetworkProtocol::TownAction::Enter)
        {
            Enter(answer.request.townName, answer.allowed);
        }
        else if (answer.request.action == NetworkProtocol::TownAction::AskLeave)
        {
            const bool quick = heldLeave.value_or(false);
            heldLeave.reset();
            if (!answer.allowed)
            {
                Log::Write("towns: the host does not let this truck leave '{}' now", answer.request.townName);
                ShowTownWindowAgain(answer.request.townName);
            }
            else
            {
                LeaveAtTurn(answer.request.townName, quick);
            }
        }
    }
    if (listener.TakeTownSkipAsked())
    {
        const std::string townName = !entering.empty()  ? *entering.begin()
                                     : !leaving.empty() ? *leaving.begin()
                                                        : std::string();
        if (!townName.empty() && clientSession.RequestTown({townName, NetworkProtocol::TownAction::SkipPassage}))
        {
            Log::Write("towns: the skip key in this truck's drive through the gate of '{}': asking the host", townName);
        }
    }
    // the end of this truck's drive cutscene: a script of the host's may wait for it (GE_END_CINEMATIC of the player,
    // which this game's blocked triggers heard), while the host's game plays no such cutscene of its own
    for (const bool skipped : listener.TakeTownCinematicEnds())
    {
        skipEndingUntil = 0.0;
        if (!driveTown.empty() &&
            clientSession.RequestTown({driveTown, skipped ? NetworkProtocol::TownAction::DriveCutsceneSkipped
                                                          : NetworkProtocol::TownAction::DriveCutsceneEnded}))
        {
            Log::Write("towns: the cutscene of this truck's drive through the gate of '{}' {} here: told the host",
                       driveTown, skipped ? "skipped" : "ended");
        }
    }
    for (const TownsListener::Entry& entry : listener.TakeEntered())
    {
        if (entering.erase(entry.townName) > 0)
        {
            clientSession.RequestTown({entry.townName, NetworkProtocol::TownAction::Inside});
            Log::Write("towns: this truck is inside '{}'; the host closes the gate behind it", entry.townName);
        }
    }
    for (const TownsListener::Entry& entry : listener.TakeLeaving())
    {
        if (entry.byPersonalScript)
        {
            if (currentTown == entry.townName)
            {
                currentTown.clear();
            }
            clientSession.RequestTown({entry.townName, NetworkProtocol::TownAction::LeftByScript});
            Log::Write("towns: a personal script takes this truck out of '{}'", entry.townName);
            continue;
        }
        if (std::exchange(quickLeave, false))
        {
            // the game put the truck at the exit path's end: no drive, no gate closing behind it to tell its passage
            if (currentTown == entry.townName)
            {
                currentTown.clear();
            }
            clientSession.RequestTown({entry.townName, NetworkProtocol::TownAction::LeaveQuick});
            Log::Write("towns: this truck left '{}' at once (a quick leave)", entry.townName);
            continue;
        }
        // the truck drives out straight away: the gate must not block it (the town expects it
        // open, as the entry left it); the host opens its own. A town without a gate never
        // closes one behind it, so nothing is waited for there.
        EngineTown* const town = EngineTown::FindByName(entry.townName);
        if (town != nullptr && town->HasGate())
        {
            town->SetGateState(EngineTown::GateState::Open);
            leaving.insert(entry.townName);
        }
        if (currentTown == entry.townName)
        {
            currentTown.clear();
        }
        driveTown = entry.townName;
        clientSession.RequestTown({entry.townName, NetworkProtocol::TownAction::Leave});
        Log::Write("towns: this truck leaves '{}'; its gate opens", entry.townName);
    }
    for (const TownsListener::GateChange& change : listener.TakeBlockedGates())
    {
        ++blockedCount;
        if (change.state == SceneTownGate::State::Closing && leaving.erase(change.townName) > 0)
        {
            // the town closes its gate behind the leaving truck: the host's gate
            clientSession.RequestTown({change.townName, NetworkProtocol::TownAction::Passed});
            Log::Write("towns: this truck has passed the gate of '{}' on its way out", change.townName);
        }
    }
}

void ClientTownsManager::Enter(const std::string& townName, bool allowed)
{
    const auto request = requested.find(townName);
    const int vehicleId = request != requested.end() ? request->second : EngineGame::GetOwnPlayerVehicleId();
    if (request != requested.end())
    {
        requested.erase(request);
    }
    if (!allowed)
    {
        Log::Write("towns: the host's '{}' does not let this truck in now", townName);
        return;
    }
    EngineTown* const town = EngineTown::FindByName(townName);
    EngineVehicle* const vehicle = EngineVehicle::Find(vehicleId);
    // the gate first (the host's; OpenGate then finds it opening), then the town takes the truck;
    // a town without a gate (r1m1's TheGloohoe) only takes it
    if (town == nullptr || vehicle == nullptr ||
        (town->HasGate() && !town->SetGateState(EngineTown::GateState::Opening)) || !town->LetVehicleIn(*vehicle))
    {
        Log::Write("towns: the host lets this truck into '{}', but it cannot go in here", townName);
        clientSession.RequestTown({townName, NetworkProtocol::TownAction::Inside});  // the host's gate need not wait
        return;
    }
    entering.insert(townName);
    currentTown = townName;
    driveTown = townName;
    Log::Write("towns: the host lets this truck into '{}'", townName);
}

void ClientTownsManager::Apply(const SceneEvents::TownLeaveQuestions& sceneEvent)
{
    for (const EngineTown* const town : EngineTown::GetAll())
    {
        const std::string townName(town->GetName());
        const bool asked = std::ranges::find(sceneEvent.townNames, townName) != sceneEvent.townNames.end();
        if (townName.empty() || EngineTown::IsLeaveAsked(townName, sceneEvent.levelName) == asked)
        {
            continue;
        }
        Log::Write("towns: '{}' of '{}': its leave {} the level's scripts, as the host's", townName, sceneEvent.levelName,
                   asked ? "asks" : "no more asks");
        if (!EngineTown::SetLeaveAsked(townName, sceneEvent.levelName, asked))
        {
            Log::Write("towns: '{}': its leave's question could not be set here", townName);
        }
    }
}

void ClientTownsManager::Apply(const SceneEvents::TownGates& sceneEvent)
{
    for (const SceneTownGate& gate : sceneEvent.townGates)
    {
        EngineTown* const town = EngineTown::FindByName(gate.townName);
        if (town != nullptr && town->SetGateState(static_cast<EngineTown::GateState>(gate.state)))
        {
            ++appliedCount;
        }
        else
        {
            Log::Write("towns: the host's '{}' (gate {}) has no gate here", gate.townName, Describe(gate.state));
        }
    }
}

void ClientTownsManager::Apply(const SceneEvents::TownEject& sceneEvent)
{
    const PlayerId self = session.GetLocalPlayerId();
    const bool ejected = std::ranges::any_of(sceneEvent.townWaits, [&](const SceneTownWait& wait)
                                             { return wait.playerId == self && wait.townName == currentTown; });
    if (!ejected || heldLeave)
    {
        return;  // not this truck, not its town, or on its way out already
    }
    if (!clientSession.RequestTown({currentTown, NetworkProtocol::TownAction::AskLeave}))
    {
        Log::Write("towns: the story throws the caravan out of '{}', the host could not be asked", currentTown);
        return;
    }
    heldLeave = false;  // the exit drive, as the leave button's
    Log::Write("towns: the story throws the caravan out of '{}': asking the host for the gate", currentTown);
}

void ClientTownsManager::ApplyWaits(const SceneEvents::TownSkip& sceneEvent)
{
    const PlayerId self = session.GetLocalPlayerId();
    for (const SceneTownWait& skip : sceneEvent.townWaits)
    {
        if (skip.playerId == self)
        {
            constexpr double SkipEndWaitSeconds = 3.0;  // the skip's fade
            const bool skipped = EngineGame::SkipCinematic(true);
            if (skipped)
            {
                skipEndingUntil = clock + SkipEndWaitSeconds;
            }
            Log::Write("towns: the host skips this truck's {} of '{}' (cinematic {})", skip.leaving ? "exit" : "entry",
                       skip.townName, skipped ? "skipped" : "not playing");
        }
    }
}

void ClientTownsManager::ApplyWaits(const SceneEvents::TownQueue& sceneEvent)
{
    const PlayerId self = session.GetLocalPlayerId();
    std::optional<OwnWait> own;
    for (const SceneTownWait& wait : sceneEvent.townWaits)
    {
        if (wait.playerId == self)
        {
            own = OwnWait{wait.townName, wait.leaving};
        }
    }
    SetOwnWait(own);
}

void ClientTownsManager::ApplyWaits(const SceneEvents::TownTurn& sceneEvent)
{
    const PlayerId self = session.GetLocalPlayerId();
    for (const SceneTownWait& turn : sceneEvent.townWaits)
    {
        if (turn.playerId != self)
        {
            continue;
        }
        if (ownWait && ownWait->townName == turn.townName && ownWait->leaving == turn.leaving)
        {
            SetOwnWait(std::nullopt);
        }
        if (!turn.leaving)
        {
            Enter(turn.townName, turn.allowed);
            continue;
        }
        const bool quick = heldLeave.value_or(false);
        heldLeave.reset();
        if (!turn.allowed)
        {
            Log::Write("towns: this truck's wait to leave '{}' ended: it stays in the town", turn.townName);
            ShowTownWindowAgain(turn.townName);
        }
        else
        {
            LeaveAtTurn(turn.townName, quick);
        }
    }
}

void ClientTownsManager::LeaveAtTurn(const std::string& townName, bool quick)
{
    ShowOwnTruckNow(session.GetLocalPlayerId());
    const bool left = EngineTown::LeaveFromWindow(quick);
    quickLeave = quick && left;
    if (!left)
    {
        // the truck stays inside: so does its puppet in the host's game, which frees the gate
        Log::Write("towns: this truck's turn to leave '{}', but it cannot leave here: it stays inside", townName);
        clientSession.RequestTown({townName, NetworkProtocol::TownAction::Inside});
        ShowTownWindowAgain(townName);
    }
}

void ClientTownsManager::ReturnAfterCutscene() const
{
    if (currentTown.empty() || entering.contains(currentTown))
    {
        return;  // not inside: its own entry's end does this
    }
    EngineTown* const town = EngineTown::FindByName(currentTown);
    if (town == nullptr)
    {
        return;
    }
    // the entry's end opens the gate; this game's gate is the host's
    const bool hasGate = town->HasGate();
    const EngineTown::GateState gate = hasGate ? town->GetGateState() : EngineTown::GateState::Closed;
    const bool returned = town->ReturnPlayer();
    if (hasGate && town->GetGateState() != gate)
    {
        town->SetGateState(gate);
    }
    Log::Write("towns: after the cutscene this truck {} '{}'", returned ? "is back in" : "cannot go back to", currentTown);
}

void ClientTownsManager::ReturnCameraAfterCutscene() const
{
    if (currentTown.empty() || entering.contains(currentTown))
    {
        return;  // not inside: its own entry's end does this
    }
    EngineTown* const town = EngineTown::FindByName(currentTown);
    if (town != nullptr && town->PutCameraHere())
    {
        Log::Write("towns: after the cutscene the camera is back at '{}'", currentTown);
    }
}

void ClientTownsManager::ShowTownWindowAgain(const std::string& townName)
{
    if (const int panelId = EngineUserInterface::GetWindowId(EngineWindows::MotherPanelName);
        panelId >= 0 && EngineUserInterface::IsWindowShown(panelId))
    {
        return;  // open: its page as the player left it
    }
    EngineTown* const town = EngineTown::FindByName(townName);
    const bool opened = town != nullptr && town->ShowWindow();
    Log::Write("towns: the window of '{}' {}", townName, opened ? "opened again" : "cannot be opened again");
}
