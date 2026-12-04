// ClientPlayerControls.cpp

#include "client/ClientPlayerControls.h"

#include "EngineProtocolApi.h"
#include "multiplayer/objects/WrappedPlayerVehicle.h"
#include "logging/Log.h"
#include "objects/EngineGame.h"
#include "objects/EngineTown.h"
#include "objects/PlayerVehicleControl.h"

void ClientPlayerControls::OnSessionChanged()
{
    if (!session.IsStarted() || !session.IsConnected())
    {
        ApplyOwn(0);  // a game of its own (no server to give the control back)
    }
}

void ClientPlayerControls::Apply(const std::vector<ScenePlayerControl>& received)
{
    std::uint8_t reasons = 0;
    for (const ScenePlayerControl& player : received)
    {
        if (player.playerId == session.GetLocalPlayerId())
        {
            reasons = player.reasons;
        }
    }
    ApplyOwn(reasons);
}

void ClientPlayerControls::SetOwnTruckWaiting(bool waiting)
{
    ownTruckWaiting = waiting;
    ApplyOwn(receivedReasons);
}

void ClientPlayerControls::SetOwnWindowOpen(bool open)
{
    ownWindowOpen = open;
    ApplyOwn(receivedReasons);
}

void ClientPlayerControls::SetOwnCutscene(bool playing)
{
    ownCutscene = playing;
    ApplyOwn(receivedReasons);
}

void ClientPlayerControls::ApplyOwn(std::uint8_t reasons)
{
    receivedReasons = reasons;
    if (ownTruckWaiting)
    {
        reasons |= OwnTruckWaiting;
    }
    // alone the game pauses behind its windows itself
    if (ownWindowOpen && session.IsStarted() && session.IsConnected())
    {
        reasons |= OwnWindowOpen;
    }
    if (ownCutscene && session.IsStarted() && session.IsConnected())
    {
        reasons |= OwnCutscene;
    }
    if (ownApplied && reasons == ownReasons)
    {
        return;
    }
    const std::uint8_t before = ownApplied ? ownReasons : 0;
    ownReasons = reasons;
    ownApplied = true;
    if (((before ^ reasons) & Ghost) != 0 && ownGhostHandler)
    {
        ownGhostHandler((reasons & Ghost) != 0);
    }
    const bool noControl = (reasons & (NoControlReasons | OwnTruckWaiting)) != 0;
    const bool braking = (reasons & OwnWindowOpen) != 0;
    int actions = noControl ? AllActions : (reasons & Ghost) != 0 ? GhostActions : 0;
    if (braking)
    {
        // keys held or pressed behind the window
        actions |= EngineProtocolPlayerAction_Drive | EngineProtocolPlayerAction_Fire;
    }
    if ((reasons & OwnCutscene) != 0)
    {
        actions |= EngineProtocolPlayerAction_Fire;
    }
    if (!PlayerVehicleControl::SetActionsBlocked(actions))
    {
        Log::Write("controls: this player's control of its truck cannot be taken away here");
        return;
    }
    // after the block, which releases the held driving keys (the hand brake among them)
    if (braking != ((before & OwnWindowOpen) != 0) && !PlayerVehicleControl::SetHandBrakeHeld(braking))
    {
        Log::Write("controls: the hand brake cannot be {} here", braking ? "held" : "let go");
    }
    if (braking && (before & OwnWindowOpen) == 0 && !noControl)
    {
        // the hand brake alone lets a moving truck roll on (the world goes on behind the window in co-op): it stops
        // at once, as a game alone stops behind it, and the held hand brake keeps it there
        WrappedPlayerVehicle::Find().StopInPlace();
    }
    if (noControl && (before & (NoControlReasons | OwnTruckWaiting)) == 0)
    {
        // it stays where its player left it (its player cannot save it): held keys are
        // released above, the truck stops at once
        WrappedPlayerVehicle::Find().StopInPlace();
    }
    if (!noControl && (before & (NoControlReasons | OwnTruckWaiting)) != 0)
    {
        // the HUD's horn icon follows the truck only while its player controls it (the towns turn
        // it off for a player-controlled vehicle leaving): a truck replaced or moved meanwhile (a
        // loaded game's, its spawn, a teleport) left it as it was
        EngineTown::RefreshNearbyTownIcon(EngineVehicle::Find(EngineGame::GetOwnPlayerVehicleId()));
    }
    if (reasons != 0 || before != 0)
    {
        Log::Write("controls: this player {}", DescribeState(reasons));
    }
}
