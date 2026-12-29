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
  unsigned int nodes;  /* a character's shape's (n64/src/mod_assets.c): its
    graph nodes' bytes; else 0 */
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

/* an object's path, of one of its levels': the scripts ask for it by its name
** wherever they are, so it's here too */
struct laot_Trajectory {
  const char *name;
  const short *words;
};

/* a sound file, ADPCM: its bytes (none: it's silent here; after them the two samples
** before every 32nd 9 of them: n64/src/mod_sounds.c), its samples, their rate and its
** file's, and its codebook (two predictors of order 2) */
struct laot_Sound {
  const char *name;
  unsigned int at, size, samples, rate, file_rate;
  unsigned int right;  /* a stereo song's right side, as long, this far after its
    left; 0: it has one channel */
  short book[32];
};

/* a sequence (.m64), as its file is */
struct laot_Music {
  const char *name;
  unsigned int at, size;
};

/* One of a Character Select mod's characters, of which some have moves of their
** own ('moves' 1) or animations alone (2), the others being here for the
** scripts (0; n64/src/moves.c): the checksum of its pack, or 0 for one of
** coopdx's own; its name there, or in 'own' which of coopdx's it is (CT_*); and
** its body's and its caps' geo layouts, by whose names the scripts ask for them
** (gCharacters' model ids in their order; NULL: Mario's). */
struct laot_Character {
  unsigned int pack;
  const char *name;
  unsigned char own, moves;
  const char *geos[5];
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
  const struct laot_Trajectory *trajectories;
  unsigned int trajectory_count;
  const struct laot_Sound *sounds;
  unsigned int sound_count;
  const struct laot_Music *music;
  unsigned int music_count;
  int (*select) (struct lua_State *L);  /* a Character Select mod's: that's
    functions (the app's convert/character_select.lua), the same in each */
  const struct laot_Character *characters;
  unsigned int character_count;
  unsigned int count;
  struct laot_Script scripts[];
};

#endif
