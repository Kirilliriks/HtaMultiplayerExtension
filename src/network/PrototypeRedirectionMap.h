// PrototypeRedirectionMap.h
//
// A prototype id is a place in the game's list of prototypes, and the builds' lists differ: the
// Community Patch and Remaster have other vehicle parts than each other and than the Steam builds, and
// every id after a difference is another prototype. A name means the same prototype in every build.
//
// The ids on the network are the host's. The host sends its list when a player joins (PrototypeNames);
// a client whose list differs builds this map from the two lists by name and changes the ids in each
// message at the session's boundary: the messages it receives before anything handles them, the ones it
// sends as they go. The rest of the mod sees only its own game's ids.
//
// A prototype only one of the two games has cannot be redirected. It is logged by name when the map is
// built and again when a message carries it. An id the host sends is dropped with its item; an id this
// game sends becomes an id no prototype of the host's has, which the host refuses and answers.
//
// Game thread, as the session.

#pragma once

#include "network/NetworkProtocol.h"

#include <cstdint>
#include <functional>
#include <optional>
#include <set>
#include <string>
#include <vector>

class PrototypeRedirectionMap
{
public:
    using LogFunction = std::function<void(const std::string& message)>;

    // Both lists in id order. Active only when they differ.
    void Build(std::vector<std::string> serverNames, std::vector<std::string> localNames, LogFunction log);
    void Clear();
    bool IsActive() const { return active; }

    // A received message: its ids become this game's.
    void ToLocal(NetworkProtocol::Message& message);
    // A message to send, with the host's ids; nothing when it carries no id (send it as it is).
    std::optional<NetworkProtocol::Message> ToServer(const NetworkProtocol::Message& message);

private:
    std::int32_t ServerToLocal(std::int32_t hostId);
    std::int32_t LocalToServer(std::int32_t localId);
    void ToServer(NetworkProtocol::TownDeal& deal);

    bool active = false;
    std::vector<std::string> serverNames;
    std::vector<std::string> localNames;
    std::vector<std::int32_t> serverToLocal;  // by the host's id; -1: not in this game
    std::vector<std::int32_t> localToServer;  // by this game's id; -1: not in the host's
    std::set<std::int32_t> loggedServerIds;
    std::set<std::int32_t> loggedLocalIds;
    LogFunction log;
};
