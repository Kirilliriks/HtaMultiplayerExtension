// PersonalTriggerContexts.h
//
// Each player's own state of the level's personal triggers (configuration/TriggersMap), so several players
// go through one personal chain at once (Pesht's leave: its question, a timer, a cutscene, the cutscene's end)
// and none through a step it did not reach. The level's triggers are one object each in the host's game, with one
// state: a personal run's activations and deactivations do not change them (SceneListener blocks them) but the
// running player's context here. A trigger no run of the player changed is as the level's (activeInLevel).
//
// A client's game reports each personal trigger it fires, with the game event that fired it. The host runs it
// only when Check says so: the trigger waits in that player's context, it waits for that event, and the event
// could have happened in that player's game:
//   - a time period or frames passed, a cutscene's end or skip: never from a client; the host raises them itself
//     (ServerPersonalTriggers: its timers, the end its player's game tells or the cutscene's longest time);
//   - a moment of a cutscene (a fade, a line, a camera path): only while a cutscene a personal run of that player
//     started plays;
//   - a town's leave question: only while the player's truck is inside that town;
//   - any other event: refused, the host cannot tell it happened.
// Only the standard library: tests/SessionTest.cpp checks it. Game thread.

#pragma once

#include "network/packets/PacketBase.h"

#include <map>
#include <set>
#include <string>
#include <string_view>
#include <utility>

class PersonalTriggerContexts
{
public:
    // What fired a personal trigger in a client's game, as the host checks it.
    enum class Event
    {
        ServerRaised,       // a time period or frames passed, a cutscene's end or skip
        CutsceneMoment,   // a moment of a playing cutscene (a fade, a line, a camera path)
        TownLeave,        // a town's leave question (its leave button)
        Other,
    };
    enum class Verdict
    {
        Run,
        ServerRaised,    // the host raises that event itself
        NotActive,     // it does not wait in this player's context
        NotItsEvent,   // it waits for no such event
        NoCutscene,    // no personal cutscene of this player plays
        NotInTown,     // the player's truck is not inside the event's town
        Unchecked,     // an event the host cannot check
    };

    // A personal run of the player activated (true) or deactivated the trigger: that player's own.
    void SetActive(PlayerId playerId, const std::string& triggerName, bool active)
    {
        overrides[{playerId, triggerName}] = active;
    }
    // A run that is no player's changed the level's trigger: every player's is the level's again.
    void ResetAll(std::string_view triggerName)
    {
        std::erase_if(overrides, [&](const auto& entry) { return entry.first.second == triggerName; });
    }
    // The player's own states (trigger -> active), the level's for the rest.
    std::map<std::string, bool, std::less<>> GetOwnStates(PlayerId playerId) const
    {
        std::map<std::string, bool, std::less<>> states;
        for (const auto& [key, active] : overrides)
        {
            if (key.first == playerId)
            {
                states.emplace(key.second, active);
            }
        }
        return states;
    }
    bool IsActive(PlayerId playerId, const std::string& triggerName, bool activeInLevel) const
    {
        const auto found = overrides.find({playerId, triggerName});
        return found != overrides.end() ? found->second : activeInLevel;
    }

    // A personal run of the player started a cutscene (in its game too), until it ends.
    void StartCutscene(PlayerId playerId) { cutscenes.insert(playerId); }
    void EndCutscene(PlayerId playerId) { cutscenes.erase(playerId); }
    bool IsCutscenePlaying(PlayerId playerId) const { return cutscenes.contains(playerId); }

    // A client's report of the trigger fired by event; listened: the trigger waits for that kind of event (its
    // object eventTown for a town's question); playerTown: the town the player's truck is inside (empty: none).
    Verdict Check(PlayerId playerId, const std::string& triggerName, bool activeInLevel, Event event, bool listened,
                  std::string_view eventTown, std::string_view playerTown) const;

    void ForgetPlayer(PlayerId playerId);
    void ForgetAll()
    {
        overrides.clear();
        cutscenes.clear();
    }

private:
    std::map<std::pair<PlayerId, std::string>, bool, std::less<>> overrides;  // (player, trigger) -> active
    std::set<PlayerId> cutscenes;  // a personal cutscene plays in the player's game
};
