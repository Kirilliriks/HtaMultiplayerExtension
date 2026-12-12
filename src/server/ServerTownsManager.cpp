// ServerTownsManager.cpp

#include "server/ServerTownsManager.h"

#include "logging/Log.h"
#include "multiplayer/AdminCommands.h"
#include "listeners/PuppetListener.h"
#include "lua/LuaGame.h"
#include "objects/EngineGame.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineTown.h"
#include "objects/EngineVehicle.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <optional>

void ServerTownsManager::StartRole()
{
    // it has no player, its town lets no truck in by itself (a puppet - the story teller's
    // is the game's player truck -, the level's hidden truck): a client's comes through its
    // request (TownRequest)
    listener.SetEntryFilter([](const std::string&, int) { return false; });
    // a gate the town closes by itself (its game's truck passed it): closed only when no
    // truck is on its way through it
    listener.SetGateFilter([this](const std::string& townName, SceneTownGate::State state) {
        if (state != SceneTownGate::State::Closing)
        {
            return true;
        }
        const auto town = users.find(townName);
        if (town == users.end())
        {
            return true;
        }
        if (!town->second.empty() || keeper.HasWaiting(townName))
        {
            Log::Write("towns: '{}' would close its gate; it stays open for the other trucks", townName);
            return false;
        }
        users.erase(town);
        return true;
    });
}

void ServerTownsManager::ForgetAll()
{
    users.clear();
    drives.clear();
    passagesHeld = false;
    caravanLeaves.clear();
    keeper.ForgetAll();
    hiddenTrucks.clear();
    ghosts.clear();
    scriptGhosts.clear();
    shownForScripts.clear();
    lingering.clear();
    trucksChanged = false;
    queueChanged = false;
    sentWaits.clear();
    lastStarts.clear();
    loggedGates.clear();
    townPlayersChanged = !townPlayers.empty();
    TownsManager::ForgetAll();
}

void ServerTownsManager::UpdateRole(double now)
{
    listener.SetRecording(session.IsConnected());
    listener.SetBlocking(false);
    listener.SetFiltering(session.IsStarted());
    UpdateServer(now);
}

std::vector<SceneTownGate> ServerTownsManager::CollectGates()
{
    std::vector<SceneTownGate> gates;
    for (const EngineTown* const town : EngineTown::GetAll())
    {
        if (town->HasGate() && !town->GetName().empty())
        {
            gates.push_back({std::string(town->GetName()), static_cast<SceneTownGate::State>(town->GetGateState())});
        }
    }
    return gates;
}

SceneEvents::TownLeaveQuestions ServerTownsManager::CollectLeaveQuestions(const std::string& levelName)
{
    SceneEvents::TownLeaveQuestions questions;
    questions.levelName = levelName;
    for (const EngineTown* const town : EngineTown::GetAll())
    {
        const std::string townName(town->GetName());
        if (!townName.empty() && EngineTown::IsLeaveAsked(townName, levelName).value_or(false))
        {
            questions.townNames.push_back(townName);
        }
    }
    return questions;
}

std::vector<SceneTownWait> ServerTownsManager::CollectTownPlayers() const
{
    std::vector<SceneTownWait> players;
    for (const auto& [playerId, townName] : townPlayers)
    {
        players.push_back({playerId, townName});
    }
    return players;
}

void ServerTownsManager::UpdateServer(double now)
{
    if (townPlayersChanged)
    {
        townPlayersChanged = false;
        SceneEvents::TownPlayers sceneEvent;
        sceneEvent.townWaits = CollectTownPlayers();
        serverSession.SendSceneEvent(sceneEvent);
        Log::Write("towns: {} player(s) inside the towns", sceneEvent.townWaits.size());
    }
    for (const TownsListener::Entry& refused : listener.TakeRefusedEntries())
    {
        Log::Write("towns: '{}' did not let vehicle {} in by itself ({})", refused.townName, refused.vehicleObjectId,
                   isPuppetObject && isPuppetObject(refused.vehicleObjectId) ? "a puppet" : "the host has no player");
    }
    std::vector<SceneTownGate> changes;
    for (const TownsListener::GateChange& change : listener.TakeGateChanges())
    {
        changes.push_back({change.townName, change.state});
        Log::Write("towns: '{}' gate {} here, sent to the clients", change.townName, Describe(change.state));
    }
    for (const SceneEvent& part : NetworkProtocol::SplitTownGates(changes))
    {
        serverSession.SendSceneEvent(part);
    }
    sentCount += static_cast<unsigned>(changes.size());

    for (const ReceivedTownRequest& received : serverSession.TakeTownRequests())
    {
        if (const std::optional<bool> answer = HandleRequest(received, now))
        {
            serverSession.AnswerTownRequest(received.playerId, received.sequence, *answer);
        }
    }
    CatchGateSlippers(now);

    // a truck that never reports (its player left, its game lost the request)
    for (auto town = users.begin(); town != users.end();)
    {
        bool removed = false;
        for (auto user = town->second.begin(); user != town->second.end();)
        {
            const bool gone = !session.GetRemotePlayers().contains(user->first);
            if (!gone && now - user->second.startTime <= EntryTimeoutSeconds)
            {
                ++user;
                continue;
            }
            Log::Write("towns: player {} {} '{}'", user->first, gone ? "left while driving through the gate of"
                                                                      : "did not get through in time: the gate of",
                       town->first);
            if (gone)
            {
                keeper.Forget(user->first);
                queueChanged = true;
            }
            SetInTown(user->first, false, town->first);
            if (passageHandler)
            {
                passageHandler(user->first, false);
            }
            trucksChanged = true;
            user = town->second.erase(user);
            removed = true;
        }
        const std::string townName = town->first;
        ++town;
        if (removed)
        {
            CloseIfUnused(townName, now);
        }
    }
    StartSpacedPassages(now);
    UpdateLingeringGhosts(now);
    if (std::exchange(queueChanged, false))
    {
        UpdateQueues();
    }
    if (std::exchange(trucksChanged, false))
    {
        UpdateHiddenTrucks(now);
    }
}

