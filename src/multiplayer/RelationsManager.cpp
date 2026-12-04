// RelationsManager.cpp

#include "multiplayer/RelationsManager.h"

#include "logging/Log.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineGame.h"

#include <algorithm>
#include <map>
#include <set>
#include <utility>

void RelationsManager::Update()
{
    if (!started)
    {
        return;
    }
    UpdateRole();
}

bool RelationsManager::Start()
{
    started = listener.Start();
    return started;
}
