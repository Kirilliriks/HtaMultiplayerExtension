// ClientBossesManager.cpp

#include "client/ClientBossesManager.h"

#include "logging/Log.h"
#include "lua/LuaGame.h"
#include "objects/EngineBoss.h"
#include "objects/EngineObject.h"

#include <algorithm>
#include <format>

void ClientBossesManager::ForgetAll()
{
    BossesManager::ForgetAll();
    physicsCopies.Clear();
    madeCopies.clear();
    heldLoads.clear();
}

// The server's game runs the bosses: a client's would move, aim, fire and make loads and drones of its own.
EventResult ClientBossesManager::OnBossUpdate([[maybe_unused]] BossUpdateEvent& event)
{
    return session.IsConnected() ? EventResult::Block : EventResult::Continue;
}

// What a boss object takes is the server's damage (Apply): this game's own hits would kill it at another time.
EventResult ClientBossesManager::OnBossDamage([[maybe_unused]] const BossDamageEvent& event)
{
    return session.IsConnected() ? EventResult::Block : EventResult::Continue;
}

void ClientBossesManager::UpdateRole(double now)
{
    physicsCopies.ForgetObjects(removed);
    for (const int objectId : removed)
    {
        madeCopies.erase(objectId);
    }
    if (!session.IsConnected())
    {
        return;
    }
    for (const ReceivedPhysicsMove& received : clientSession.TakePhysicsMoves(PhysicsMove::Kind::Boss))
    {
        physicsCopies.Follow(received);
    }
    for (const ReceivedPhysicsMove& received : clientSession.TakePhysicsMoves(PhysicsMove::Kind::BossArm))
    {
        const int copyId = physicsCopies.Find(received.move.serverObjectId);
        EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
        if (copy != nullptr && !static_cast<EngineBoss*>(copy)->TurnArm(received.move.position) && !armTurnFailed)
        {
            armTurnFailed = true;  // once: it fails every update the same way
            Log::Write("bosses: the server's arm of {} could not be turned by {} here", received.move.serverObjectId, copyId);
        }
    }
    physicsCopies.Update(now);
    // after the loads' copies were put where the server's were: a held one goes to the hand of this game's arm, whose
    // animation started when the server's action came, sooner than the server's moves of the load show it
    const float step = lastUpdate >= 0.0 ? static_cast<float>(now - lastUpdate) : 0.0f;
    lastUpdate = now;
    std::erase_if(heldLoads, [this, step](const auto& held)
    {
        const int copyId = physicsCopies.Find(held.first);
        const int loadCopyId = physicsCopies.Find(held.second);
        EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
        if (copy == nullptr)
        {
            return true;
        }
        if (loadCopyId < 0)
        {
            return false;  // its copy is not made yet
        }
        // false: the load's copy is gone (exploded, removed), and the arm holds none
        return !static_cast<EngineBoss*>(copy)->HoldLoad(loadCopyId, step);
    });
}

void ClientBossesManager::Apply(const SceneEvents::BossArmHold& sceneEvent)
{
    if (sceneEvent.serverLoadId >= 0)
    {
        heldLoads[sceneEvent.serverObjectId] = sceneEvent.serverLoadId;  // held from the next update
        return;
    }
    heldLoads.erase(sceneEvent.serverObjectId);
    const int copyId = physicsCopies.Find(sceneEvent.serverObjectId);
    if (EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr)
    {
        static_cast<EngineBoss*>(copy)->HoldLoad(-1, 0.0f);  // thrown: the server's moves take the load on
    }
}

void ClientBossesManager::RemoveCopy(std::int32_t serverObjectId, bool exploded)
{
    const int copyId = physicsCopies.Find(serverObjectId);
    physicsCopies.Remove(serverObjectId);
    const bool made = copyId >= 0 && madeCopies.erase(copyId) != 0;
    EngineObject* const copy = exploded && copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
    if (copy != nullptr && static_cast<EngineBoss*>(copy)->ExplodeLoad())
    {
        return;  // its explosion removes it
    }
    if (exploded)
    {
        Log::Write("bosses: the server's object {} exploded; its copy {} here could not", serverObjectId, copyId);
    }
    if (made)
    {
        LuaGame::GetObjectById(copyId).Remove();
    }
}