// The answer: Enter / AskLeave - the client's truck may pass the gate now (nothing: it waits for
// its turn, answered then); otherwise true when it was noted.
std::optional<bool> ServerTownsManager::HandleRequest(const ReceivedTownRequest& received, double now)
{
    const std::string& townName = received.request.townName;
    EngineTown* const town = EngineTown::FindByName(townName);
    switch (received.request.action)
    {
    case NetworkProtocol::TownAction::Inside:
    {
        // only the end of its own entry into that town (its passage started, or it started inside): inside, a truck is
        // hidden, a ghost and immortal here
        if (town == nullptr || !IsInTown(received.playerId, townName))
        {
            Log::Write("towns: player {}'s truck is inside '{}' in its game, but no entry of it into that town is known: "
                       "refused", received.playerId, townName);
            return false;
        }
        Log::Write("towns: player {}'s truck is inside '{}'", received.playerId, townName);
        // its game's entry cinematic may end before the host's drive of its copy; a leave its game could not make
        // after its turn started the drive out: the copy where the truck is, at the entry path's end
        const auto townUsers = users.find(townName);
        if (townUsers != users.end() && townUsers->second.contains(received.playerId))
        {
            PlaceAtPathEnd(townName, received.playerId, true);
        }
        SetInsideTown(townName, received.playerId, true);
        RemoveUser(townName, received.playerId, false, now);
        return true;
    }
    case NetworkProtocol::TownAction::SkipPassage:
    {
        const auto townUsers = users.find(townName);
        if (town == nullptr || townUsers == users.end() || !townUsers->second.contains(received.playerId))
        {
            return false;  // not on its way through that gate
        }
        SkipPassage(townName, received.playerId, townUsers->second.at(received.playerId).leaving);
        return true;
    }
    case NetworkProtocol::TownAction::Leave:
    {
        if (town == nullptr || !IsInTown(received.playerId, townName))
        {
            return false;  // not in that town: its exit path is not its way
        }
        // its turn (AskLeave) drives its puppet out already: driven again it would start over
        const auto townUsers = users.find(townName);
        const bool driven = townUsers != users.end() && townUsers->second.contains(received.playerId) &&
                            townUsers->second.at(received.playerId).leaving;
        AddUser(townName, received.playerId, true, now);
        SetInsideTown(townName, received.playerId, false);
        Log::Write("towns: player {}'s truck leaves '{}'", received.playerId, townName);
        TellLeaving(received.playerId, townName);
        OpenGate(townName, true);
        if (!driven)
        {
            DrivePuppet(townName, received.playerId, false);
        }
        PassIfNoGate(*town, received.playerId, now);
        return true;
    }
    case NetworkProtocol::TownAction::AskLeave:
    {
        if (town == nullptr || !IsInTown(received.playerId, townName))
        {
            return false;
        }
        const auto caravanLeave = caravanLeaves.find(received.playerId);
        const bool withCaravan = caravanLeave != caravanLeaves.end() && caravanLeave->second.first == townName &&
                                 now - caravanLeave->second.second <= CaravanLeaveSeconds;
        if (caravanLeave != caravanLeaves.end())
        {
            caravanLeaves.erase(caravanLeave);
        }
        if (!CanStartNow(townName, true, withCaravan))
        {
            Wait(townName, {received.playerId, true, received.sequence});
            return std::nullopt;  // answered "queued"
        }
        StartPassage(townName, {received.playerId, true, received.sequence}, false, now);
        return std::nullopt;  // answered by StartPassage
    }
    case NetworkProtocol::TownAction::CancelWait:
        if (const std::optional<TownGateKeeper::Waiting> waiting = keeper.Remove(townName, received.playerId))
        {
            Log::Write("towns: player {} leaves the line at the gate of '{}'", received.playerId, townName);
            queueChanged = true;
            SendTurn(townName, *waiting, false);
            return true;
        }
        return false;  // its turn came first
    case NetworkProtocol::TownAction::Passed:
        if (!IsInTown(received.playerId, townName))
        {
            return false;  // not on its way out of that town
        }
        Log::Write("towns: player {}'s truck has passed the gate of '{}'", received.playerId, townName);
        RemoveUser(townName, received.playerId, true, now);
        SetInTown(received.playerId, false, townName);
        return true;
    case NetworkProtocol::TownAction::LeftByScript:
        if (town == nullptr || !IsInTown(received.playerId, townName))
        {
            return false;
        }
        Log::Write("towns: a personal script took player {}'s truck out of '{}'", received.playerId, townName);
        SetInsideTown(townName, received.playerId, false);
        SetInTown(received.playerId, false, townName);
        TellLeaving(received.playerId, townName);
        return true;
    case NetworkProtocol::TownAction::LeaveQuick:
    {
        if (town == nullptr || !IsInTown(received.playerId, townName))
        {
            return false;
        }
        // its turn (AskLeave) may have started the puppet's drive: it stands where the game put the client's truck
        SetInsideTown(townName, received.playerId, false);
        PlaceAtPathEnd(townName, received.playerId, false);
        RemoveUser(townName, received.playerId, true, now);
        SetInTown(received.playerId, false, townName);
        Log::Write("towns: player {}'s truck left '{}' at once (a quick leave): at the exit path's end", received.playerId,
                   townName);
        TellLeaving(received.playerId, townName);
        return true;
    }
    case NetworkProtocol::TownAction::DriveCutsceneEnded:
    case NetworkProtocol::TownAction::DriveCutsceneSkipped:
    {
        // once for a drive through that town the host started, while it may still be on its way
        const auto drive = drives.find(received.playerId);
        if (drive == drives.end() || drive->second.townName != townName || drive->second.cutsceneEnded ||
            now - drive->second.start > EntryTimeoutSeconds)
        {
            Log::Write("towns: player {}'s drive cutscene of '{}' ended in its game, but no drive of it there waits for "
                       "that: refused", received.playerId, townName);
            return false;
        }
        drive->second.cutsceneEnded = true;
        const bool skipped = received.request.action == NetworkProtocol::TownAction::DriveCutsceneSkipped;
        Log::Write("towns: the cutscene of player {}'s drive through the gate of '{}' {} in its game", received.playerId,
                   townName, skipped ? "was skipped" : "ended");
        if (driveCutsceneEndHandler)
        {
            driveCutsceneEndHandler(received.playerId, skipped);
        }
        return true;
    }
    case NetworkProtocol::TownAction::Enter:
        break;
    }
    const int puppetId = findPuppetObjectId ? findPuppetObjectId(received.playerId) : -1;
    const EngineVehicle* const puppet = EngineVehicle::Find(puppetId);
    const char* refusal = town == nullptr                   ? "no such town here"
                          : puppet == nullptr               ? "no puppet of its truck here"
                          : !town->CanLetVehicleIn(*puppet) ? "the town does not let it in (EngineProtocol's log says why)"
                                                            : nullptr;
    if (refusal != nullptr)
    {
        Log::Write("towns: player {} may not enter '{}': {}", received.playerId, townName, refusal);
        return false;
    }
    if (!CanStartNow(townName, false))
    {
        Wait(townName, {received.playerId, false, received.sequence});
        return std::nullopt;  // answered "queued"
    }
    StartPassage(townName, {received.playerId, false, received.sequence}, false, now);
    return std::nullopt;  // answered by StartPassage
}

