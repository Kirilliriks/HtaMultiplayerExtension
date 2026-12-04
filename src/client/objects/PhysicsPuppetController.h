// PhysicsPuppetController.h
//
// A physics object of a client's game that is a copy of the host's - a loot chest, a piece of a
// vehicle's debris, a destroyed vehicle's wreck - where the host's game alone decides where it is:
// this game's physics does not move it. It gets the host's object's poses (position and rotation,
// each at the host's time placed on this game's clock) and every update is put, still and its body
// asleep (EnginePhysicObject::Place), where the host's was DelaySeconds ago - between the two poses
// around that time, so it moves smoothly though the poses come at the host's rate and over the
// network. Once at its last pose it stays there; something of this game that pushes it moves it
// only until the host's next pose (the host's game moves its own by the same push, through the
// player's puppet there).

#pragma once

#include "multiplayer/objects/PuppetController.h"
#include "math/MathTypes.h"

#include <deque>
#include <string>

class PhysicsPuppetController : public PuppetController
{
public:
    // behind the host's newest pose: room for the next one to come (a chest's or a piece's every
    // update of the host's game while it moves, a wreck's 10 times a second)
    static constexpr double DelaySeconds = 0.15;
    static constexpr std::size_t MaximumPoses = 64;

    PhysicsPuppetController(int objectId, std::string logName);

    // This game's object (the object id it was made for).
    int GetObjectId() const { return objectId; }

    // The host's object stood so at time (this game's clock). One not later than the newest
    // taken is dropped (they can arrive out of order).
    void AddPose(double time, const Vector3& position, const Quaternion& rotation);
    // The host's object came to rest so (after every pose taken): it ends there.
    void AddRest(const Vector3& position, const Quaternion& rotation);
    // It is put so at once, without what was coming (a copy just made, the host's place again).
    void Reset(const Vector3& position, const Quaternion& rotation);

    // One update of this game: put where the host's was DelaySeconds ago. False when the object is
    // gone.
    bool Update(double now);

    // Nothing to give back: its body sleeps where it was put, and anything wakes it as any object.
    void Release() override {}

private:
    struct Pose
    {
        double time = 0.0;
        Vector3 position;
        Quaternion rotation;
    };

    static Quaternion Blend(const Quaternion& from, const Quaternion& to, float amount);

    int objectId = -1;
    std::deque<Pose> poses;  // in time order; the first is the latest at or before the shown time
    bool settled = false;    // the last pose is placed: nothing to do until a new one comes
};
