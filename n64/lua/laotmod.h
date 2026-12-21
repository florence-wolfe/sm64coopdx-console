/*
** A mod's scripts compiled (the app's convert/lua_c.rs makes this, its
** block's 'mod', n64/src/characters.h's struct N64ModAsset): what it's
** called, and each script's file and the function that loads it, as
** lua_load does.
*/
#ifndef laotmod_h
#define laotmod_h

struct lua_State;

struct laot_Script {
  const char *file;
  int (*load) (struct lua_State *L);
};

struct laot_Mod {
  const char *name;
  const char *description;
  unsigned int count;
  struct laot_Script scripts[];
};

#endif
