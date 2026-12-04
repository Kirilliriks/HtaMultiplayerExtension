// TownGateKeeper.h
//
// The host's keeper of the towns with a gate: who drives through a gate and who is inside.
//  - The trucks waiting for their turn at each gate: a truck's entry (from the town letting it in to
//    the end of its entry drive) or exit (from leaving the town's window to passing the gate) that
//    cannot start yet. Entries and exits wait in one queue, in the order they asked (fair: no kind
//    goes first); TownsManager says when the next one (of a kind) starts.
//  - The trucks inside, in the order they entered: every game shows only the last one that entered
//    and is still inside, the others are hidden (not drawn, no collisions, no damage); during a
//    passage that one is hidden too (the entry and exit drives cross the town's inner area).
// TownsManager asks it and does the passages (the gate, the answers, the drives).

#pragma once

#include "server/ServerSession.h"

#include <cstdint>
#include <deque>
#include <map>
#include <optional>
#include <string>
#include <vector>

class TownGateKeeper
{
public:
    // A truck waiting for its turn at a gate.
    struct Waiting
    {
        PlayerId playerId = NetworkProtocol::ServerPlayerId;
        bool leaving = false;          // false: it asks to enter
        std::uint32_t sequence = 0;    // a client's request, answered when its turn comes
    };

    // The player waits for its turn at the town's gate (once: asking again keeps its place).
    void Enqueue(const std::string& townName, Waiting waiting);
    // Someone waits at the town's gate (leaving: only that way; nothing: either way).
    bool HasWaiting(const std::string& townName, std::optional<bool> leaving = std::nullopt) const;
    // The next one at the town's gate (that way), taken out of the queue.
    std::optional<Waiting> TakeNext(const std::string& townName, std::optional<bool> leaving = std::nullopt);
    // The player's wait at the town's gate, taken out of the queue; nothing: it waits there for nothing.
    std::optional<Waiting> Remove(const std::string& townName, PlayerId playerId);
    // Every gate's queue, by town name, in turn order.
    const std::map<std::string, std::deque<Waiting>>& GetQueues() const { return queues; }

    // The player's truck is inside the town (its entry ended) or has left it (its exit started).
    void SetInside(const std::string& townName, PlayerId playerId, bool inside);
    bool IsInside(const std::string& townName, PlayerId playerId) const;

    // The players whose trucks every game hides: every one inside a town but its last one; that
    // one too while the town's gate has a passage (passing(townName)).
    template <typename Passing>
    std::vector<PlayerId> GetHidden(Passing passing) const
    {
        std::vector<PlayerId> hidden;
        for (const auto& [townName, players] : inside)
        {
            const bool all = passing(townName);
            for (std::size_t index = 0; index < players.size(); ++index)
            {
                if (all || index + 1 < players.size())
                {
                    hidden.push_back(players[index]);
                }
            }
        }
        return hidden;
    }

    // A player left the game: it waits and is inside nowhere.
    void Forget(PlayerId playerId);
    void ForgetAll();

private:
    std::map<std::string, std::deque<Waiting>> queues;     // by town name
    std::map<std::string, std::vector<PlayerId>> inside;   // by town name, in entry order
};
