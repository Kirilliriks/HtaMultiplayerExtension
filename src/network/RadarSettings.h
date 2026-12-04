// RadarSettings.h
//
// What the radar shows: nav points, vehicles, turrets, the nav points' distances, and how far it
// scans (the level scripts' radar upgrade, SetRadarUpgrade). The same for every player of the
// caravan: the host's scripts set it, the clients take the host's (RadarSettings messages).

#pragma once

struct RadarSettings
{
    bool showNavPoints = true;
    bool showVehicles = false;
    bool showTurrets = false;
    bool showDistances = false;
    float scanRadius = 0.0f;  // metres

    bool operator==(const RadarSettings&) const = default;
};