void ClientBossesManager::Apply(const SceneEvents::BossObjects& sceneEvent)
{
    for (const SceneBossObject& serverObject : sceneEvent.objects)
    {
        RemoveCopy(serverObject.serverObjectId, serverObject.removed && serverObject.exploded);
        if (serverObject.removed)
        {
            Log::Write("bosses: the server's object {} {}", serverObject.serverObjectId,
                       serverObject.exploded ? "exploded" : "is gone");
            continue;
        }
        int copyId = -1;
        bool made = false;
        if (!serverObject.objectName.empty())
        {
            const LuaGameObject named = LuaGame::GetObjectByName(serverObject.objectName);
            if (!named.IsValid() || !named.GetId(copyId))
            {
                copyId = -1;
            }
        }
        if (copyId < 0)
        {
            const LuaGameObject luaObject = LuaGame::CreateObject(serverObject.prototypeName, "", serverObject.belong);
            made = luaObject.IsValid() && luaObject.GetId(copyId);
        }
        if (copyId < 0)
        {
            Log::Write("bosses: the server's '{}' of '{}' ({}) could not be had here", serverObject.objectName,
                       serverObject.prototypeName, serverObject.serverObjectId);
            continue;
        }
        if (made)
        {
            madeCopies.insert(copyId);
        }
        physicsCopies.Add(serverObject.serverObjectId, copyId, std::format("boss object {}", copyId))
            .Reset(serverObject.position, serverObject.rotation);
        Log::Write("bosses: the server's '{}' of '{}' ({}) is {} here{}", serverObject.objectName,
                   serverObject.prototypeName, serverObject.serverObjectId, copyId, made ? ", made" : "");
    }
}

void ClientBossesManager::Apply(const SceneEvents::BossDamages& sceneEvent)
{
    for (const SceneBossDamage& serverDamage : sceneEvent.damages)
    {
        const int copyId = physicsCopies.Find(serverDamage.serverObjectId);
        EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
        if (copy == nullptr)
        {
            continue;  // gone here already, or never had
        }
        // the sides' objects differ between the games: who did it is not told, as the turrets' copies' damage
        EngineProtocolBossDamage damage{};
        damage.sourceId = -1;
        damage.damagerId = -1;
        damage.amount = serverDamage.amount;
        damage.type = serverDamage.type;
        damage.partName = serverDamage.partName.c_str();
        std::copy(serverDamage.hit.begin(), serverDamage.hit.end(), damage.hit);
        damage.decal = serverDamage.decal;
        if (!static_cast<EngineBoss*>(copy)->ReplayDamage(damage))
        {
            Log::Write("bosses: the server's damage of {} could not be given to {} here", serverDamage.serverObjectId, copyId);
        }
    }
}

void ClientBossesManager::Apply(const SceneEvents::BossActions& sceneEvent)
{
    for (const SceneBossAction& serverAction : sceneEvent.actions)
    {
        const int copyId = physicsCopies.Find(serverAction.serverObjectId);
        EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
        if (copy != nullptr &&
            !static_cast<EngineBoss*>(copy)->PlayAction(serverAction.partName, serverAction.action, serverAction.force))
        {
            Log::Write("bosses: the server's action {} of {}'s '{}' could not be played by {} here", serverAction.action,
                       serverAction.serverObjectId, serverAction.partName, copyId);
        }
    }
}

void ClientBossesManager::Apply(const SceneEvents::BossProgress& sceneEvent)
{
    for (const SceneBossProgress& serverProgress : sceneEvent.progress)
    {
        const int copyId = physicsCopies.Find(serverProgress.serverObjectId);
        EngineObject* const copy = copyId >= 0 ? EngineObject::Find(copyId) : nullptr;
        if (copy == nullptr)
        {
            continue;
        }
        if (!static_cast<EngineBoss*>(copy)->SetProgress(serverProgress.state, serverProgress.explodedLoads))
        {
            Log::Write("bosses: the server's progress of {} could not be given to {} here", serverProgress.serverObjectId,
                       copyId);
        }
        // the copy's logic does not run, so nothing here kills it: it dies as the server's did (its health bar goes, it
        // is no more a target)
        if (serverProgress.dead && !copy->IsDead())
        {
            copy->SetDead();
            Log::Write("bosses: the server's {} died: its copy {} here too", serverProgress.serverObjectId, copyId);
        }
    }
}
