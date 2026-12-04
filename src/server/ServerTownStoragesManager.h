// ServerTownStoragesManager.h
//
// The server's storages (TownStoragesManager): a town whose storage an object was put into or taken out of
// (TownStoragesListener: a deal, a copy put there - no storage is read on a timer) goes to the clients whole as scene
// events (SceneManager's stream), and every town's when a client's truck spawns (CollectStorages). Its town deals
// check a client's purchase against these: what it bought must lie in its storage (FindStorageObject, the client naming
// the server's object it bought a copy of) and is taken out of it.
// The towns' own offer (cabins, baskets, guns, gadgets, trucks) is endless: the game lists which storage objects are
// the town's own (EngineTown::IsOwnOffer: what the level's file put there, kept by the saves), and each such object a
// deal takes is replaced by a new one of its prototype, listed in its place (RestockBought). An object a player sold
// into a storage is none of the town's: bought, it is gone.

#pragma once

#include "multiplayer/TownStoragesManager.h"
#include "network/packets/SceneEventPackets.h"
#include "server/ServerSession.h"

#include <optional>
#include <set>
#include <string>
#include <vector>

class ServerTownStoragesManager final : public TownStoragesManager
{
public:
    explicit ServerTownStoragesManager(ServerSession& session) : TownStoragesManager(session), serverSession(session) {}

    // Every town's storages as scene event parts, for a client whose truck spawns.
    static std::vector<SceneEvent> CollectStorages();
    // That town's storages go to the clients again at the next update (a refused deal changed a client's copy in its
    // own game).
    void ResendTown(const std::string& townName) { resend.insert(townName); }
    // An object of that prototype in the town's storage of that kind (ByPrototype: in any of its storages): one of
    // preferredIds when one lies there, else any; none of skippedIds. Nothing when there is none.
    static std::optional<std::int32_t> FindStorageObject(const EngineTown& town, EngineTown::StorageKind kind,
                                                         std::int32_t prototypeId,
                                                         const std::vector<std::int32_t>& preferredIds,
                                                         const std::set<std::int32_t>& skippedIds);

    // A deal took these objects out of the town's storages: each that was the town's own offer is offered again, a
    // new object of its prototype put into the storage the workshop sorts it into, the town's own in its place.
    static void RestockBought(EngineTown& town, const std::vector<std::int32_t>& objectIds);

    void ForgetAll() override;

private:
    void UpdateRole() override;
    void UpdateServer();
    // the town's storages as its game has them now
    static SceneTownStorages ReadTown(const EngineTown& town);

    ServerSession& serverSession;
    std::set<std::string> resend;  // towns sent again at the next update
};