void ServerTownsManager::ForgetPlayer(PlayerId playerId)
{
    if (townPlayers.erase(playerId) > 0)
    {
        townPlayersChanged = true;
        if (townPlayersHandler)
        {
            townPlayersHandler();
        }
    }
    lingering.erase(playerId);
    scriptGhosts.erase(playerId);
    shownForScripts.erase(playerId);
    caravanLeaves.erase(playerId);
    keeper.Forget(playerId);
    trucksChanged = true;
    queueChanged = true;
}

void ServerTownsManager::LeaveLines(PlayerId playerId)
{
    std::vector<std::string> towns;
    for (const auto& [townName, queue] : keeper.GetQueues())
    {
        if (std::ranges::any_of(queue, [playerId](const TownGateKeeper::Waiting& waiting) { return waiting.playerId == playerId; }))
        {
            towns.push_back(townName);
        }
    }
    for (const std::string& townName : towns)
    {
        if (const std::optional<TownGateKeeper::Waiting> waiting = keeper.Remove(townName, playerId))
        {
            Log::Write("towns: player {} leaves the line at the gate of '{}' (its truck was moved away)", playerId,
                       townName);
            queueChanged = true;
            SendTurn(townName, *waiting, false);
        }
    }
}

void ServerTownsManager::ShowForPersonalScript(PlayerId playerId)
{
    const std::string townName = GetTownInside(playerId);
    if (townName.empty())
    {
        return;
    }
    SetInsideTown(townName, playerId, false);
    UpdateHiddenTrucks(clock);
    shownForScripts[playerId] = townName;
    Log::Write("towns: player {}'s truck inside '{}' shown for its personal script", playerId, townName);
}

void ServerTownsManager::EndPersonalScript(PlayerId playerId, bool truckMoved)
{
    const auto shown = shownForScripts.find(playerId);
    if (shown == shownForScripts.end())
    {
        return;
    }
    const std::string townName = std::move(shown->second);
    shownForScripts.erase(shown);
    const auto town = townPlayers.find(playerId);
    if (truckMoved || town == townPlayers.end() || town->second != townName)
    {
        return;  // taken out of the town (its game tells LeftByScript), or not in it any more
    }
    SetInsideTown(townName, playerId, true);
    UpdateHiddenTrucks(clock);
    Log::Write("towns: player {}'s truck inside '{}' hidden again: its personal script did not take it out", playerId,
               townName);
}

