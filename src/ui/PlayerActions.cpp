// PlayerActions.cpp

#include "ui/PlayerActions.h"

#include "EngineProtocol.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"
#include "objects/EngineTexts.h"
#include "objects/EngineWindow.h"
#include "scripting/ScriptTriggers.h"
#include "ui/LayoutWindow.h"

#include <limits>
#include <string>
#include <utility>

namespace
{
    constexpr const char* ButtonsGlobal = "ep_mp_ActionsWindowButtons";  // while actions_window.buttons is made

    std::string ArgumentText(lua_State* luaState, int argumentNumber)
    {
        const LuaValue value = LuaScript::GetArgument(luaState, argumentNumber);
        return value.IsString() ? std::string(value.AsString()) : LuaScript::ToDisplayString(value);
    }

    // a player id argument; UnassignedPlayerId when it is none
    PlayerId ArgumentPlayer(lua_State* luaState, int argumentNumber)
    {
        const LuaValue value = LuaScript::GetArgument(luaState, argumentNumber);
        const double number = value.AsNumber(-1.0);
        return value.IsNumber() && number >= 0.0 && number < NetworkProtocol::UnassignedPlayerId
                   ? static_cast<PlayerId>(number)
                   : NetworkProtocol::UnassignedPlayerId;
    }
}

bool PlayerActions::Start(const std::filesystem::path& dataDirectory, EngineProtocolScheduler& scheduler,
                          ScriptTriggers& newTriggers, CardFunction newCards, TransferFunction newTransfer,
                          LeadsFunction newLeads, LeadershipFunction newGiveLeadership)
{
    triggers = &newTriggers;
    cards = std::move(newCards);
    transfer = std::move(newTransfer);
    leads = std::move(newLeads);
    giveLeadership = std::move(newGiveLeadership);
    instance = this;
    const std::filesystem::path layoutDirectory = LayoutPath(dataDirectory);
    actionsWindow.Start(scheduler, layoutDirectory);
    numberWindow.Start(scheduler, layoutDirectory);
    transferMoneyWindow.Start(scheduler, layoutDirectory);
    chatHelpWindow.Start(scheduler, layoutDirectory);
    actionsWindow.SetFunctions(cards, [this](const std::string& trigger, PlayerId playerId)
                               { triggers->Run(trigger, {playerId, std::nullopt}); });
    transferMoneyWindow.SetTransfer(transfer);
    triggers->SetApiRegistration([this] { RegisterApi(); });
    if (!RegisterListener<&PlayerActions::OnWindowCommand>())
    {
        Log::Write("player actions: the windows' buttons do nothing (the window command event is not available)");
        return false;
    }
    return true;
}

void PlayerActions::RegisterApi()
{
    LuaScript::RegisterNativeTable("actions_window",
                                   {{"open", &LuaOpenActions}, {"close", &LuaCloseActions}, {"player", &LuaActionsPlayer}});
    LuaScript::RegisterNativeTable(ButtonsGlobal, {{"add", &LuaAddButton}});
    LuaScript::SetTableField(LuaScript::GetGlobal("actions_window"), "buttons", LuaScript::GetGlobal(ButtonsGlobal));
    LuaScript::SetGlobal(ButtonsGlobal, LuaValue());
    LuaScript::RegisterNativeTable("number_window", {{"open", &LuaOpenNumber}});
    LuaScript::RegisterNativeTable("transfer_money_window", {{"open", &LuaOpenTransferMoney}});
    LuaScript::RegisterNativeTable("players", {{"name", &LuaPlayerName}});
    LuaScript::RegisterNativeTable("texts", {{"get", &LuaTextGet}, {"format", &LuaTextFormat}});
    LuaScript::RegisterNativeTable("money", {{"transfer", &LuaTransferMoney}});
    LuaScript::RegisterNativeTable("caravan", {{"leads", &LuaCaravanLeads}, {"give_leadership", &LuaGiveLeadership}});
}

EventResult PlayerActions::OnWindowCommand(const WindowCommandEvent& event)
{
    if (event.commandType != EngineWindow::ClickedCommand)
    {
        return EventResult::Continue;
    }
    const auto* const sender = static_cast<const EngineWindow*>(event.window);
    const bool handled = actionsWindow.OnClick(sender, event.commandId) || numberWindow.OnClick(sender, event.commandId) ||
                         transferMoneyWindow.OnClick(sender, event.commandId);
    return handled ? EventResult::Block : EventResult::Continue;
}

