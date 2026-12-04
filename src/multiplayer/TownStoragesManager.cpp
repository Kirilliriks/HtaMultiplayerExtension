// TownStoragesManager.cpp

#include "multiplayer/TownStoragesManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "multiplayer/objects/WrappedVehicle.h"
#include "listeners/WorldVehiclesListener.h"
#include "logging/Log.h"
#include "network/ObjectXmlCodec.h"
#include "lua/LuaGame.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineRepository.h"

#include <algorithm>
#include <array>
#include <format>

void TownStoragesManager::ForgetAll()
{
    listener.TakeChanged();
}

void TownStoragesManager::Update()
{
    if (!started)
    {
        return;
    }
    UpdateRole();
}

bool TownStoragesManager::Start()
{
    started = listener.Start();
    return started;
}


std::uintptr_t TownStoragesManager::AddressOf(const EngineRepository* repository)
{
    return repository != nullptr ? repository->GetAddress() : 0;
}
