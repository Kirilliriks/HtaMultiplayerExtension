// ScriptTriggers.h
//
// The mod's own triggers: an XML file in the format of a level's triggers.xml (data\maps\<level>), each trigger a
// Name, active, the events it runs on and a Lua script, run in this player's game by the mod, not by the game's
// trigger system:
//
//     <triggers>
//         <trigger Name="ep_mp_ClickOnPlayersListButton" active="1">
//             <event eventid="EP_ME_CLICK_ON_PLAYER_BUTTON" />
//             <script>
//                 actions_window.open(event.player)
//             </script>
//         </trigger>
//     </triggers>
//
// Raise runs every active trigger that has an event of that id (the mod's event ids, EP_ME_...; the game's GE_...
// events are the level's own). Run runs one trigger by its name, active or not (a button's click names the
// trigger it runs). While a script runs the Lua global table "event" tells what it runs for: event.name (the
// trigger's Name), event.player (the player it concerns, a player id) and event.value (a number given with it,
// e.g. what the player typed; nil when there is none), and "trigger" is the running trigger as a level script's
// is: trigger:Activate(), trigger:Deactivate(), trigger:IsActive() (an inactive trigger runs on no event, only by
// its Name). The script runs in the game's Lua: the game's own functions and globals are there too (a change of
// the shared world through them is this game's alone). A script's error is logged and ends only that script.

#pragma once

#include "network/packets/PacketBase.h"

#include <filesystem>
#include <functional>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

struct lua_State;

class ScriptTriggers
{
public:
    // What a trigger runs for (the Lua table "event").
    struct Context
    {
        PlayerId player = NetworkProtocol::UnassignedPlayerId;
        std::optional<double> value;
    };

    // Reads the triggers of newFile (logged: how many, or why none). A missing file has none.
    bool Load(const std::filesystem::path& newFile);
    // The same file again, its triggers as it says now (their active flags too).
    bool Reload() { return Load(std::filesystem::path(file)); }

    // Called before each script runs: the Lua functions the scripts use are registered there (the game may make
    // its Lua globals anew with a level).
    void SetApiRegistration(std::function<void()> registration) { registerApi = std::move(registration); }

    // Every active trigger with this event, in the file's order: how many ran.
    int Raise(std::string_view eventId, const Context& context);
    // The trigger of this name. False: none, or its script failed (logged).
    bool Run(std::string_view triggerName, const Context& context);

    // The context of the script that runs now (null: none runs): a Lua function a script calls reads it.
    const Context* GetRunning() const { return running; }

private:
    struct Trigger
    {
        std::string name;
        bool active = false;
        std::vector<std::string> events;
        std::string script;
    };

    bool RunScript(const Trigger& trigger, const Context& context);
    Trigger* Find(std::string_view triggerName);

    // the Lua methods of "trigger" (its first argument the table, whose name says which)
    static int __fastcall LuaActivate(lua_State* luaState);
    static int __fastcall LuaDeactivate(lua_State* luaState);
    static int __fastcall LuaIsActive(lua_State* luaState);
    static Trigger* FindSelf(lua_State* luaState);

    static inline ScriptTriggers* instance = nullptr;  // the Lua methods' (the one that loaded last)

    std::filesystem::path file;
    std::vector<Trigger> triggers;
    std::function<void()> registerApi;
    const Context* running = nullptr;
};
