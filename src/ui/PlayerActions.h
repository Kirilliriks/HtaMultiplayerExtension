// PlayerActions.h
//
// The actions with a player, for the mod's triggers (scripting/ScriptTriggers, game_files\server\scripts\
// server_global.xml): the Lua functions their scripts build the windows with, and the windows' clicks. A click on a
// player's name (the town's players column) raises EP_ME_CLICK_ON_PLAYER_BUTTON with event.player; a trigger on it
// opens the actions window and adds its buttons, so what the window offers is the triggers file's, not the code's:
//
//     actions_window.open(player)                    the actions window for that player (a player id): the player's
//                                                    profile character and name, the buttons added, Close
//                                                    (ui/PlayerActionsWindow)
//     actions_window.buttons.add(trigger, caption)   a button in it, below the ones before (the window grows for
//                                                    them, up to the screen's height): its click closes the window and
//                                                    runs the trigger (by its Name) with event.player the window's player
//     actions_window.close()
//     actions_window.player()                        the player of the actions window shown or about to show, else nil
//     number_window.open(text, ok_caption, trigger)  a number to type: the text line above the field, the OK button's
//                                                    caption, Cancel; OK runs the trigger with event.player the running
//                                                    trigger's and event.value the number, a whole number above 0
//                                                    (ui/NumberInputWindow)
//     transfer_money_window.open(player)             how much of this player's money to give that player, at most what
//                                                    it has; Transfer asks the host to move it (ui/TransferMoneyWindow)
//     players.name(player)                           the player's name ("" when not in the session)
//     texts.get(id), texts.format(id, ...)           the mod's text of id in the player's language, %1s, %2s, ... filled
//     money.transfer(player, amount)                 gives amount of this player's money to that player (the host
//                                                    checks it and moves it); true when asked
//     caravan.leads()                                true when this player leads its caravan
//     caravan.give_leadership(player)                asks the host to make that member the caravan's leader (the host
//                                                    does it only for the leader); true when asked
//
// A caption written "^id^" is the mod's text of id. The windows are the mod's modal dialogs (ui/ModalDialog): a
// script may open one from another's button. The chat's /help window (ui/ChatHelpWindow) is one of them too.

#pragma once

#include "listeners/EngineListener.h"
#include "network/packets/PacketBase.h"
#include "tools/EngineProtocolScheduler.h"
#include "ui/ChatHelpWindow.h"
#include "ui/NumberInputWindow.h"
#include "ui/PlayerActionsWindow.h"
#include "ui/PlayerCard.h"
#include "ui/TransferMoneyWindow.h"

#include <filesystem>
#include <functional>
#include <optional>

class ScriptTriggers;
struct lua_State;

class PlayerActions : public EngineListener
{
public:
    // A player of the session as the windows show one (nothing: not in it).
    using CardFunction = PlayerActionsWindow::CardFunction;
    // Asks the host to give amount of this player's money to playerId; false when not asked (logged).
    using TransferFunction = TransferMoneyWindow::TransferFunction;
    // This player leads its caravan.
    using LeadsFunction = std::function<bool()>;
    // Asks the host to make playerId the caravan's leader; false when not asked.
    using LeadershipFunction = std::function<bool(PlayerId playerId)>;

    // Registers the window command event and the Lua functions' registration with triggers. dataDirectory: the
    // extension's folder (ui\).
    bool Start(const std::filesystem::path& dataDirectory, EngineProtocolScheduler& scheduler, ScriptTriggers& triggers,
               CardFunction cards, TransferFunction transfer, LeadsFunction leads, LeadershipFunction giveLeadership);

    // the chat commands' list (the chat line /help)
    void OpenChatHelp() { chatHelpWindow.Open(); }

private:
    EventResult OnWindowCommand(const WindowCommandEvent& event);

    void RegisterApi();

    static int __fastcall LuaOpenActions(lua_State* luaState);
    static int __fastcall LuaCloseActions(lua_State* luaState);
    static int __fastcall LuaActionsPlayer(lua_State* luaState);
    static int __fastcall LuaAddButton(lua_State* luaState);
    static int __fastcall LuaOpenNumber(lua_State* luaState);
    static int __fastcall LuaOpenTransferMoney(lua_State* luaState);
    static int __fastcall LuaPlayerName(lua_State* luaState);
    static int __fastcall LuaTextGet(lua_State* luaState);
    static int __fastcall LuaTextFormat(lua_State* luaState);
    static int __fastcall LuaTransferMoney(lua_State* luaState);
    static int __fastcall LuaCaravanLeads(lua_State* luaState);
    static int __fastcall LuaGiveLeadership(lua_State* luaState);

    static inline PlayerActions* instance = nullptr;  // the Lua functions' (one co-op mode at a time)

    ScriptTriggers* triggers = nullptr;
    CardFunction cards;
    TransferFunction transfer;
    LeadsFunction leads;
    LeadershipFunction giveLeadership;
    // started in this order: of those opened in one frame, the first here shows first
    PlayerActionsWindow actionsWindow;
    NumberInputWindow numberWindow;
    TransferMoneyWindow transferMoneyWindow;
    ChatHelpWindow chatHelpWindow;
};
