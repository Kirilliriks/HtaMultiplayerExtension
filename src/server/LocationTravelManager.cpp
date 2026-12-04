// LocationTravelManager.cpp

#include "server/LocationTravelManager.h"

#include "multiplayer/StoryWalker.h"
#include "multiplayer/VehiclesManager.h"
#include "server/ServerVotingManager.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "server/ServerSession.h"
#include "objects/EngineLocation.h"
#include "objects/EngineTrigger.h"
#include "objects/EngineWindow.h"

#include <algorithm>
#include <format>
#include <string>
#include <string_view>

namespace
{
    constexpr const char* VoteTextId = "ep_mp_VoteLocationTravel";
    constexpr double CheckSeconds = 0.25;
    // a vote nobody finishes must not hold the exit for good
    constexpr double VoteSeconds = 60.0;
    constexpr double AskAgainSeconds = 10.0;
    constexpr double ArrivalGraceSeconds = 15.0;
    // from the edge: a truck's size and the way it rolls on when it is placed
    constexpr float ZoneMargin = 10.0f;

    // Ends the running script at the prompt. The game's scripts call the Lua function, so the error is
    // raised in Lua and leaves through the script's own protected call: no engine frame is jumped over.
    // A level's load may load the helpers' file again: the wrapper knows itself.
    std::string MakePromptEndChunk()
    {
        return std::format(R"(
if SpawnMessageBox ~= EpMpTravelMessageBox then
    local show = SpawnMessageBox
    EpMpTravelMessageBox = function(messageId, pause)
        local answer = show(messageId, pause)
        if answer == {} then
            error("the co-op's players decide this travel by a vote")
        end
        return answer
    end
    SpawnMessageBox = EpMpTravelMessageBox
end
)",
                           static_cast<int>(SceneListener::EndScriptAnswer));
    }

    std::optional<ExitZone> ReadZone(const EngineLocation& location)
    {
        const std::optional<Vector3> center = location.GetPosition();
        return center ? std::optional<ExitZone>(ExitZone{*center, location.GetRadius()}) : std::nullopt;
    }

    std::vector<EngineLocation*> GetLocations()
    {
        std::vector<EngineLocation*> locations;
        for (const int id : EngineObject::GetAllIds())
        {
            if (EngineLocation* const location = EngineLocation::Find(id))
            {
                locations.push_back(location);
            }
        }
        return locations;
    }
}

void LocationTravelManager::Start(ServerSession& newSession, const VehiclesManager& newVehicles,
                                  ServerVotingManager& newVoting, EngineProtocolScheduler& newScheduler, WalkerFunction newWalker,
                                  const Settings& newSettings)
{
    session = &newSession;
    vehicles = &newVehicles;
    voting = &newVoting;
    scheduler = &newScheduler;
    walker = std::move(newWalker);
    settings = newSettings;
}

void LocationTravelManager::InstallPromptEnd()
{
    promptEndTried = true;
    const LuaValue chunk = LuaScript::CallFunction("loadstring", {LuaValue(MakePromptEndChunk())});
    if (chunk.IsReference() && LuaScript::SetGlobal("EpMpInstallTravelMessageBox", chunk))
    {
        LuaScript::CallFunction("EpMpInstallTravelMessageBox");
        promptEndInstalled = LuaScript::LastCallSucceeded();
    }
    if (!promptEndInstalled)
    {
        Log::Write("location travel: the prompts cannot end their scripts ({}): the story teller answers them",
                   LuaScript::GetLastError());
    }
}

bool LocationTravelManager::TakesPrompt(const SceneListener::ScriptMessageBox& box, bool cutscenePlaying,
                                        double lastPlacedTime, double now)
{
    if ((box.messageId != EngineMessages::TravelPrompt && box.messageId != EngineMessages::SubmarinePrompt) ||
        !promptEndInstalled || session->GetRemotePlayers().size() <= 1)
    {
        return false;
    }
    const std::optional<PlayerId> starter = vehicles->FindPlayerOfPuppet(box.eventObjectId);
    if (!starter)
    {
        Log::Write("location travel: object {} at an exit is no player's truck: nothing to ask", box.eventObjectId);
        return true;
    }
    if (step != Step::Idle || cutscenePlaying || now < askAgainTime || now - lastPlacedTime < ArrivalGraceSeconds)
    {
        Log::Write("location travel: player {} at an exit: not asked now ({})", *starter,
                   step != Step::Idle ? "another exit's travel goes on"
                   : cutscenePlaying  ? "a cutscene plays"
                   : now < askAgainTime ? "a vote just failed"
                                        : "a truck was just placed");
        return true;
    }
    step = Step::Starting;
    triggerId = box.triggerObjectId;
    starterId = *starter;
    scheduler->RunNextFrame([this, current = generation] { Begin(current); });
    return true;
}

