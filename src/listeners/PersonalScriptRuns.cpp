// PersonalScriptRuns.cpp

#include "listeners/PersonalScriptRuns.h"

#include "logging/Log.h"
#include "objects/EngineTrigger.h"

#include <utility>

void PersonalScriptRuns::SetPlayerMainReader(PlayerMainReader reader)
{
    const std::lock_guard lock(mutex);
    playerMainReader = std::move(reader);
}

void PersonalScriptRuns::SetMoneyWriter(std::function<void(int playerId, std::int32_t money)> writer)
{
    const std::lock_guard lock(mutex);
    moneyWriter = std::move(writer);
}

void PersonalScriptRuns::SetVariablesSwap(std::function<void(int playerId, bool start)> swap)
{
    const std::lock_guard lock(mutex);
    variablesSwap = std::move(swap);
}

bool PersonalScriptRuns::RunFor(int triggerObjectId, int playerId, std::vector<std::int8_t> messageBoxAnswers)
{
    EngineTrigger* const trigger = EngineTrigger::Find(triggerObjectId);
    if (trigger == nullptr)
    {
        return false;
    }
    {
        const std::lock_guard lock(mutex);
        if (!requests.emplace(triggerObjectId, Request{playerId, std::move(messageBoxAnswers), static_cast<int>(trigger->GetState())})
                 .second)
        {
            return false;  // one player's run at a time: the next one after this update
        }
    }
    trigger->Fire();
    return true;
}

std::optional<PersonalScriptRuns::Request> PersonalScriptRuns::Take(int triggerObjectId)
{
    const std::lock_guard lock(mutex);
    auto request = requests.extract(triggerObjectId);
    return request ? std::optional<Request>(std::move(request.mapped())) : std::nullopt;
}

void PersonalScriptRuns::Begin(RunningScript& running, std::string_view triggerName)
{
    PlayerMainReader reader;
    std::function<void(int, bool)> swap;
    {
        const std::lock_guard lock(mutex);
        reader = playerMainReader;
        swap = variablesSwap;
    }
    const std::optional<PlayerMain> main = reader ? reader(running.personalPlayer) : std::nullopt;
    if (main)
    {
        running.mainPlayer = std::make_unique<MainPlayerBorrower>(main->truckId, main->money);
    }
    if (running.mainPlayer == nullptr || !running.mainPlayer->IsBorrowed())
    {
        running.mainPlayer.reset();
        Log::Write("scene: '{}' runs for player {} without its truck and money", triggerName, running.personalPlayer);
    }
    if (swap)
    {
        swap(running.personalPlayer, true);
        running.variablesSwapped = true;
    }
}

std::int32_t PersonalScriptRuns::End(RunningScript& running, bool paused)
{
    const std::int32_t money = running.mainPlayer != nullptr ? running.mainPlayer->GetMoney() : -1;
    running.mainPlayer.reset();  // the game's player truck and money as before the run
    std::function<void(int, std::int32_t)> writer;
    std::function<void(int, bool)> swap;
    {
        const std::lock_guard lock(mutex);
        writer = moneyWriter;
        swap = variablesSwap;
    }
    if (running.variablesSwapped && swap)
    {
        swap(running.personalPlayer, false);
    }
    running.variablesSwapped = false;
    if (EngineTrigger* const trigger = running.stateBefore ? EngineTrigger::Find(running.triggerObjectId) : nullptr)
    {
        // the level's trigger as before the run (its update set it waiting): the player's own state is in its context
        // (ServerPersonalTriggers); a resume leaves the level's trigger alone
        trigger->SetState(static_cast<EngineTrigger::State>(*running.stateBefore));
    }
    if (paused)
    {
        running.stateBefore.reset();
        if (money >= 0 && writer)
        {
            writer(running.personalPlayer, money);
        }
    }
    return money;
}

void PersonalScriptRuns::Forget()
{
    const std::lock_guard lock(mutex);
    requests.clear();
}
