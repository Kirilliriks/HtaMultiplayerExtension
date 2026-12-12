// TriggerZones.cpp

#include "multiplayer/TriggerZones.h"

#include "objects/EngineLocation.h"
#include "objects/EngineTrigger.h"

#include <algorithm>
#include <functional>
#include <optional>
#include <set>

TriggerZones TriggerZones::FindReadyToFire(int truckObjectId, const std::vector<int>& heldTriggers)
{
    const std::vector<int> objectIds = EngineObject::GetAllIds();
    std::set<std::string, std::less<>> locationNames;
    for (const int objectId : objectIds)
    {
        const EngineTrigger* const trigger = EngineTrigger::Find(objectId);
        if (trigger == nullptr || trigger->GetState() == EngineTrigger::State::Deactivated ||
            std::ranges::find(heldTriggers, objectId) != heldTriggers.end())
        {
            continue;
        }
        for (const EngineTrigger::Event& event : trigger->GetEvents())
        {
            if (event.id == EngineTrigger::ObjectEntersLocationEvent && !event.objectName.empty())
            {
                locationNames.emplace(event.objectName);
            }
        }
    }
    TriggerZones result;
    if (locationNames.empty())
    {
        return result;
    }
    for (const int objectId : objectIds)
    {
        const EngineLocation* const location = EngineLocation::Find(objectId);
        if (location == nullptr || !locationNames.contains(location->GetName()) ||
            (truckObjectId >= 0 && location->ContainsObject(truckObjectId)))
        {
            continue;
        }
        const std::optional<Vector3> center = location->GetPosition();
        const float radius = location->GetRadius();
        if (center && radius > 0.0f)
        {
            result.zones.push_back({std::string(location->GetName()), *center, radius});
        }
    }
    return result;
}

std::string_view TriggerZones::FindAt(const Vector3& place) const
{
    for (const Zone& zone : zones)
    {
        if ((place - zone.center).Length() < zone.radius + TruckRadius)
        {
            return zone.locationName;
        }
    }
    return {};
}
