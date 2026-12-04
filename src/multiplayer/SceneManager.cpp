// SceneManager.cpp

#include "multiplayer/SceneManager.h"

#include "logging/Log.h"

#include <format>

bool SceneManager::Start()
{
    started = listener.Start();
    if (started && !worldObjects.Start())
    {
        Log::Write("breakable objects NOT synchronized (trees, fences, ... break in every game on their own)");
    }
    if (started && !chests.Start())
    {
        Log::Write("loot chests NOT synchronized (every game drops and keeps its own)");
    }
    if (started && !debris.Start())
    {
        Log::Write("vehicle debris NOT synchronized (every game's vehicles lose their own parts)");
    }
    if (started && !partDamage.Start())
    {
        Log::Write("vehicle part damage NOT synchronized (every game shows its own dents)");
    }
    if (started && !towns.Start())
    {
        Log::Write("town gates NOT synchronized (every game opens its own for its truck)");
    }
    if (started && !shops.Start())
    {
        Log::Write("the towns' wares that change by themselves (a stock regenerating) are NOT sent to the clients");
    }
    if (started && !storages.Start())
    {
        Log::Write("town storages sent only when a truck spawns (their changes are not seen)");
    }
    if (started && !quests.Start())
    {
        Log::Write("quests NOT synchronized (every game takes, completes and fails its own)");
    }
    if (started && !story.Start())
    {
        Log::Write("quest items, npc spoken counts and story variables NOT synchronized (every game keeps its own)");
    }
    if (started && !relations.Start())
    {
        Log::Write("the sides' relationships NOT synchronized (every game keeps its own)");
    }
    StartRole();
    return started;
}

void SceneManager::ForgetAll()
{
    SceneListener::Forget();
    loggedTriggers.clear();
    worldObjects.ForgetAll();
    chests.ForgetAll();
    debris.ForgetAll();
    partDamage.ForgetAll();
    towns.ForgetAll();
    shops.ForgetAll();
    storages.ForgetAll();
    quests.ForgetAll();
    story.ForgetAll();
}

void SceneManager::Update(double now)
{
    if (!started)
    {
        return;
    }
    worldObjects.Update();
    chests.Update(now);
    debris.Update(now);
    partDamage.Update(now);
    towns.Update(now);
    shops.Update(now);
    storages.Update();
    UpdateRole(now);
}

std::string SceneManager::DescribeVehicles(const std::vector<ScriptVehicle>& vehicles, std::string_view what)
{
    std::string description;
    for (const WorldVehiclesListener::ScriptVehicle& vehicle : vehicles)
    {
        description += std::format("{}'{}'", description.empty() ? "" : ", ", vehicle.objectName);
    }
    return description.empty() ? std::string() : std::format(", {} {}", what, description);
}
