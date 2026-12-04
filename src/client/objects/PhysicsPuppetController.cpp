// PhysicsPuppetController.cpp

#include "client/objects/PhysicsPuppetController.h"

#include "logging/Log.h"
#include "objects/EnginePhysicObject.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <utility>

namespace
{
    // a rest after the last pose: just after it (so it is reached at once, not before the others)
    constexpr double RestAfterSeconds = 0.001;
}

PhysicsPuppetController::PhysicsPuppetController(int objectId, std::string logName)
    : PuppetController(std::move(logName)), objectId(objectId)
{
}

void PhysicsPuppetController::AddPose(double time, const Vector3& position, const Quaternion& rotation)
{
    if (!poses.empty() && time <= poses.back().time)
    {
        return;
    }
    if (poses.size() == 1 && !std::isfinite(poses.front().time))
    {
        poses.front().time = time - DelaySeconds;  // a rest with no time: from it to the new pose over the delay
    }
    poses.push_back({time, position, rotation});
    if (poses.size() > MaximumPoses)
    {
        poses.pop_front();
    }
    settled = false;
}

void PhysicsPuppetController::AddRest(const Vector3& position, const Quaternion& rotation)
{
    // a rest with no time replaces another one: a time-less pose stays the only one held (AddPose gives it a time),
    // as two at minus infinity would blend into NaN
    if (!poses.empty() && !std::isfinite(poses.back().time))
    {
        poses.pop_back();
    }
    const double time = poses.empty() ? -std::numeric_limits<double>::infinity() : poses.back().time + RestAfterSeconds;
    poses.push_back({time, position, rotation});
    if (poses.size() > MaximumPoses)
    {
        poses.pop_front();
    }
    settled = false;
}

void PhysicsPuppetController::Reset(const Vector3& position, const Quaternion& rotation)
{
    poses.clear();
    AddRest(position, rotation);
    // Not left to the next Update: a physics step may come first, and objects made in one tick all
    // lie where the game makes them, inside each other. Their contacts grow with the square of their
    // number, and the solver's matrix lies on the stack (a dozen chests overflow a 4 MB stack).
    const EnginePhysicObject* const object = EnginePhysicObject::Find(objectId);
    settled = object != nullptr && object->Place(position, rotation, true);
    if (!settled)
    {
        Log::Write("{}: not placed when made (no physics body yet), placed by the next update", GetLogName());
    }
}

bool PhysicsPuppetController::Update(double now)
{
    const EnginePhysicObject* const object = EnginePhysicObject::Find(objectId);
    if (object == nullptr)
    {
        return false;
    }
    if (poses.empty() || settled)
    {
        return true;
    }
    const double shown = now - DelaySeconds;
    while (poses.size() >= 2 && poses[1].time <= shown)
    {
        poses.pop_front();
    }
    Pose pose = poses.front();
    if (poses.size() >= 2 && poses[0].time < shown)
    {
        const Pose& to = poses[1];
        const float amount =
            std::clamp(static_cast<float>((shown - pose.time) / (to.time - pose.time)), 0.0f, 1.0f);
        pose.position = pose.position + (to.position - pose.position) * amount;
        pose.rotation = Blend(pose.rotation, to.rotation, amount);
    }
    object->Place(pose.position, pose.rotation, true);
    settled = poses.size() == 1 && poses.front().time <= shown;
    return true;
}

// Between two rotations along the shorter way (their quaternions blended and made unit length
// again): the poses come close together, where this is as good as a spherical blend.
Quaternion PhysicsPuppetController::Blend(const Quaternion& from, const Quaternion& to, float amount)
{
    const float dot = from.x * to.x + from.y * to.y + from.z * to.z + from.w * to.w;
    const float sign = dot < 0.0f ? -1.0f : 1.0f;
    Quaternion blended{from.x + (to.x * sign - from.x) * amount, from.y + (to.y * sign - from.y) * amount,
                       from.z + (to.z * sign - from.z) * amount, from.w + (to.w * sign - from.w) * amount};
    const float length = std::sqrt(blended.x * blended.x + blended.y * blended.y + blended.z * blended.z +
                                   blended.w * blended.w);
    if (length <= 0.0f)
    {
        return to;
    }
    blended.x /= length;
    blended.y /= length;
    blended.z /= length;
    blended.w /= length;
    return blended;
}
