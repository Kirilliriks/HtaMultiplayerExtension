// RocketLock.h
//
// A player's rocket lock as the host follows it from that player's aim (ShotsManager). The game's
// own lock (hta.exe [vehicle] update-lock) takes the vehicle the cursor rests on for its LockTimeout;
// the cursor off every vehicle, or on the lock itself, ends that hold, and a lock stays until another
// one is taken. The aim reaches the host late and about ten times a second, so the caller asks for a
// shorter hold than the game's, and a gap in the aim shorter than gapSeconds does not end it.

#pragma once

struct RocketLock
{
    int candidate = -1;  // the vehicle the aim rests on (object id; -1: none)
    double held = 0.0;   // ... for this long
    double gap = 0.0;    // the aim off it this long
    int locked = -1;     // held long enough: what the player's rockets may take as their target

    // One step of step seconds: aimed is the vehicle the aim rests on now (-1: none); lockSeconds the
    // hold that takes it.
    void Update(int aimed, double step, double lockSeconds, double gapSeconds)
    {
        if (aimed >= 0 && aimed != locked)
        {
            if (aimed != candidate)
            {
                candidate = aimed;
                held = 0.0;
            }
            held += step;
            gap = 0.0;
            if (held >= lockSeconds)
            {
                locked = aimed;
                candidate = -1;
                held = 0.0;
            }
        }
        else if ((gap += step) > gapSeconds)
        {
            candidate = -1;
            held = 0.0;
        }
    }
};
