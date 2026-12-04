// ServerPlayerControls.h
//
// The server's player controls (PlayerControls): it decides, for every player, why a player does not control its
// truck now, and sends the players without control to the clients as a scene event (PlayerControls: every such player
// and why; SceneManager's stream, in order with the scene scripts) when they change, all of them again when a client
// starts playing (ResendAll). It takes nothing from such a client's states (VehiclesManager: the changed handler): its
// puppet stops at once where it is, is not moved by them and does not fire. A Ghost only: it fires none of its
// puppet's guns and does none of its inventory requests (the ghosts handler: VehiclesManager, InventoryManager).
// The server is no player: while it hosts its input drives nothing (the game's player truck there is the story
// teller's puppet; a click in a shown server window would fire its guns).

#pragma once

#include "multiplayer/PlayerControls.h"
#include "server/ServerSession.h"

#include <functional>
#include <map>
#include <optional>
#include <set>
#include <vector>

class StoryWalker;

class ServerPlayerControls final : public PlayerControls
{
public:
    explicit ServerPlayerControls(ServerSession& session) : PlayerControls(session), serverSession(session) {}

    // The player does not control its truck for this reason (any other reason may still hold), or does again as
    // far as this reason goes.
    void DisableControlByPlayer(PlayerId playerId, Reason reason);
    void EnableControlByPlayer(PlayerId playerId, Reason reason);

    // The walker's shared cutscene, told by tellerId, plays (true) or ended (false).
    void SetCutscene(const StoryWalker& walker, PlayerId tellerId, bool playing);
    // A member of its walker started or ended a talk with an npc.
    void SetTalk(PlayerId speakerId, bool talking);
    // The player's truck is in a town (its entry started) or out again (passed its gate).
    void SetInTown(PlayerId playerId, bool inTown);
    // The server drives that client's truck (a gate's passage), or stops driving it.
    void SetServerDriven(PlayerId playerId, bool driven);
    // Whether the player's truck is still a ghost after a gate's passage.
    void SetGhost(PlayerId playerId, bool ghost);
    // The player's personal cutscene plays in its game (true) or ended: the host takes nothing from its states
    // meanwhile (its truck stays where the cutscene's script put it here). Not sent: its game plays the cutscene, its
    // script drives its truck there.
    void SetPersonalCutscene(PlayerId playerId, bool playing);
    // A client started playing (it gets them all again), a player left (forgotten).
    void ResendAll() { ScheduleSend(); }
    void Forget(PlayerId playerId);
    // handler gets the players without control whenever one loses or gets back its control.
    using ChangedHandler = std::function<void(const std::set<PlayerId>& withoutControl)>;
    void SetChangedHandler(ChangedHandler handler) { changedHandler = std::move(handler); }
    // handler gets the players of the Ghost reason whenever one gets it or loses it.
    void SetGhostsChangedHandler(ChangedHandler handler) { ghostsChangedHandler = std::move(handler); }
    // The player does not control its truck for that reason now.
    bool HasReason(PlayerId playerId, Reason reason) const
    {
        const auto player = withoutControl.find(playerId);
        return player != withoutControl.end() && (player->second & reason) != 0;
    }

    // The players who do not control their trucks now (a Ghost only does).
    std::set<PlayerId> GetPlayersWithoutControl() const;
    // The players of the Ghost reason.
    std::set<PlayerId> GetGhostPlayers() const;

    // While it hosts its input stays off the trucks; without a session the game's own.
    void OnSessionChanged() override;
    void ForgetAll() override;

private:
    void Set(PlayerId playerId, Reason reason, bool disabled);
    std::vector<ScenePlayerControl> Collect() const;
    // the changes go to the clients at the start of the next frame
    void ScheduleSend();
    void Send();
    void BlockInput();

    ServerSession& serverSession;
    std::map<PlayerId, std::uint8_t> withoutControl;        // every such player's reasons (no entry: none)
    std::map<PlayerId, std::vector<PlayerId>> talkMembers;  // a speaker -> the members its talk took
    std::set<PlayerId> personalCutscenes;                   // SetPersonalCutscene
    ChangedHandler changedHandler;
    ChangedHandler ghostsChangedHandler;
    EngineProtocolScheduler::Handle sendTask = 0;
    std::optional<bool> inputBlocked;  // as last applied
};
