// TownShopsManager.cpp

#include "multiplayer/TownShopsManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "objects/EnginePrototype.h"
#include "objects/EngineTown.h"

#include <format>
#include <string>

void TownShopsManager::Update(double now)
{
    UpdateRole(now);
}