void LocationTravelManager::Begin(std::uint32_t current)
{
    if (current != generation || step != Step::Starting)
    {
        return;
    }
    const EngineTrigger* const trigger = EngineTrigger::Find(triggerId);
    const std::string_view locationName = trigger != nullptr ? trigger->GetCallObjectName() : std::string_view();
    std::optional<ExitZone> found;
    for (const EngineLocation* const location : GetLocations())
    {
        if (location->GetName() == locationName)
        {
            found = ReadZone(*location);
            break;
        }
    }
    if (!found)
    {
        // the truck entered it just now: where it is, is the exit's edge
        const auto player = session->GetRemotePlayers().find(starterId);
        Log::Write("location travel: exit '{}' cannot be read: measured from player {}'s truck", locationName, starterId);
        found = ExitZone{player != session->GetRemotePlayers().end() ? player->second.vehicle.position : Vector3{}, 0.0f};
    }
    zone = *found;
    zones.push_back(zone);  // an exit no arrival names
    Log::Write("location travel: player {} at exit '{}' (radius {:.0f} m); {}", starterId, locationName, zone.radius,
               settings.togetherAtGate ? "the players gather" : "they vote");
    if (settings.togetherAtGate)
    {
        step = Step::Gathering;
        nextCheckTime = 0.0;
    }
    else
    {
        StartVote();
    }
}

std::vector<LocationTravelManager::ExitPlayer> LocationTravelManager::ReadPlayers() const
{
    std::vector<ExitPlayer> players;
    for (const auto& [playerId, player] : session->GetRemotePlayers())
    {
        if (player.hasVehicle && !session->IsPlayerDestroyed(playerId) && !session->IsPlayerAfk(playerId))
        {
            players.push_back({playerId, player.vehicle.position});
        }
    }
    return players;
}

bool LocationTravelManager::AreAllAtExit(const std::vector<ExitPlayer>& players) const
{
    return std::ranges::all_of(players, [this](const ExitPlayer& player)
                               { return zone.GetDistance(player.position) <= settings.radius; });
}

void LocationTravelManager::Update(bool cutscenePlaying, double now)
{
    lastNow = now;
    if (!promptEndTried && LuaScript::IsAvailable())
    {
        InstallPromptEnd();
    }
    if ((step != Step::Gathering && step != Step::Voting) || now < nextCheckTime)
    {
        return;
    }
    nextCheckTime = now + CheckSeconds;
    const std::vector<ExitPlayer> players = ReadPlayers();
    if (step == Step::Gathering)
    {
        if (cutscenePlaying || std::ranges::none_of(players, [this](const ExitPlayer& player)
                                                    { return zone.GetDistance(player.position) <= settings.radius; }))
        {
            Log::Write("location travel: nobody is at the exit any more, or a cutscene plays: no vote");
            End();
        }
        else if (AreAllAtExit(players))
        {
            StartVote();
        }
        else
        {
            ShowWait(players);
        }
        return;
    }
    if (cutscenePlaying)
    {
        voting->Cancel(walker(), voteId);
        return;
    }
    // every player still counted is at the exit, and no voter is gone (a dead truck cannot come back to it)
    const bool voterGone = std::ranges::any_of(voterIds, [&players](PlayerId voterId)
                                               { return std::ranges::none_of(players, [voterId](const ExitPlayer& player)
                                                                             { return player.id == voterId; }); });
    if (settings.togetherAtGate && (voterGone || !AreAllAtExit(players)))
    {
        Log::Write("location travel: a player left the exit: the vote fails");
        voting->Fail(walker(), voteId);
    }
    else if (now >= voteEndTime)
    {
        Log::Write("location travel: nobody finished the vote in {:.0f} s: it fails", VoteSeconds);
        voting->Fail(walker(), voteId);
    }
}

