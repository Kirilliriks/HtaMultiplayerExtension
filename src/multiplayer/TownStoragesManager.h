// TownStoragesManager.h
//
// The towns' storages in co-op: what a town's workshops sell besides the wares (EngineTown::
// GetStorage - the trucks for sale, cabins, baskets, guns and gadgets, each an object with its own
// condition, affixes, a truck its parts). The level's file fills them as it loads and a town makes
// random guns for its shop once, so every game had its own. They are the server's (the client sees and buys only
// what the server has): it sends them (ServerTownStoragesManager); a client's towns fill nothing themselves and mirror
// the server's (ClientTownStoragesManager).

#pragma once

#include "listeners/TownStoragesListener.h"
#include "multiplayer/Session.h"
#include "objects/EngineTown.h"

#include <array>
#include <cstdint>
#include <memory>
#include <utility>

class EngineRepository;
class SyncInspector;

class TownStoragesManager
{
public:
    explicit TownStoragesManager(Session& session) : session(session) {}
    virtual ~TownStoragesManager() = default;

    // Listens to objects put into and taken out of repositories. False when it cannot: then the
    // server's storages go to the clients only when a truck spawns.
    bool Start();
    // Once a tick.
    void Update();
    // A level is being loaded, or another session starts.
    virtual void ForgetAll();

    // Counted since the last call, for the status line: the server: storage items sent; a client: copies made, and
    // its own objects removed from its storages.
    unsigned TakeSentCount() { return std::exchange(sentCount, 0); }
    // Told of what this system catches differing from the server's (null: nobody is).
    void SetSyncInspector(std::shared_ptr<SyncInspector> inspector) { syncInspector = std::move(inspector); }

protected:
    static constexpr std::array StorageKinds{EngineTown::StorageKind::Goods, EngineTown::StorageKind::CabinsAndBaskets,
                                             EngineTown::StorageKind::Vehicles, EngineTown::StorageKind::GunsAndGadgets};
    static std::uintptr_t AddressOf(const EngineRepository* repository);

    virtual void UpdateRole() = 0;

    Session& session;
    std::shared_ptr<SyncInspector> syncInspector;
    bool started = false;
    TownStoragesListener listener;
    unsigned sentCount = 0;
};
