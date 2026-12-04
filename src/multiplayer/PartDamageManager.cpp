// PartDamageManager.cpp

#include "multiplayer/PartDamageManager.h"

#include "data/VehiclePrototypes.h"
#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineObject.h"
#include "objects/EngineVehicle.h"

#include <algorithm>
#include <cstddef>
#include <iterator>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
    // a little below the maximum is still whole (the game's own float steps)
    constexpr float WholeTolerance = 0.001f;
}

void PartDamageManager::ForgetAll()
{
    listener.TakeChanged();
    listener.TakeVehiclesShown();
    listener.TakeHits();
}

void PartDamageManager::Update(double now)
{
    if (!started)
    {
        return;
    }
    lastNow = now;
    UpdateRole();
}

bool PartDamageManager::Start()
{
    started = listener.Start();
    return started;
}

void PartDamageManager::SetVehicles(ShareVehicleFunction share, FindVehicleFunction find)
{
    shareVehicle = std::move(share);
    findVehicle = std::move(find);
}

// Every slot the vehicle has a part on: its health (not the chassis') and its model's groups.
std::vector<PartDamageManager::ReadPart> PartDamageManager::ReadParts(const EngineVehicle& vehicle)
{
    std::vector<ReadPart> parts;
    for (const std::string& slotName : VehiclePrototypes::GetPartSlotNames())
    {
        const std::optional<EngineVehicle::PartHealth> health =
            slotName != VehiclePrototypes::ChassisSlot ? vehicle.GetPartHealth(slotName) : std::nullopt;
        const std::optional<std::vector<EngineVehicle::PartGroup>> groups = vehicle.GetPartGroups(slotName);
        if (!health && !groups)
        {
            continue;  // no part there (or no model to show its damage)
        }
        ReadPart& part = parts.emplace_back();
        part.damage.slotName = slotName;
        if (health)
        {
            part.damage.health = std::max(health->health, 0.0f);
            part.damaged = health->health < health->maximum - WholeTolerance;
        }
        if (groups)
        {
            for (const EngineVehicle::PartGroup& group : *groups)
            {
                if (part.damage.groups.size() == NetworkProtocol::MaximumPartGroups)
                {
                    break;
                }
                part.damage.groups.push_back({std::max(group.health, 0.0f),
                                              static_cast<std::uint8_t>(std::clamp(group.state, 0, 0xFF))});
                part.damaged = part.damaged || group.health < group.maximum - WholeTolerance;
            }
        }
    }
    return parts;
}
