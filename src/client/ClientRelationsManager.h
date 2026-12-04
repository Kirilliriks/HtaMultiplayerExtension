// ClientRelationsManager.h
//
// A client's relationships (RelationsManager): while connected its game changes none of its own (RelationsListener
// blocks them); it writes the server's (after the server's scripts before them ran here).

#pragma once

#include "client/ClientSession.h"
#include "multiplayer/RelationsManager.h"
#include "network/packets/SceneEventPackets.h"

class ClientRelationsManager final : public RelationsManager
{
public:
    explicit ClientRelationsManager(ClientSession& session) : RelationsManager(session) {}

    // A Relations scene event of the server's.
    void Apply(const SceneEvents::Relations& sceneEvent);

private:
    void UpdateRole() override;
};
