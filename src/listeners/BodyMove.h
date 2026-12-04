// BodyMove.h

#pragma once

#include "math/MathTypes.h"

// A watched body's move in an update of the game (a chest, a piece of debris), or its coming to rest.
struct BodyMove
{
    Vector3 position;
    Quaternion rotation;
    Vector3 linearVelocity;
    Vector3 angularVelocity;
    bool moving = true;  // false: it came to rest
};
