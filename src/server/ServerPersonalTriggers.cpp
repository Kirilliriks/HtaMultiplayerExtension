// ServerPersonalTriggers.cpp

#include "server/ServerPersonalTriggers.h"

#include "configuration/TriggersMap.h"
#include "EngineProtocol.h"
#include "objects/EngineGame.h"
#include "server/CutsceneTime.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "multiplayer/objects/WrappedTrigger.h"
#include "objects/EngineTrigger.h"

#include <algorithm>
#include <vector>

namespace
{
    PersonalTriggerContexts::Event Classify(std::int32_t eventId)
    {
        switch (eventId)
        {
        case EngineTrigger::TimePeriodEvent:
        case EngineTrigger::FramesPassedEvent:
        case EngineTrigger::SkipCinematicEvent:
        case EngineTrigger::EndCinematicEvent:
            return PersonalTriggerContexts::Event::ServerRaised;
        case EngineTrigger::CinematicLineEvent:
        case EngineTrigger::CinematicFlyEvent:
        case EngineTrigger::InCinematicEvent:
        case EngineTrigger::CinematicFadeInEvent:
            return PersonalTriggerContexts::Event::CutsceneMoment;
        case EngineTrigger::TownConditionalClosingEvent:
            return PersonalTriggerContexts::Event::TownLeave;
        default:
            return PersonalTriggerContexts::Event::Other;
        }
    }

    const char* Describe(PersonalTriggerContexts::Verdict verdict)
    {
        switch (verdict)
        {
        case PersonalTriggerContexts::Verdict::Run:
            return "run";
        case PersonalTriggerContexts::Verdict::ServerRaised:
            return "the host raises that event itself";
        case PersonalTriggerContexts::Verdict::NotActive:
            return "it does not wait in this player's context";
        case PersonalTriggerContexts::Verdict::NotItsEvent:
            return "it waits for no such event";
        case PersonalTriggerContexts::Verdict::NoCutscene:
            return "no personal cutscene of this player plays";
        case PersonalTriggerContexts::Verdict::NotInTown:
            return "the player's truck is not inside the event's town";
        case PersonalTriggerContexts::Verdict::Unchecked:
            return "the host cannot check that event";
        }
        return "?";
    }

    // the level's trigger waits (not deactivated): each player's state until a personal run of it changes it
    bool IsActiveInLevel(const EngineTrigger& trigger)
    {
        return trigger.GetState() != EngineTrigger::State::Deactivated;
    }

    // the trigger whose variables the scripts' SetVar / GetVar keep
    const EngineTrigger* FindStoryTrigger()
    {
        const WrappedTrigger story = WrappedTrigger::FindByName(LuaGame::StoryVariablesTrigger);
        return story.IsValid() ? EngineTrigger::Find(story.GetId()) : nullptr;
    }
}

bool ServerPersonalTriggers::Accept(PlayerId playerId, const std::string& triggerName, std::int32_t eventId)
{
    const WrappedTrigger wrapped = WrappedTrigger::FindByName(triggerName);
    const EngineTrigger* const trigger = wrapped.IsValid() ? EngineTrigger::Find(wrapped.GetId()) : nullptr;
    if (trigger == nullptr || !wrapped.IsPersonal())
    {
        Log::Write("scene: player {}'s personal trigger '{}' refused: {}", playerId, triggerName,
                   trigger == nullptr ? "no such trigger here" : "it is not personal here");
        return false;
    }
    const PersonalTriggerContexts::Event event = Classify(eventId);
    std::string eventTown;
    bool listened = false;
    for (const EngineTrigger::Event& waited : trigger->GetEvents())
    {
        if (waited.id == eventId)
        {
            listened = true;
            eventTown = std::string(waited.objectName);
        }
    }
    const std::string playerTown = townInside ? townInside(playerId) : std::string();
    const PersonalTriggerContexts::Verdict verdict =
        contexts.Check(playerId, triggerName, IsActiveInLevel(*trigger), event, listened, eventTown, playerTown);
    if (verdict != PersonalTriggerContexts::Verdict::Run)
    {
        Log::Write("scene: player {}'s personal trigger '{}' (game event {}) refused: {}", playerId, triggerName, eventId,
                   Describe(verdict));
        return false;
    }
    return true;
}

