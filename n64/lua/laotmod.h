/*
** A mod's scripts compiled (the app's convert/lua_c.rs makes this, its
** block's 'mod', n64/src/characters.h's struct N64ModAsset): what its
** main.lua says of it (NULL: nothing), its folder's name, coopdx's own
** Lua (its functions that are Lua, not C: the same in every mod's), and
** each script's file, in the order coopdx loads them, and the function
** that loads it, as lua_load does. And its textures (the app's
** convert/textures.rs), by their names in strcmp's order; their texels
** are in the cartridge among the mod's assets (n64/src/mod_assets.c), as
** its models, its sounds' samples and its music are.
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
enum { LAOT_PICTURE, LAOT_MASK, LAOT_MASK4, LAOT_GAME };  /* a palette of 256 RGBA16
  colors, then a byte a texel; a byte of alpha; 4 bits of it; and the game's own,
  RGBA16, where it's in the game */
struct laot_Texture {
  const char *name;
  unsigned short width, height;
  unsigned short w, h;
  unsigned char kind;
  unsigned char cell_w, cell_h;
  unsigned int at;
};

struct laot_Model {
  const char *name;
  unsigned int at, size, geo;
  unsigned short relocs, imports;
};

/* a display list in a model's block that the scripts name */
struct laot_List {
  const char *name;
  const struct laot_Model *model;
  unsigned int at, length;
};

struct laot_Collision {
  const char *name;
  const short *words;
};

/* a sound file, ADPCM: its bytes (none: it's silent here), its samples and rate, and its
** codebook (two predictors of order 2) */
struct laot_Sound {
  const char *name;
  unsigned int at, size, samples, rate;
  short book[32];
};

/* a sequence (.m64), as its file is */
struct laot_Music {
  const char *name;
  unsigned int at, size;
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
  const struct laot_Model *models;
  unsigned int model_count;
  const struct laot_List *lists;
  unsigned int list_count;
  const struct laot_Collision *collisions;
  unsigned int collision_count;
  const struct laot_Sound *sounds;
  unsigned int sound_count;
  const struct laot_Music *music;
  unsigned int music_count;
  unsigned int count;
  struct laot_Script scripts[];
};

#endif
