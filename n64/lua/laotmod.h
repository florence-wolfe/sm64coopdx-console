/*
** A mod's scripts compiled (the app's convert/lua_c.rs makes this, its
** block's 'mod', n64/src/characters.h's struct N64ModAsset): what its
** main.lua says of it (NULL: nothing), its folder's name, coopdx's own
** Lua (its functions that are Lua, not C: the same in every mod's), and
** each script's file, in the order coopdx loads them, and the function
** that loads it, as lua_load does.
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
  const char *category;
  const char *incompatible;
  const char *path;
  unsigned char pausable;
  unsigned char ignore_warnings;
  int (*prelude) (struct lua_State *L);
  unsigned int count;
  struct laot_Script scripts[];
};

#endif