bool ServerPersonalTriggers::AcceptObserved(PlayerId playerId, const std::string& triggerName, std::int32_t eventId)
{
    // a truck inside a town is out of the world (hidden where it stood): its place there fires nothing of the player's
    if (townInside && !townInside(playerId).empty())
    {
        return false;
    }
    const WrappedTrigger wrapped = WrappedTrigger::FindByName(triggerName);
    const EngineTrigger* const trigger = wrapped.IsValid() && wrapped.IsPersonal() ? EngineTrigger::Find(wrapped.GetId()) : nullptr;
    return trigger != nullptr && contexts.IsActive(playerId, triggerName, IsActiveInLevel(*trigger)) &&
           std::ranges::any_of(trigger->GetEvents(), [&](const EngineTrigger::Event& event) { return event.id == eventId; });
}

void ServerPersonalTriggers::SwapVariables(PlayerId playerId, bool start)
{
    const std::vector<std::string>& names = TriggersMap::GetPlayerVariables();
    const EngineTrigger* const story = names.empty() ? nullptr : FindStoryTrigger();
    if (story == nullptr)
    {
        return;
    }
    std::map<std::string, Value> current;
    for (const TriggerVariable& variable : story->GetVariables())
    {
        if (std::ranges::find(names, variable.name) == names.end())
        {
            continue;
        }
        Value& value = current[variable.name];
        value.text = variable.type == TriggerVariable::Type::String;
        value.number = variable.type == TriggerVariable::Type::Id ? static_cast<float>(variable.id) : variable.values[0];
        value.textValue = variable.text;
    }
    const auto set = [](const std::string& name, const Value& value)
    {
        if (!LuaGame::SetStoryVariable(name, value.text ? LuaValue(value.textValue) : LuaValue(value.number)))
        {
            Log::Write("scene: the story variable '{}' cannot be set", name);
        }
    };
    for (const std::string& name : names)
    {
        const auto now = current.find(name);
        if (start)
        {
            // the level's value kept, the player's own in its place (none yet: the level's is the player's too)
            levelValues.erase(name);
            runValues.erase(name);
            if (now != current.end())
            {
                levelValues.emplace(name, now->second);
                runValues.emplace(name, now->second);
            }
            if (const auto own = playerValues.find({playerId, name}); own != playerValues.end())
            {
                set(name, own->second);
                runValues.insert_or_assign(name, own->second);
            }
            continue;
        }
        // the player's own only once a run of it changed it: until then the level's, whatever sets that
        const auto before = runValues.find(name);
        if (now != current.end() && (before == runValues.end() || !(before->second == now->second)))
        {
            playerValues[{playerId, name}] = now->second;
        }
        if (const auto level = levelValues.find(name); level != levelValues.end())
        {
            set(name, level->second);
        }
    }
}

void ServerPersonalTriggers::OnRun(const ScriptRun& run)
{
    const auto playerId = static_cast<PlayerId>(run.personalPlayer);
    if (run.startedCutscene)
    {
        AddCutscene(playerId, run.cutscene);
    }
    else if (!contexts.IsCutscenePlaying(playerId))
    {
        // The run's moves (a truck put at its path's end, maybe on another one) reach the physics in this frame's
        // collision pass, which follows the objects' update the script ran in ([server] update): the ghost ends after
        // it, the next frame, so a truck put on another one stays a ghost until it touches none (and the players'
        // games get the run before the ghost's end).
        scheduler.RunNextFrame([this, playerId]
        {
            if (!contexts.IsCutscenePlaying(playerId) && ghostHandler)
            {
                ghostHandler(playerId, false);
            }
        });
    }
    for (const TriggerActivation& activation : run.personalActivations)
    {
        Log::Write("scene: '{}' {} for player {} (by its '{}')", activation.triggerName,
                   activation.active ? "waits" : "is deactivated", playerId, run.triggerName);
        contexts.SetActive(playerId, activation.triggerName, activation.active);
        StopTimer(playerId, activation.triggerName);  // an activation starts its period again, as the game's
    }
    // the triggers that wait for a time period: the run's own again (its period starts anew), the ones it activated
    std::vector<std::string> timed{run.triggerName};
    for (const TriggerActivation& activation : run.personalActivations)
    {
        timed.push_back(activation.triggerName);
    }
    for (const std::string& triggerName : timed)
    {
        StartTimer(playerId, triggerName);
    }
}

