// StaticAutoGunsManager.cpp

#include "multiplayer/StaticAutoGunsManager.h"

#include "logging/Log.h"
#include "multiplayer/Session.h"
#include "objects/EngineStaticAutoGun.h"

namespace
{
    // a turret without a name of its own on a named barricade: after its barricade's name
    constexpr const char* BarricadeTurretSuffix = "/turret";
}

bool StaticAutoGunsManager::Start()
{
    listener.SetControlling([this] { return IsControlling(); });
    if (!listener.Start())
    {
        Log::Write("turrets: not synchronized (their events are not available): each game's turrets are its own");
        return false;
    }
    return true;
}

// Its own name: a level's turret's, or a barricade's "<barricade>_Child<n>" - the game names a barricade's objects
// by their place in its prefab (gamedata\gameobjects\prefabs.xml ObjInfos), so each of a barricade's turrets (e.g.
// barricade7_GwG holds two) has its own, and every game makes the server's barricades under their names.
std::string StaticAutoGunsManager::MakeKey(const EngineStaticAutoGun& turret)
{
    if (!turret.GetName().empty())
    {
        return std::string(turret.GetName());
    }
    if (const EngineObject* const parent = EngineObject::Find(turret.GetParentId());
        parent != nullptr && !parent->GetName().empty())
    {
        return std::string(parent->GetName()) + BarricadeTurretSuffix;
    }
    return std::string();
}

void StaticAutoGunsManager::Update(const WorldVehiclesManager& worldVehicles, const VehiclesManager& players, float step,
                                   double now)
{
    if (listener.TakeLevelLoaded())
    {
        ForgetAll();  // before the new level's turrets: they came after its load began
    }
    for (const int objectId : listener.TakeCreated())
    {
        EngineStaticAutoGun* const turret = EngineStaticAutoGun::Find(objectId);
        const std::string key = turret != nullptr ? MakeKey(*turret) : std::string();
        if (key.empty())
        {
            Log::Write("turrets: turret {} has no name and no named barricade: not synchronized", objectId);
            continue;
        }
        TakeCreated(objectId, *turret, key);
    }
    for (const int objectId : listener.TakeRemoved())
    {
        TakeRemoved(objectId);
    }
    gunAims = listener.TakeGunAims();
    if (!session.IsStarted())
    {
        listener.TakeChanged();
        return;
    }
    UpdateRole(worldVehicles, players, step, now);
}
