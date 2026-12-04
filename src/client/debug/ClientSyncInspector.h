// ClientSyncInspector.h - a client's SyncInspector: besides the reports, it checks the copies of the server's world
// vehicles (a vehicle whose states or look came but no spawn gets no copy) and tells why this game has no copy of a
// vehicle a report names (ExplainMissingVehicle), from what its ClientSession knows of them.

#pragma once

#include "client/ClientSession.h"
#include "debug/SyncInspector.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

class ClientSyncInspector final : public SyncInspector
{
public:
    explicit ClientSyncInspector(const ClientSession& session) : session(session) {}

    std::optional<std::string> ExplainMissingVehicle(const SharedVehicleReference& vehicle) const override;

private:
    void UpdateRole(double now) override;

    const ClientSession& session;
    std::map<std::int32_t, double> unspawnedSince;  // a world vehicle known without its spawn -> since
};
