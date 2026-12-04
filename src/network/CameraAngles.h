// CameraAngles.h - where a player's camera looks (EngineGame::GetCameraAngles): the guns aim
// along it when nothing is under the crosshair. A client sends its own with its states, the host
// keeps it with the player's truck (co-op save) and sends it back with the place (Spawn), so the
// aim is where it was after a rejoin or a loaded save.

#pragma once

struct CameraAngles
{
    float yaw = 0.0f;    // radians, -pi..pi
    float pitch = 0.0f;  // radians
    bool known = false;  // false: not read (yet) / not saved

    bool operator==(const CameraAngles&) const = default;
};