void ServerPersonalTriggers::AddCutscene(PlayerId playerId, const CutsceneCalls& cutscene)
{
    const double seconds = lineReader.GetSeconds(cutscene, CutsceneTime::WaitWhenStopSeconds);
    const auto now = std::chrono::steady_clock::now();
    PlayingCutscene& playing = playingCutscenes[playerId];
    const bool started = !contexts.IsCutscenePlaying(playerId);
    if (started)
    {
        contexts.StartCutscene(playerId);
        playing.number = ++cutsceneNumbers[playerId];
        playing.endsAt = now;
        if (controlsHandler)
        {
            controlsHandler(playerId, true);
        }
    }
    // a later run's items and lines play after the ones before
    playing.endsAt = std::max(playing.endsAt, now) +
                     std::chrono::duration_cast<std::chrono::steady_clock::duration>(std::chrono::duration<double>(seconds));
    scheduler.Cancel(playing.deadline);
    // its length, then the grace for its player's game (its frames, its voices of another language)
    const double wait = std::chrono::duration<double>(playing.endsAt - now).count() + CutsceneTime::GraceSeconds;
    playing.deadline = scheduler.RunAfter(wait, [this, playerId, number = playing.number]
    {
        if (const auto found = playingCutscenes.find(playerId); found != playingCutscenes.end() && found->second.number == number)
        {
            found->second.deadline = 0;  // this task itself
            Log::Write("scene: player {}'s personal cutscene {} did not end in its game in time: the host ends it", playerId,
                       number);
            EndCutscene(playerId, false, true);
        }
    });
    Log::Write("scene: player {}'s personal cutscene {} {} ({} item(s), {} line(s), {:.1f} s): its end waited for {:.1f} s "
               "at most", playerId, playing.number, started ? "starts" : "plays longer", cutscene.items.size(),
               cutscene.lines.size(), seconds, wait);
}

void ServerPersonalTriggers::OnCutsceneEnded(PlayerId playerId, std::uint32_t number, bool skipped)
{
    const auto playing = playingCutscenes.find(playerId);
    if (playing == playingCutscenes.end() || playing->second.number != number)
    {
        Log::Write("scene: player {}'s personal cutscene {} ended in its game: not its playing one here (ended by the "
                   "host already)", playerId, number);
        return;
    }
    EndCutscene(playerId, skipped, false);
}

void ServerPersonalTriggers::EndCutscene(PlayerId playerId, bool skipped, bool byServer)
{
    const auto playing = playingCutscenes.find(playerId);
    if (playing == playingCutscenes.end())
    {
        return;
    }
    const std::uint32_t number = playing->second.number;
    scheduler.Cancel(playing->second.deadline);
    playingCutscenes.erase(playing);
    contexts.EndCutscene(playerId);
    if (controlsHandler)
    {
        controlsHandler(playerId, false);
    }
    if (byServer && endSendHandler)
    {
        endSendHandler(playerId, number);
    }
    // its end in the player's context: what waits for it runs for the player
    const std::int32_t eventId = skipped ? EngineTrigger::SkipCinematicEvent : EngineTrigger::EndCinematicEvent;
    Log::Write("scene: player {}'s personal cutscene {} {}{}", playerId, number, skipped ? "skipped" : "ended",
               byServer ? " (by the host)" : "");
    for (const std::string& triggerName : TriggersMap::GetPersonalTriggers())
    {
        const WrappedTrigger wrapped = WrappedTrigger::FindByName(triggerName);
        const EngineTrigger* const trigger = wrapped.IsValid() ? EngineTrigger::Find(wrapped.GetId()) : nullptr;
        if (trigger != nullptr && contexts.IsActive(playerId, triggerName, IsActiveInLevel(*trigger)) &&
            std::ranges::any_of(trigger->GetEvents(), [eventId](const EngineTrigger::Event& event) { return event.id == eventId; }) &&
            runHandler)
        {
            runHandler(playerId, triggerName);
        }
    }
}

