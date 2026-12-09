// BossesManager.cpp

#include "multiplayer/BossesManager.h"

#include "logging/Log.h"
#include "objects/EngineClass.h"
#include "objects/EngineObject.h"

bool BossesManager::Start()
{
    if (!RegisterListener<&BossesManager::OnBossUpdate>() || !RegisterListener<&BossesManager::OnBossDamage>() ||
        !RegisterListener<&BossesManager::OnBossAction>() || !RegisterListener<&BossesManager::OnBossExplosion>() ||
        !RegisterListener<&BossesManager::OnBossArmTurn>() || !RegisterListener<&BossesManager::OnBossProgress>() ||
        !RegisterListener<&BossesManager::OnBossArmHold>() ||
        !RegisterListener<&BossesManager::OnObjectCreated>() || !RegisterListener<&BossesManager::OnObjectRemoved>())
    {
        UnregisterListeners();
        Log::Write("bosses: not synchronized (their events are not available): each game's bosses are its own");
        return false;
    }
    return true;
}

void BossesManager::Update(double now)
{
    UpdateRole(now);
    created.clear();
    removed.clear();
}

void BossesManager::ForgetAll()
{
    created.clear();
    removed.clear();
}

bool BossesManager::IsSharedBossObject(const EngineObject& object)
{
    for (const EngineClassName* className :
         {&EngineClasses::Boss02, &EngineClasses::Boss03, &EngineClasses::Boss04, &EngineClasses::Boss04Drone,
          &EngineClasses::Boss04Station, &EngineClasses::BossMetalArm, &EngineClasses::BossMetalArmLoad})
    {
        if (object.IsKindOf(*className))
        {
            return true;
        }
    }
    return false;
}
