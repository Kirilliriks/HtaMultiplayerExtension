// DebrisManager.cpp

#include "multiplayer/DebrisManager.h"

#include "debug/DesyncReport.h"
#include "debug/SyncInspector.h"
#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "data/VehiclePrototypes.h"
#include "network/NetworkProtocol.h"
#include "objects/EngineObject.h"
#include "objects/EnginePhysicObject.h"
#include "objects/EngineSceneObject.h"
#include "objects/EngineVehicle.h"

#include <format>
#include <string>
#include <utility>

void DebrisManager::ForgetAll()
{
    listener.TakeLosses();
    listener.TakeMoves();
    listener.TakeRemoved();
}

void DebrisManager::Update(double now)
{
    if (!started)
    {
        return;
    }
    UpdateRole(now);
}

bool DebrisManager::Start()
{
    started = listener.Start();
    return started;
}

void DebrisManager::SetVehicles(ShareVehicleFunction share, FindVehicleFunction find)
{
    shareVehicle = std::move(share);
    findVehicle = std::move(find);
}

std::string DebrisManager::DescribeLoss(const ScenePartLoss& loss)
{
    const std::string part = loss.slotName.empty() ? std::format("wheel {}", loss.wheelIndex)
                                                   : std::format("'{}'", loss.slotName);
    return std::format("{} {}", part, loss.kind == ScenePartLoss::Kind::BlownOff ? "blown off" : "broken off");
}