void ServerPersonalTriggers::OnLevelActivation(const std::string& triggerName)
{
    contexts.ResetAll(triggerName);
    std::erase_if(timers,
                  [&](auto& timer)
                  {
                      if (timer.first.second != triggerName)
                      {
                          return false;
                      }
                      scheduler.Cancel(timer.second);
                      return true;
                  });
    Log::Write("scene: personal '{}' changed by a script that is no player's: every player's is the level's", triggerName);
}

void ServerPersonalTriggers::StartTimer(PlayerId playerId, const std::string& triggerName)
{
    const WrappedTrigger wrapped = WrappedTrigger::FindByName(triggerName);
    const EngineTrigger* const trigger = wrapped.IsValid() && wrapped.IsPersonal() ? EngineTrigger::Find(wrapped.GetId()) : nullptr;
    if (trigger == nullptr || timers.contains({playerId, triggerName}) ||
        !contexts.IsActive(playerId, triggerName, IsActiveInLevel(*trigger)) ||
        std::ranges::none_of(trigger->GetEvents(), [](const EngineTrigger::Event& event)
                             { return event.id == EngineTrigger::TimePeriodEvent; }))
    {
        return;
    }
    const float period = trigger->GetTimePeriod();
    timers[{playerId, triggerName}] = scheduler.RunAfter(
        period, [this, playerId, triggerName]
        {
            timers.erase({playerId, triggerName});
            const WrappedTrigger now = WrappedTrigger::FindByName(triggerName);
            const EngineTrigger* const level = now.IsValid() ? EngineTrigger::Find(now.GetId()) : nullptr;
            if (level != nullptr && contexts.IsActive(playerId, triggerName, IsActiveInLevel(*level)) && runHandler)
            {
                runHandler(playerId, triggerName);  // its run's end starts the next period (OnRun)
            }
        });
}

void ServerPersonalTriggers::StopTimer(PlayerId playerId, const std::string& triggerName)
{
    if (const auto timer = timers.find({playerId, triggerName}); timer != timers.end())
    {
        scheduler.Cancel(timer->second);
        timers.erase(timer);
    }
}

SavedPersonalState ServerPersonalTriggers::GetState(PlayerId playerId) const
{
    SavedPersonalState state;
    state.triggers = contexts.GetOwnStates(playerId);
    for (const auto& [key, value] : playerValues)
    {
        if (key.first == playerId)
        {
            state.variables.emplace(key.second, value);
        }
    }
    return state;
}

void ServerPersonalTriggers::Restore(PlayerId playerId, const SavedPersonalState& state)
{
    for (const auto& [triggerName, active] : state.triggers)
    {
        contexts.SetActive(playerId, triggerName, active);
    }
    for (const auto& [name, value] : state.variables)
    {
        playerValues[{playerId, name}] = value;
    }
    for (const auto& [triggerName, active] : state.triggers)
    {
        StartTimer(playerId, triggerName);  // a timed one that waits
    }
    if (!state.triggers.empty() || !state.variables.empty())
    {
        Log::Write("scene: player {}'s own personal state from the co-op save: {} trigger(s), {} variable(s)", playerId,
                   state.triggers.size(), state.variables.size());
    }
}

void ServerPersonalTriggers::ForgetPlayer(PlayerId playerId)
{
    if (const auto playing = playingCutscenes.find(playerId); playing != playingCutscenes.end())
    {
        scheduler.Cancel(playing->second.deadline);
        playingCutscenes.erase(playing);
    }
    cutsceneNumbers.erase(playerId);
    contexts.ForgetPlayer(playerId);
    std::erase_if(playerValues, [&](const auto& value) { return value.first.first == playerId; });
    std::erase_if(timers,
                  [&](auto& timer)
                  {
                      if (timer.first.first != playerId)
                      {
                          return false;
                      }
                      scheduler.Cancel(timer.second);
                      return true;
                  });
}

void ServerPersonalTriggers::ForgetAll()
{
    for (auto& [playerId, playing] : playingCutscenes)
    {
        scheduler.Cancel(playing.deadline);
    }
    playingCutscenes.clear();
    cutsceneNumbers.clear();
    contexts.ForgetAll();
    playerValues.clear();
    levelValues.clear();
    runValues.clear();
    for (auto& [key, handle] : timers)
    {
        scheduler.Cancel(handle);
    }
    timers.clear();
}