int __fastcall PlayerActions::LuaOpenActions(lua_State* luaState)
{
    if (instance != nullptr)
    {
        instance->actionsWindow.OpenFor(ArgumentPlayer(luaState, 1));
    }
    return 0;
}

int __fastcall PlayerActions::LuaCloseActions([[maybe_unused]] lua_State* luaState)
{
    if (instance != nullptr)
    {
        instance->actionsWindow.Close();
    }
    return 0;
}

int __fastcall PlayerActions::LuaActionsPlayer(lua_State* luaState)
{
    if (instance == nullptr || !instance->actionsWindow.IsOpen())
    {
        return LuaScript::ReturnValues(luaState, {LuaValue()});
    }
    return LuaScript::ReturnValues(luaState, {LuaValue(static_cast<int>(instance->actionsWindow.GetPlayer()))});
}

int __fastcall PlayerActions::LuaAddButton(lua_State* luaState)
{
    if (instance != nullptr)
    {
        instance->actionsWindow.AddButton(ArgumentText(luaState, 1), ArgumentText(luaState, 2));
    }
    return 0;
}

int __fastcall PlayerActions::LuaOpenNumber(lua_State* luaState)
{
    if (instance == nullptr)
    {
        return 0;
    }
    const ScriptTriggers::Context* const running = instance->triggers->GetRunning();
    const PlayerId player = running != nullptr ? running->player : NetworkProtocol::UnassignedPlayerId;
    instance->numberWindow.Open(ArgumentText(luaState, 1), ArgumentText(luaState, 2),
                                [trigger = ArgumentText(luaState, 3), player](int value)
                                {
                                    if (instance != nullptr)
                                    {
                                        instance->triggers->Run(trigger, {player, static_cast<double>(value)});
                                    }
                                });
    return 0;
}

int __fastcall PlayerActions::LuaOpenTransferMoney(lua_State* luaState)
{
    if (instance == nullptr)
    {
        return 0;
    }
    const PlayerId player = ArgumentPlayer(luaState, 1);
    const std::optional<PlayerCard> card = instance->cards(player);
    if (!card)
    {
        Log::Write("player actions: player {} is not in the session: no money window", player);
        return 0;
    }
    instance->transferMoneyWindow.OpenFor(player, card->name);
    return 0;
}

int __fastcall PlayerActions::LuaPlayerName(lua_State* luaState)
{
    const std::optional<PlayerCard> card = instance != nullptr ? instance->cards(ArgumentPlayer(luaState, 1)) : std::nullopt;
    return LuaScript::ReturnValues(luaState, {LuaValue(card ? card->name : std::string())});
}

int __fastcall PlayerActions::LuaTextGet(lua_State* luaState)
{
    return LuaScript::ReturnValues(luaState, {LuaValue(EngineTexts::Get(ArgumentText(luaState, 1)))});
}

// texts.format(id, ...): its arguments in place of %1s, %2s, ... (as EngineTexts::Format, any count)
int __fastcall PlayerActions::LuaTextFormat(lua_State* luaState)
{
    std::string text = EngineTexts::Get(ArgumentText(luaState, 1));
    const int count = LuaScript::GetArgumentCount(luaState);
    for (int argument = 2; argument <= count && argument <= 10; ++argument)
    {
        const std::string mark = "%" + std::to_string(argument - 1) + "s";
        const std::string value = ArgumentText(luaState, argument);
        for (std::size_t at = text.find(mark); at != std::string::npos; at = text.find(mark, at + value.size()))
        {
            text.replace(at, mark.size(), value);
        }
    }
    return LuaScript::ReturnValues(luaState, {LuaValue(text)});
}

int __fastcall PlayerActions::LuaTransferMoney(lua_State* luaState)
{
    const double amount = LuaScript::GetArgument(luaState, 2).AsNumber(0.0);
    const bool asked = instance != nullptr && amount >= 1.0 && amount <= std::numeric_limits<int>::max() &&
                       instance->transfer(ArgumentPlayer(luaState, 1), static_cast<int>(amount));
    return LuaScript::ReturnValues(luaState, {LuaValue(asked)});
}

int __fastcall PlayerActions::LuaCaravanLeads(lua_State* luaState)
{
    return LuaScript::ReturnValues(luaState, {LuaValue(instance != nullptr && instance->leads())});
}

int __fastcall PlayerActions::LuaGiveLeadership(lua_State* luaState)
{
    const PlayerId playerId = ArgumentPlayer(luaState, 1);
    const bool asked = instance != nullptr && playerId != NetworkProtocol::UnassignedPlayerId && instance->giveLeadership(playerId);
    return LuaScript::ReturnValues(luaState, {LuaValue(asked)});
}
