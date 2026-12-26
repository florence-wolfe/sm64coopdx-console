#!/usr/bin/env python3
"""lua_hook_events.py INL OUT: coopdx's calls of its Lua mods' hooked functions (INL, src/pc/lua/smlua_hook_events_autogen.inl)
as the console has them: a function pushed as it is and a player's MarioState as Lua has it (n64/src/lua_hooks.c), where
coopdx looks for each by its number or its name, six lookups in Lua's tables before each of some 50 calls a frame; an
event's calls protected from their errors together (n64/lua/ldo.c's luaD_callsbegin), not each by itself; and a character's
own (n64/src/moves.c) called for the players who are it only: the event's (for one of two players', either's), else the
console's own."""
import re
import sys

text = open(sys.argv[1]).read()
text, functions = re.subn(r"lua_rawgeti\(L, LUA_REGISTRYINDEX, hook->reference\[i\]\);", "n64_lua_push_function(L, hook->function[i], hook->reference[i]);", text)
text, marios = re.subn(
    r'lua_getglobal\(L, "gMarioStates"\);\s*lua_pushinteger\(L, (\w+)->playerIndex\);\s*lua_gettable\(L, -2\);\s*lua_remove\(L, -2\);',
    r"n64_lua_push_mario(L, \1->playerIndex);", text)
LOOP = "    for (int i = 0; i < hook->count; i++) {\n"
CALL = re.compile(r"if \(0 != smlua_call_hook\(L, (\d+), (\d+), 0, hook->mod\[i\], hook->modFile\[i\]\)\) \{\n\s+(LOG_LUA\([^\n]*\);)\n\s+continue;\n\s+\}")


def together(m):
    head, body = m[1], m[2]
    before, loop, after = body.partition(LOOP)
    call = CALL.search(after)
    if not call or after.count("smlua_call_hook(") != 1:
        sys.exit(f"lua_hook_events.py: {head} isn't as the others")
    after = after.replace(call[0], f"n64_lua_call_in(L, &calls, {call[1]}, {call[2]}, hook->mod[i], hook->modFile[i]);")
    after = re.sub(r"\breturn (true|false|hookResult);", r"N64_LUA_CALLS_END(\1);", after)
    # (what an error in one comes back to: `i` and what's been found so far are where a call leaves them)
    before = before.replace("bool hookResult = false;", "volatile bool hookResult = false;")
    players = re.findall(r"struct MarioState \*(\w+)", head)
    own = " && ".join(f"!N64_HOOK_IS_FOR(hook, i, {p}->playerIndex)" for p in players) or "!N64_HOOK_IS_FOR(hook, i, 0)"
    first = "gN64LuaHooksFrom" if "HOOK_ON_MODS_LOADED" in head else "0"
    start = (f"    if (hook->count == 0) {{ return false; }}\n    N64_LUA_CALLS_BEGIN({first}, {call[3]})\n    for (; i < hook->count; i++) {{\n"
             f"        if ({own}) {{ continue; }}\n")
    return head + before + start + after + "\n}\n"


text, events = re.subn(r"^(bool smlua_call_event_hooks_\w+\([^\n]*\) \{\n)(.*?)\n\}\n", together, text, flags=re.S | re.M)
if functions == 0 or marios == 0 or events == 0:
    sys.exit(f"lua_hook_events.py: {sys.argv[1]} isn't as it was: its hooks are looked for in vain")
open(sys.argv[2], "w").write(text)