void ServerTownsManager::SetScriptGhost(PlayerId playerId, bool ghost)
{
    if (ghost ? !scriptGhosts.insert(playerId).second : scriptGhosts.erase(playerId) == 0)
    {
        return;
    }
    Log::Write("towns: player {}'s truck {} for its personal script", playerId,
               ghost ? "is a ghost" : "is a ghost no more");
    UpdateHiddenTrucks(clock);
}

std::string ServerTownsManager::GetTownInside(PlayerId playerId) const
{
    const auto town = townPlayers.find(playerId);
    return town != townPlayers.end() && keeper.IsInside(town->second, playerId) ? town->second : std::string();
}

void ServerTownsManager::PutInside(const std::string& townName, PlayerId playerId)
{
    Log::Write("towns: player {}'s truck starts inside '{}'", playerId, townName);
    SetInTown(playerId, true, townName);
    SetInsideTown(townName, playerId, true);
}

void ServerTownsManager::SetInsideTown(const std::string& townName, PlayerId playerId, bool inside)
{
    keeper.SetInside(townName, playerId, inside);
    trucksChanged = true;
}

bool ServerTownsManager::IsGateBusy(const std::string& townName) const
{
    const EngineTown* const town = EngineTown::FindByName(townName);
    if (town == nullptr || !town->HasGate())
    {
        return false;  // no gate, no turns
    }
    const auto townUsers = users.find(townName);
    return (townUsers != users.end() && !townUsers->second.empty()) || keeper.HasWaiting(townName);
}

bool ServerTownsManager::CanStartNow(const std::string& townName, bool leaving, bool pastLine) const
{
    if (passagesHeld)
    {
        return false;
    }
    const EngineTown* const town = EngineTown::FindByName(townName);
    if (town == nullptr || !town->HasGate() || pastLine)
    {
        return true;  // no gate, no turns
    }
    if (queuedGates)
    {
        return !IsGateBusy(townName);
    }
    if (keeper.HasWaiting(townName, leaving))
    {
        return false;  // after the ones waiting that way
    }
    const auto last = lastStarts.find({townName, leaving});
    return last == lastStarts.end() || clock - last->second >= PassageSpacingSeconds;
}

void ServerTownsManager::Wait(const std::string& townName,
                        const TownGateKeeper::Waiting& waiting)
{
    if (queuedGates && !waiting.leaving)
    {
        PlaceToWaitOutside(townName, waiting.playerId);
    }
    keeper.Enqueue(townName, waiting);
    queueChanged = true;
    serverSession.AnswerTownRequest(waiting.playerId, waiting.sequence, false, true);
    Log::Write("towns: player {} waits for the gate of '{}' to {}", waiting.playerId, townName,
               waiting.leaving ? "leave" : "enter");
}

// A truck that honked at the gate stands at it, and the gate opens for the other trucks' passages while it waits: it
// would drive on through the open gate, and CatchGateSlippers would let it in before its turn. It waits where a
// leaving truck stops instead (the exit path's end: the entry path's start in most towns), on a free place there (the
// others waiting at that gate stand there too), moved in every game as a truck put out of a town is. Its turn checks
// again that the town lets it in from where it stands (inside <name>_enter): where the town would not let it in from
// that place (the exit path of some towns, e.g. r2m2's Zeon, ends outside <name>_enter), it stays where it honked.
// The engine checks a vehicle's place only where it stands, so the puppet is put there to check and put back when the
// place does not do.
void ServerTownsManager::PlaceToWaitOutside(const std::string& townName, PlayerId playerId)
{
    EngineTown* const town = EngineTown::FindByName(townName);
    const int puppetId = FindTruckId(playerId);
    EngineVehicle* const puppet = EngineVehicle::Find(puppetId);
    const EnginePhysicObject* const body = EnginePhysicObject::Find(puppetId);
    if (town == nullptr || puppet == nullptr || body == nullptr || !town->HasGate() || !moveTruckHandler)
    {
        return;
    }
    const std::optional<Vector3> standing = body->GetPosition();
    const std::optional<Quaternion> standingTurn = body->GetRotation();
    if (!standing || !standingTurn || !town->PlaceVehicleAtPathEnd(*puppet, false))
    {
        return;
    }
    const std::optional<Vector3> pathEnd = body->GetPosition();
    const std::optional<Quaternion> pathTurn = body->GetRotation();
    const std::optional<Vector3> place = pathEnd ? AdminCommands::FindFreeTruckPlace(*pathEnd, puppetId) : std::nullopt;
    if (place && pathTurn && body->Place(*place, *pathTurn, false) && town->CanLetVehicleIn(*puppet))
    {
        Log::Write("towns: player {}'s truck waits in line at the gate of '{}' at ({:.1f}, {:.1f}, {:.1f}), where a "
                   "leaving truck stops", playerId, townName, place->x, place->y, place->z);
        moveTruckHandler(playerId, *place);
        return;
    }
    body->Place(*standing, *standingTurn, false);
    Log::Write("towns: player {}'s truck waits in line at the gate of '{}' where it honked (the town would not let it "
               "in from where a leaving truck stops)", playerId, townName);
}

