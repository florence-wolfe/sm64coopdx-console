/* N64_AUTOPLAY_DO=lua's programs (n64/src/autoplay.c), made C by the app: build/lua_test/lua_test.c. */
#pragma once
struct lua_State;
struct LuaTest {
    int (*load)(struct lua_State *L);
    const char *prints;
};
extern const struct LuaTest gN64LuaTests[];
extern const int gN64LuaTestCount;
