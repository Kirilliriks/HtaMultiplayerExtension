// ScriptTriggers.cpp

#include "scripting/ScriptTriggers.h"

#include "configuration/PathText.h"
#include "logging/Log.h"
#include "lua/LuaScript.h"

#include <pugixml.hpp>

#include <algorithm>

namespace
{
    constexpr const char* EventGlobal = "event";
    constexpr const char* TriggerGlobal = "trigger";
    constexpr const char* ChunkGlobal = "ep_mp_TriggerScript";  // the loaded script while it is called
}

bool ScriptTriggers::Load(const std::filesystem::path& newFile)
{
    file = newFile;
    instance = this;
    triggers.clear();
    std::error_code error;
    if (!std::filesystem::exists(file, error))
    {
        Log::Write("scripts: no {}{}: no triggers", PathText(file), error ? " (" + error.message() + ")" : std::string());
        return false;
    }
    pugi::xml_document document;
    // the bytes as they are (windows-1251, as the game's own files): the scripts go to the game's Lua unchanged
    const pugi::xml_parse_result parsed = document.load_file(file.c_str(), pugi::parse_default, pugi::encoding_utf8);
    if (!parsed)
    {
        Log::Write("scripts: {} not read: {} (at byte {})", PathText(file), parsed.description(), parsed.offset);
        return false;
    }
    for (const pugi::xml_node node : document.child("triggers").children("trigger"))
    {
        Trigger trigger;
        trigger.name = node.attribute("Name").as_string();
        trigger.active = node.attribute("active").as_int() != 0;
        for (const pugi::xml_node event : node.children("event"))
        {
            trigger.events.emplace_back(event.attribute("eventid").as_string());
        }
        trigger.script = node.child("script").child_value();
        if (trigger.name.empty())
        {
            Log::Write("scripts: a trigger without a Name in {} skipped", PathText(file));
            continue;
        }
        triggers.push_back(std::move(trigger));
    }
    Log::Write("scripts: {} trigger(s) from {}", triggers.size(), PathText(file));
    return true;
}

int ScriptTriggers::Raise(std::string_view eventId, const Context& context)
{
    int ran = 0;
    for (const Trigger& trigger : triggers)
    {
        if (trigger.active && std::ranges::find(trigger.events, eventId) != trigger.events.end())
        {
            RunScript(trigger, context);
            ++ran;
        }
    }
    if (ran == 0)
    {
        Log::Write("scripts: no trigger runs on {}", eventId);
    }
    return ran;
}

bool ScriptTriggers::Run(std::string_view triggerName, const Context& context)
{
    const Trigger* const trigger = Find(triggerName);
    if (trigger == nullptr)
    {
        Log::Write("scripts: no trigger '{}'", triggerName);
        return false;
    }
    return RunScript(*trigger, context);
}

ScriptTriggers::Trigger* ScriptTriggers::Find(std::string_view triggerName)
{
    const auto trigger = std::ranges::find(triggers, triggerName, &Trigger::name);
    return trigger != triggers.end() ? &*trigger : nullptr;
}

// self: the "trigger" table a script's method is called on (trigger:Deactivate() passes it first)
ScriptTriggers::Trigger* ScriptTriggers::FindSelf(lua_State* luaState)
{
    const LuaValue name = LuaScript::GetField(LuaScript::GetArgument(luaState, 1), "name");
    return instance != nullptr && name.IsString() ? instance->Find(name.AsString()) : nullptr;
}

int __fastcall ScriptTriggers::LuaActivate(lua_State* luaState)
{
    if (Trigger* const trigger = FindSelf(luaState))
    {
        trigger->active = true;
    }
    return 0;
}

int __fastcall ScriptTriggers::LuaDeactivate(lua_State* luaState)
{
    if (Trigger* const trigger = FindSelf(luaState))
    {
        trigger->active = false;
    }
    return 0;
}

int __fastcall ScriptTriggers::LuaIsActive(lua_State* luaState)
{
    const Trigger* const trigger = FindSelf(luaState);
    return LuaScript::ReturnValues(luaState, {LuaValue(trigger != nullptr && trigger->active)});
}

bool ScriptTriggers::RunScript(const Trigger& trigger, const Context& context)
{
    if (!LuaScript::IsAvailable() && !LuaScript::Attach())
    {
        Log::Write("scripts: '{}' not run: the game's Lua is not available", trigger.name);
        return false;
    }
    if (registerApi)
    {
        registerApi();
    }
    const std::vector<LuaValue> loaded =
        LuaScript::CallFunctionWithResults("loadstring", {LuaValue(trigger.script), LuaValue(trigger.name)}, 2);
    if (!LuaScript::LastCallSucceeded() || loaded.empty() || !loaded[0].IsReference())
    {
        Log::Write("scripts: '{}' not loaded: {}", trigger.name,
                   loaded.size() > 1 ? LuaScript::ToDisplayString(loaded[1]) : LuaScript::GetLastError());
        return false;
    }
    // the event and trigger of what ran before (a level script's own "trigger", a script whose call ran this one)
    // come back after
    const LuaValue outerEvent = LuaScript::GetGlobal(EventGlobal);
    const LuaValue outerTrigger = LuaScript::GetGlobal(TriggerGlobal);
    LuaScript::RegisterNativeTable(TriggerGlobal,
                                   {{"Activate", &LuaActivate}, {"Deactivate", &LuaDeactivate}, {"IsActive", &LuaIsActive}});
    LuaScript::SetTableField(LuaScript::GetGlobal(TriggerGlobal), "name", LuaValue(trigger.name));
    const LuaValue event = LuaScript::CreateTable();
    LuaScript::SetTableField(event, "name", LuaValue(trigger.name));
    if (context.player != NetworkProtocol::UnassignedPlayerId)
    {
        LuaScript::SetTableField(event, "player", LuaValue(static_cast<int>(context.player)));
    }
    if (context.value)
    {
        LuaScript::SetTableField(event, "value", LuaValue(*context.value));
    }
    LuaScript::SetGlobal(EventGlobal, event);
    LuaScript::SetGlobal(ChunkGlobal, loaded[0]);
    const Context* const outerRunning = running;
    running = &context;
    LuaScript::CallFunction(ChunkGlobal);
    running = outerRunning;
    const bool succeeded = LuaScript::LastCallSucceeded();
    if (!succeeded)
    {
        Log::Write("scripts: '{}' failed: {}", trigger.name, LuaScript::GetLastError());
    }
    LuaScript::SetGlobal(ChunkGlobal, LuaValue());
    LuaScript::SetGlobal(EventGlobal, outerEvent);
    LuaScript::SetGlobal(TriggerGlobal, outerTrigger);
    return succeeded;
}