void LocationTravelManager::StartVote()
{
    HideWait();
    const std::vector<ExitPlayer> players = ReadPlayers();
    voterIds.clear();
    for (const ExitPlayer& player : players)
    {
        voterIds.insert(player.id);
    }
    std::vector<PlayerId> nonVoters;
    for (const auto& [playerId, player] : session->GetRemotePlayers())
    {
        if (!voterIds.contains(playerId))
        {
            nonVoters.push_back(playerId);
        }
    }
    step = Step::Voting;
    voteEndTime = lastNow + VoteSeconds;
    nextCheckTime = 0.0;
    // nobody agrees at the start: a truck that drove into the exit says nothing of its player's wish, who
    // votes in the popup as every other one (and may decline)
    const std::uint32_t started = voting->StartVote(
        walker(), VoteTextId, {}, settings.threshold, NetworkProtocol::UnassignedPlayerId,
        [this](std::uint32_t, VoteResult result) { OnVoteResult(result, lastNow); }, std::move(nonVoters));
    if (started == 0)
    {
        End();
    }
    else if (step == Step::Voting)
    {
        voteId = started;
    }
}

void LocationTravelManager::OnVoteResult(VoteResult result, double now)
{
    if (step != Step::Voting)
    {
        return;
    }
    if (result != VoteResult::Passed)
    {
        askAgainTime = now + AskAgainSeconds;
        End();
        return;
    }
    step = Step::Idle;
    scheduler->RunNextFrame([this, current = generation] { Fire(current); });
}

// The vote has passed: the trigger's script runs again, and this time goes on through its prompt.
void LocationTravelManager::Fire(std::uint32_t current)
{
    if (current != generation)
    {
        return;
    }
    if (settings.togetherAtGate && !AreAllAtExit(ReadPlayers()))
    {
        Log::Write("location travel: a player left the exit as the vote passed: nobody moves");
        askAgainTime = lastNow + AskAgainSeconds;
        return;
    }
    if (EngineTrigger* const trigger = EngineTrigger::Find(triggerId))
    {
        Log::Write("location travel: the vote passed: '{}' runs on", trigger->GetName());
        SceneListener::AnswerNextRun(triggerId, {SceneListener::YesAnswer});
        trigger->Fire();
    }
}

void LocationTravelManager::End()
{
    HideWait();
    step = Step::Idle;
}

void LocationTravelManager::ShowWait(const std::vector<ExitPlayer>& players)
{
    std::set<PlayerId> present;
    for (const ExitPlayer& player : players)
    {
        if (zone.GetDistance(player.position) <= settings.radius)
        {
            present.insert(player.id);
        }
    }
    const auto presentCount = static_cast<std::uint8_t>(present.size());
    const auto totalCount = static_cast<std::uint8_t>(players.size());
    for (auto shown = shownWaits.begin(); shown != shownWaits.end();)
    {
        if (present.contains(shown->first))
        {
            ++shown;
        }
        else
        {
            session->SendLocationExitWait(shown->first, 0, 0);
            shown = shownWaits.erase(shown);
        }
    }
    for (const PlayerId playerId : present)
    {
        const auto wait = std::make_pair(presentCount, totalCount);
        if (const auto shown = shownWaits.find(playerId); shown == shownWaits.end() || shown->second != wait)
        {
            session->SendLocationExitWait(playerId, presentCount, totalCount);
            shownWaits[playerId] = wait;
        }
    }
}

void LocationTravelManager::HideWait()
{
    for (const auto& [playerId, wait] : shownWaits)
    {
        session->SendLocationExitWait(playerId, 0, 0);
    }
    shownWaits.clear();
}

void LocationTravelManager::ReadZones()
{
    zonesRead = true;
    const std::vector<EngineLocation*> locations = GetLocations();
    std::set<std::string, std::less<>> exitNames;
    for (const EngineLocation* const location : locations)
    {
        if (const std::string_view exitName = location->GetExitLocationName(); !exitName.empty())
        {
            exitNames.emplace(exitName);
        }
    }
    for (const EngineLocation* const location : locations)
    {
        if (!location->GetPassageAddress().empty() || exitNames.contains(location->GetName()))
        {
            if (const std::optional<ExitZone> exit = ReadZone(*location))
            {
                zones.push_back(*exit);
            }
        }
    }
    Log::Write("location travel: {} exit(s) in this level", zones.size());
}

bool LocationTravelManager::IsInExitZone(const Vector3& place)
{
    if (!zonesRead)
    {
        ReadZones();
    }
    return std::ranges::any_of(zones, [&place](const ExitZone& exit) { return exit.GetDistance(place) <= ZoneMargin; });
}

void LocationTravelManager::Forget()
{
    ++generation;
    step = Step::Idle;
    shownWaits.clear();
    voterIds.clear();
    zones.clear();
    zonesRead = false;
    promptEndTried = false;
    promptEndInstalled = false;
    askAgainTime = 0.0;
}
