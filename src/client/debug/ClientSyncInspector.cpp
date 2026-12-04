// ClientSyncInspector.cpp

#include "client/debug/ClientSyncInspector.h"

#include "debug/DesyncReport.h"

#include <format>
#include <set>

namespace
{
    // a vehicle's first state waits this long for its appearance before it gets a copy (WorldVehiclesManager),
    // and states may be late: until then a missing copy is no desync
    constexpr double FirstCopySeconds = 5.0;
}

void ClientSyncInspector::UpdateRole(double now)
{
    // the vehicles whose states or look came but no spawn (a spawn the decoder dropped, one never sent): no copy
    std::set<std::int32_t> unspawned;
    for (const auto& [objectId, vehicle] : session.GetWorldVehicles())
    {
        if (!vehicle.spawned && !vehicle.destroyed)
        {
            unspawned.insert(objectId);
            const double since = unspawnedSince.try_emplace(objectId, now).first->second;
            if (now - since >= FirstCopySeconds)
            {
                ReportDesync(DesyncReport::WorldVehicleNotSpawned(objectId, now - since));
            }
        }
    }
    std::erase_if(unspawnedSince, [&unspawned](const auto& entry) { return !unspawned.contains(entry.first); });
}

std::optional<std::string> ClientSyncInspector::ExplainMissingVehicle(const SharedVehicleReference& vehicle) const
{
    if (vehicle.kind == SharedVehicleReference::Kind::Player)
    {
        if (session.IsPlayerDestroyed(static_cast<PlayerId>(vehicle.id)))
        {
            return std::nullopt;
        }
        return "this game has no puppet of that player";
    }
    if (vehicle.kind != SharedVehicleReference::Kind::World)
    {
        return std::nullopt;
    }
    const auto& known = session.GetWorldVehicles();
    const auto found = known.find(vehicle.id);
    if (found == known.end())
    {
        // removed by the host before this game took the news that names it (its game read nothing for a
        // while): it was there, its copy went with the removal
        if (session.IsWorldVehicleRemoved(vehicle.id))
        {
            return std::nullopt;
        }
        return "the host sent no spawn of it";
    }
    if (!found->second.spawned)
    {
        return "the host sent its states or look and no spawn of it";
    }
    const std::string& prototype = found->second.snapshot.vehicle.prototypeName;
    if (found->second.destroyed)
    {
        // first heard of dead (a saved game's wreck): it gets no copy here by design (WorldVehiclesManager), no desync;
        // one that died with a copy keeps it as its wreck
        return std::nullopt;
    }
    const double age = lastNow - found->second.firstStateTime;
    if (age < FirstCopySeconds)
    {
        return std::nullopt;
    }
    return std::format("its state ({}) came {:.0f} s ago, last {:.1f} s ago, and it has no copy", prototype, age,
                       lastNow - found->second.lastStateTime);
}