void ServerTownsManager::SkipPassage(const std::string& townName, PlayerId playerId, bool leaving)
{
    PlaceAtPathEnd(townName, playerId, !leaving);
    SceneEvents::TownSkip sceneEvent;
    sceneEvent.townWaits.push_back({playerId, townName, leaving, true});
    serverSession.SendSceneEvent(sceneEvent);
    Log::Write("towns: player {}'s {} of '{}' skipped: its truck at the path's end", playerId,
               leaving ? "exit" : "entry", townName);
}

void ServerTownsManager::HoldPassages(bool held)
{
    if (std::exchange(passagesHeld, held) == held)
    {
        return;
    }
    if (held)
    {
        // a drive cutscene would go on under the shared one in its game, and its end end the shared one there
        for (const auto& [townName, townUsers] : users)
        {
            for (const auto& [playerId, user] : townUsers)
            {
                SkipPassage(townName, playerId, user.leaving);
            }
        }
        Log::Write("towns: a shared cutscene plays: no passage through a gate starts until it ends");
        return;
    }
    std::vector<std::string> townNames;
    for (const auto& [townName, queue] : keeper.GetQueues())
    {
        townNames.push_back(townName);
    }
    for (const std::string& townName : townNames)
    {
        StartNextPassage(townName, clock);
    }
    Log::Write("towns: the shared cutscene ended: the passages waiting start");
}

bool ServerTownsManager::StartNextPassage(const std::string& townName, double now)
{
    if (passagesHeld)
    {
        return false;  // HoldPassages
    }
    if (!queuedGates)
    {
        return false;  // StartSpacedPassages
    }
    if (const auto townUsers = users.find(townName); townUsers != users.end() && !townUsers->second.empty())
    {
        return false;  // a passage goes on
    }
    return StartWaiting(townName, std::nullopt, now);
}

// "no-restriction": the waits are only the spacing of two passages the same way
void ServerTownsManager::StartSpacedPassages(double now)
{
    if (queuedGates || passagesHeld || keeper.GetQueues().empty())
    {
        return;
    }
    std::vector<std::string> townNames;
    for (const auto& [townName, queue] : keeper.GetQueues())
    {
        townNames.push_back(townName);
    }
    for (const std::string& townName : townNames)
    {
        for (const bool leaving : {false, true})
        {
            const auto last = lastStarts.find({townName, leaving});
            if (keeper.HasWaiting(townName, leaving) &&
                (last == lastStarts.end() || now - last->second >= PassageSpacingSeconds))
            {
                StartWaiting(townName, leaving, now);
            }
        }
    }
}

bool ServerTownsManager::StartWaiting(const std::string& townName,
                                std::optional<bool> leaving, double now)
{
    while (const std::optional<TownGateKeeper::Waiting> next = keeper.TakeNext(townName, leaving))
    {
        queueChanged = true;
        if (StartPassage(townName, *next, true, now))
        {
            return true;
        }
    }
    return false;
}

void ServerTownsManager::SendTurn(const std::string& townName,
                            const TownGateKeeper::Waiting& waiting, bool allowed)
{
    SceneEvents::TownTurn sceneEvent;
    sceneEvent.townWaits.push_back({waiting.playerId, townName, waiting.leaving, allowed});
    serverSession.SendSceneEvent(sceneEvent);
}

void ServerTownsManager::UpdateQueues()
{
    std::vector<SceneTownWait> waits;
    if (queuedGates)  // "no-restriction": a wait of half a second is not shown
    {
        for (const auto& [townName, queue] : keeper.GetQueues())
        {
            for (const TownGateKeeper::Waiting& waiting : queue)
            {
                waits.push_back({waiting.playerId, townName, waiting.leaving, false});
            }
        }
    }
    if (waits == sentWaits)
    {
        return;
    }
    sentWaits = waits;
    SceneEvents::TownQueue sceneEvent;
    sceneEvent.townWaits = std::move(waits);
    serverSession.SendSceneEvent(sceneEvent);
    Log::Write("towns: {} truck(s) of the clients wait in line at the town gates", sentWaits.size());
}

