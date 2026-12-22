/* coopdx's Lua's errors and warnings (src/pc/lua/smlua.h's LOG_LUA) in the console's log. */
#pragma once
#include <stdbool.h>

/* `kind`, then the rest as printf has it, once: a hook that fails does so each frame. FALSE: said before (or a lot has
 * been). Each is counted (gN64LuaErrors), for the tests. */
bool n64_lua_log(const char *kind, const char *format, ...) __attribute__((format(printf, 2, 3)));
extern unsigned int gN64LuaErrors;
