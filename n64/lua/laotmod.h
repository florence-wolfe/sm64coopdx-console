/*
** A mod's scripts compiled (the app's convert/lua_c.rs makes this, its
** block's 'mod', n64/src/characters.h's struct N64ModAsset): what its
** main.lua says of it (NULL: nothing), its folder's name, coopdx's own
** Lua (its functions that are Lua, not C: the same in every mod's), and
** each script's file, in the order coopdx loads them, and the function
** that loads it, as lua_load does. And its textures (the app's
** convert/textures.rs), by their names in strcmp's order; their texels
** are in the cartridge among the mod's assets (n64/src/mod_assets.c).
*/
#ifndef laotmod_h
#define laotmod_h

struct lua_State;

struct laot_Script {
  const char *file;
  int (*load) (struct lua_State *L);
};

/* A texture's size as its mod has it, which scripts are told, and as it's
** here; how its texels are, each cell's of them (a row of cells after
** another), and its place among the assets. */
enum { LAOT_PICTURE, LAOT_MASK, LAOT_MASK4 };  /* a palette of 256 RGBA16
  colors, then a byte a texel; a byte of alpha; 4 bits of it */
struct laot_Texture {
  const char *name;
  unsigned short width, height;
  unsigned short w, h;
  unsigned char kind;
  unsigned char cell_w, cell_h;
  unsigned int at;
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
  const struct laot_Texture *textures;
  unsigned int texture_count;
  unsigned int count;
  struct laot_Script scripts[];
};

#endif