// The passage starts: a client's request answered (fromQueue: its turn, TownTurn; its game drives
// its truck through, the host's town drives its puppet). An entry from the queue is checked again:
// its truck may have driven away (checkPlace false: the town's other checks only, for a truck that is
// in the gate already).
bool ServerTownsManager::StartPassage(const std::string& townName,
                                const TownGateKeeper::Waiting& waiting, bool fromQueue, double now, bool checkPlace)
{
    EngineTown* const town = EngineTown::FindByName(townName);
    const auto answer = [&](bool allowed)
    {
        if (fromQueue)
        {
            SendTurn(townName, waiting, allowed);
        }
        else
        {
            serverSession.AnswerTownRequest(waiting.playerId, waiting.sequence, allowed);
        }
    };
    if (waiting.leaving)
    {
        AddUser(townName, waiting.playerId, true, now);  // the gate stays busy until it has passed
        SetInsideTown(townName, waiting.playerId, false);
        OpenGate(townName, true);
        // on the exit path before its game leaves: the host's snapshots it follows from now on
        // (ServerDriven) show it there, not where it stood in the town
        UpdateHiddenTrucks(now);
        DrivePuppet(townName, waiting.playerId, false);
        answer(true);
        Log::Write("towns: player {}'s turn to leave '{}'", waiting.playerId, townName);
        return true;
    }
    if (fromQueue)
    {
        const EngineVehicle* const puppet = EngineVehicle::Find(findPuppetObjectId ? findPuppetObjectId(waiting.playerId) : -1);
        if (town == nullptr || puppet == nullptr ||
            !(checkPlace ? town->CanLetVehicleIn(*puppet) : town->WouldLetVehicleIn(*puppet)))
        {
            Log::Write("towns: player {}'s turn to enter '{}', but the town does not let its truck in any more",
                       waiting.playerId, townName);
            answer(false);
            return false;
        }
    }
    AddUser(townName, waiting.playerId, false, now);
    Log::Write("towns: player {} enters '{}'", waiting.playerId, townName);
    SetInTown(waiting.playerId, true, townName);
    OpenGate(townName, false);
    answer(true);
    DrivePuppet(townName, waiting.playerId, true);
    return true;
}

// A gate opens only for a passage, but every truck can drive through it while it is open: one that
// does without a passage of its own (behind another, no horn) is at the gate, not on its way and not
// inside. The town decides as for a horn, without the horn's place: a town that would take the truck
// lets it in (its entry starts as a turn does: the town's cinematic, its window), one that would not
// (hostile to its side, closed to the player) has it put where a leaving truck ends. Looked at once
// a tick while a gate is not closed: no event tells of a vehicle reaching a place.
void ServerTownsManager::CatchGateSlippers(double now)
{
    constexpr float GateReach = 6.0f;  // metres, on the ground, from the gate's node
    for (EngineTown* const town : EngineTown::GetAll())
    {
        if (!town->HasGate() || town->GetGateState() == EngineTown::GateState::Closed)
        {
            continue;
        }
        const std::optional<Vector3> gate = town->GetGatePosition();
        if (!gate)
        {
            continue;
        }
        const std::string townName(town->GetName());
        if (loggedGates.insert(townName).second)
        {
            const std::optional<Vector3> centre =
                EnginePhysicObject::Find(town->GetId()) != nullptr ? EnginePhysicObject::Find(town->GetId())->GetPosition()
                                                                   : std::nullopt;
            Log::Write("towns: the gate of '{}' at ({:.1f}, {:.1f}, {:.1f}){}", townName, gate->x, gate->y, gate->z,
                       centre ? std::format(", {:.1f} m from the town's place", (*centre - *gate).Length()) : "");
        }
        const auto townUsers = users.find(townName);
        for (const PlayerId playerId : session.GetPlayerIds())
        {
            if ((townUsers != users.end() && townUsers->second.contains(playerId)) || keeper.IsInside(townName, playerId))
            {
                continue;  // on its way through, or inside
            }
            const int puppetId = findPuppetObjectId ? findPuppetObjectId(playerId) : -1;
            EngineVehicle* const puppet = EngineVehicle::Find(puppetId);
            const EnginePhysicObject* const body = EnginePhysicObject::Find(puppetId);
            const std::optional<Vector3> position = body != nullptr ? body->GetPosition() : std::nullopt;
            if (puppet == nullptr || !position)
            {
                continue;
            }
            const float x = position->x - gate->x;
            const float z = position->z - gate->z;  // the game's y is up
            if (x * x + z * z > GateReach * GateReach)
            {
                continue;
            }
            if (keeper.Remove(townName, playerId))
            {
                queueChanged = true;  // it waited in line, then drove through
            }
            if (town->WouldLetVehicleIn(*puppet))
            {
                Log::Write("towns: player {}'s truck drove into the gate of '{}' behind another: let in", playerId, townName);
                StartPassage(townName, {playerId, false, 0}, true, now, false);
                continue;
            }
            if (town->PlaceVehicleAtPathEnd(*puppet, false))
            {
                if (const std::optional<Vector3> outside = body->GetPosition(); outside && moveTruckHandler)
                {
                    Log::Write("towns: player {}'s truck drove into the gate of '{}', which does not take it: put out at "
                               "({:.1f}, {:.1f}, {:.1f})",
                               playerId, townName, outside->x, outside->y, outside->z);
                    moveTruckHandler(playerId, *outside);
                }
            }
        }
    }
}

