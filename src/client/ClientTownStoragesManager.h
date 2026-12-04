// ClientTownStoragesManager.h
//
// A client's storages (TownStoragesManager): its towns fill nothing themselves (EngineGame::
// SetTownStoragesFilledByGame(false) before it loads the server's level); the server's town is mirrored (Apply): a copy
// of each server object is made (by prototype, with its affixes, its condition, a truck's parts and health) and put at
// its place, a copy still there is kept, anything else in the storages goes (what its player sold until the server's
// copy comes). Copies are made only from the server's data; a client never makes a truck for sale of its own.
// The windows that show a storage (a shop page's views) make their cells anew after each mirror, so none names a copy
// that went. Nothing is mirrored while an item is dragged (the dragged cell and the views name the storages' objects
// and items): the town is mirrored when the drag ends. The object the open exchange window trades stays until the
// window closes (the window shows that very object); then it goes, unless the window's deal took it.

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/TownStoragesManager.h"
#include "network/packets/SceneEventPackets.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

class ClientTownStoragesManager final : public TownStoragesManager
{
public:
    explicit ClientTownStoragesManager(ClientSession& session) : TownStoragesManager(session) {}

    // A part of a server's town's storages (TownStorages); the last one mirrors the town.
    void Apply(const SceneEvents::TownStorages& sceneEvent);
    // The server's object a copy in this game's storages was made of (also after the player bought it, until the
    // server's town comes again); nothing for another object.
    std::optional<std::int32_t> FindServerObjectId(std::int32_t objectId) const;
    // The storage object the own truck's open exchange window trades (the truck for sale, a cabin or basket);
    // -1: the window closed (game thread).
    void SetTradedObject(std::int32_t objectId);

    void ForgetAll() override;

private:
    void UpdateRole() override;
    // the town's storages become copies of the server's items
    void Mirror(const std::string& townName, const std::vector<SceneStorageItem>& serverItems);
    // A new object of item's prototype, belong, affixes and condition (a truck: its parts and health) put into the
    // town's storage of that kind (ByPrototype: where the workshop sorts it) at item's place (or the first free one);
    // its id, or nothing when it cannot be made or put there (then it is removed again).
    static std::optional<std::int32_t> PutIntoStorage(EngineTown& town, const SceneStorageItem& item,
                                                      EngineTown::StorageKind kind);
    // the town's storages' views made anew (never during a drag: no mirror runs then)
    static void RefreshViews(EngineTown& town);
    // the window closed: the object it traded, which a mirror kept for it, goes if it still lies in a storage
    void RemoveHeldObject();

    std::map<std::string, std::vector<SceneStorageItem>> receiving;  // by town: the parts so far
    std::map<std::string, std::map<std::int32_t, std::int32_t>> copies;  // by town: server id -> own copy
    std::map<std::string, std::vector<SceneStorageItem>> waiting;  // by town: came during a drag, mirrored after it
    std::int32_t tradedObjectId = -1;  // SetTradedObject
    std::int32_t heldObjectId = -1;    // the traded object a mirror kept, none of the server's
    std::string heldTownName;          // ... in that town's storages
};