void ServerTownsManager::DrivePuppet(const std::string& townName, PlayerId playerId, bool entering) const
{
    EngineTown* const town = EngineTown::FindByName(townName);
    const int puppetId = findPuppetObjectId ? findPuppetObjectId(playerId) : -1;
    EngineVehicle* const puppet = EngineVehicle::Find(puppetId);
    if (town == nullptr || puppet == nullptr)
    {
        return;
    }
    // the path's driver steers it, not the mod's custom control: out of the puppets' guard, which
    // keeps a puppet's custom control on and drops driving orders (both taken back when its player
    // controls it again, VehiclePuppetController::TakeControl)
    PuppetListener::AcceptOrders(puppetId);
    LuaGame::GetVehicleById(puppetId).SetCustomControlEnabled(false);
    if (!town->DriveVehicleOnPath(*puppet, entering))
    {
        Log::Write("towns: player {}'s puppet cannot be driven along the {} path of '{}'", playerId,
                   entering ? "entry" : "exit", townName);
    }
}

void ServerTownsManager::UpdateHiddenTrucks(double now)
{
    std::vector<PlayerId> hidden = keeper.GetHidden([this](const std::string& townName)
    {
        const auto townUsers = users.find(townName);
        return townUsers != users.end() && !townUsers->second.empty();
    });
    std::ranges::sort(hidden);
    // the ghosts: the personal scripts' (player_ghost), and every truck passing a gate or inside a town
    std::vector<PlayerId> ghostsNow(scriptGhosts.begin(), scriptGhosts.end());
    if (ghostTrucks)
    {
        const std::vector<PlayerId> inside = keeper.GetHidden([](const std::string&) { return true; });
        ghostsNow.insert(ghostsNow.end(), inside.begin(), inside.end());
        for (const auto& [townName, townUsers] : users)
        {
            for (const auto& [playerId, user] : townUsers)
            {
                ghostsNow.push_back(playerId);
            }
        }
    }
    std::ranges::sort(ghostsNow);
    ghostsNow.erase(std::ranges::unique(ghostsNow).begin(), ghostsNow.end());
    // a truck whose passage ended stays a ghost while it touches another one (it may stand inside
    // it: every exit ends at one point); one passing again is a ghost again at once
    for (const PlayerId playerId : ghosts)
    {
        if (std::ranges::binary_search(ghostsNow, playerId) || lingering.contains(playerId))
        {
            continue;
        }
        EngineVehicle* const truck = EngineVehicle::Find(FindTruckId(playerId));
        if (truck != nullptr && truck->RemoveGhostWhenPossible())
        {
            lingering[playerId] = now;
            Log::Write("towns: player {}'s truck stays a ghost while it touches another truck", playerId);
            if (lingeringHandler)
            {
                lingeringHandler(playerId, true);
            }
        }
    }
    for (const PlayerId playerId : ghostsNow)
    {
        if (lingering.contains(playerId))
        {
            if (EngineVehicle* const truck = EngineVehicle::Find(FindTruckId(playerId)))
            {
                truck->SetGhost(true);  // not to be solid in the middle of its passage
            }
            EndLingering(playerId);
        }
    }
    for (const auto& [playerId, since] : lingering)
    {
        ghostsNow.push_back(playerId);
    }
    std::ranges::sort(ghostsNow);
    if (ghostsNow != ghosts)
    {
        ghosts = ghostsNow;
        if (ghostsHandler)
        {
            ghostsHandler(ghosts);
        }
        SceneEvents::TownGhosts ghostEvent;
        ghostEvent.hiddenTrucks.assign(ghosts.begin(), ghosts.end());
        serverSession.SendSceneEvent(ghostEvent);
        Log::Write("towns: {} truck(s) ghosts at the towns", ghosts.size());
    }
    if (hidden == hiddenTrucks)
    {
        return;
    }
    hiddenTrucks = hidden;
    localHidden = hidden;
    if (hiddenTrucksHandler)
    {
        hiddenTrucksHandler(localHidden);
    }
    SceneEvents::TownTrucks sceneEvent;
    sceneEvent.hiddenTrucks.assign(hiddenTrucks.begin(), hiddenTrucks.end());
    serverSession.SendSceneEvent(sceneEvent);
    Log::Write("towns: {} truck(s) hidden inside the towns", hiddenTrucks.size());
}

void ServerTownsManager::AddUser(const std::string& townName, PlayerId playerId, bool leaving, double now)
{
    drives[playerId] = {townName, now, false};
    const EngineTown* const town = EngineTown::FindByName(townName);
    if (town != nullptr && town->HasGate())
    {
        std::map<PlayerId, User>& townUsers = users[townName];
        const bool passing = townUsers.contains(playerId);
        townUsers[playerId] = {leaving, now};
        lastStarts[{townName, leaving}] = now;
        trucksChanged = true;
        if (!passing && passageHandler)
        {
            passageHandler(playerId, true);
        }
    }
}

void ServerTownsManager::OpenGate(const std::string& townName, bool atOnce)
{
    EngineTown* const town = EngineTown::FindByName(townName);
    if (town == nullptr || !town->HasGate())
    {
        return;
    }
    const EngineTown::GateState state = town->GetGateState();
    if (atOnce ? state == EngineTown::GateState::Open
               : state == EngineTown::GateState::Opening || state == EngineTown::GateState::Open)
    {
        return;
    }
    const EngineTown::GateState newState = atOnce ? EngineTown::GateState::Open : EngineTown::GateState::Opening;
    town->SetGateState(newState);
    SendGate(townName, static_cast<SceneTownGate::State>(newState));
    Log::Write("towns: '{}' gate {} (was {})", townName, Describe(static_cast<SceneTownGate::State>(newState)),
               Describe(static_cast<SceneTownGate::State>(state)));
}

void ServerTownsManager::RemoveUser(const std::string& townName, PlayerId playerId,
                              bool wasLeaving, double now)
{
    const auto town = users.find(townName);
    if (town == users.end())
    {
        return;
    }
    const auto user = town->second.find(playerId);
    if (user == town->second.end() || user->second.leaving != wasLeaving)
    {
        return;
    }
    town->second.erase(user);
    trucksChanged = true;
    if (!wasLeaving)
    {
        // the entry drive (the game's own, DrivePuppet's) turned the truck's god mode on, and the
        // game turns it off only for its own player's truck at the path's end: off for every one
        if (EngineVehicle* const truck = EngineVehicle::Find(FindTruckId(playerId));
            truck != nullptr && !truck->SetGodMode(false))
        {
            Log::Write("towns: player {}'s truck keeps the god mode of its entry into '{}'", playerId, townName);
        }
    }
    if (passageHandler)
    {
        passageHandler(playerId, false);
    }
    CloseIfUnused(townName, now);
}

// a town without a gate has none to pass on the way out, so no gate closes behind the
// leaving truck (what ends a gate town's passage, TownAction::Passed): it is outside at once
void ServerTownsManager::PassIfNoGate(const EngineTown& town, PlayerId playerId,
                                double now)
{
    if (town.HasGate())
    {
        return;
    }
    const std::string townName(town.GetName());
    RemoveUser(townName, playerId, true, now);
    SetInTown(playerId, false, townName);
    Log::Write("towns: '{}' has no gate: the leaving truck of player {} is outside", townName, playerId);
}

void ServerTownsManager::CloseIfUnused(const std::string& townName, double now)
{
    const auto townUsers = users.find(townName);
    if (townUsers != users.end())
    {
        if (!townUsers->second.empty())
        {
            return;
        }
        users.erase(townUsers);
    }
    // the next one at once, through the open gate ("no-restriction": soon, StartSpacedPassages)
    if (keeper.HasWaiting(townName) && (StartNextPassage(townName, now) || !queuedGates))
    {
        return;
    }
    EngineTown* const town = EngineTown::FindByName(townName);
    if (town == nullptr || !town->HasGate())
    {
        return;
    }
    const EngineTown::GateState state = town->GetGateState();
    if (state != EngineTown::GateState::Open && state != EngineTown::GateState::Opening)
    {
        return;
    }
    town->SetGateState(EngineTown::GateState::Closing);
    SendGate(townName, SceneTownGate::State::Closing);
    Log::Write("towns: no truck on its way through the gate of '{}': it closes", townName);
}

void ServerTownsManager::SendGate(const std::string& townName,
                            SceneTownGate::State state)
{
    SceneEvents::TownGates sceneEvent;
    sceneEvent.townGates.push_back({townName, state});
    serverSession.SendSceneEvent(sceneEvent);
    ++sentCount;
}

void ServerTownsManager::PlaceAtPathEnd(const std::string& townName, PlayerId playerId, bool entering) const
{
    EngineTown* const town = EngineTown::FindByName(townName);
    EngineVehicle* const truck = EngineVehicle::Find(FindTruckId(playerId));
    if (town != nullptr && truck != nullptr && town->HasGate() && !town->PlaceVehicleAtPathEnd(*truck, entering))
    {
        Log::Write("towns: player {}'s truck not put at the end of the {} path of '{}'", playerId,
                   entering ? "entry" : "exit", townName);
    }
}

int ServerTownsManager::FindTruckId(PlayerId playerId) const
{
    return findPuppetObjectId ? findPuppetObjectId(playerId) : -1;
}

void ServerTownsManager::EndLingering(PlayerId playerId)
{
    if (lingering.erase(playerId) == 0)
    {
        return;
    }
    trucksChanged = true;
    if (lingeringHandler)
    {
        lingeringHandler(playerId, false);
    }
}

// The ghosts' ends the engine told (the trucks touch no other one), the trucks gone, and the ones
// that stayed ghosts GhostSeconds (moved to a free place, again after another GhostSeconds).
void ServerTownsManager::UpdateLingeringGhosts(double now)
{
    for (const int truckId : listener.TakeRemovedGhosts())
    {
        for (const auto& [playerId, since] : lingering)
        {
            if (FindTruckId(playerId) == truckId)
            {
                Log::Write("towns: player {}'s truck is no ghost any more", playerId);
                EndLingering(playerId);
                break;
            }
        }
    }
    std::vector<PlayerId> gone;
    for (auto& [playerId, since] : lingering)
    {
        if (EngineVehicle::Find(FindTruckId(playerId)) == nullptr)
        {
            gone.push_back(playerId);
        }
        else if (now - since >= GhostSeconds)
        {
            since = now;
            Log::Write("towns: player {}'s truck is still a ghost after {} s: moved to a free place", playerId,
                       GhostSeconds);
            if (ghostTimeoutHandler)
            {
                ghostTimeoutHandler(playerId);
            }
        }
    }
    for (const PlayerId playerId : gone)
    {
        EndLingering(playerId);
    }
}
