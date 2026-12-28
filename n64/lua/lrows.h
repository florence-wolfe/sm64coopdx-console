/*
** Long lists, packed while nobody looks into them.
** A mod that keeps a record of each frame (a ghost's, a log's) puts a small
** table of numbers in a list, 15 a second: 232 bytes each, which had the
** console's memory full after four minutes. So a list that grows past LEAST
** elements, all tables of plain values, or all plain values, is kept in
** blocks of ROWS, and the collector packs those no one has looked into for a
** cycle, a column at a time: some 15 bytes each. One that's looked into is as
** it was again.
** What a script sees is what Lua's own lists have: a block is packed only
** when the collector has found that nothing but the list has any of its
** tables, so no one can tell that they were gone, or have changed them since
** (and one whose name was told, "table: 0x...", is to have that one).
** And it grows and is searched as the array of 'asize' that Lua would have:
** what '#' and 'pairs' say of a list with holes comes of that, and may not come
** of when the collector ran, which isn't the same on all of a game's consoles.
** (Lua's own arrays are the quickest to look into: a list that's looked into
** all the time goes back to being one.)
*/

#ifndef lrows_h
#define lrows_h

#include "lobject.h"
#include "lstate.h"

#if defined(LUA_AOT)

#define ROWS		32  /* (a power of two) */
#if !defined(ROWS_LEAST)
#define ROWS_LEAST	128  /* how many a list has at least, to be kept so */
#endif

/* how the tables of a block are alike: their parts' sizes, and the names in
   their nodes, each where it is */
typedef struct RowsShape {
  struct RowsShape *next;
  unsigned int sizearray;
  int nodes, lastfree;
  struct {
    Value val;
    short next;
    lu_byte tt;
  } key[1];
} RowsShape;

typedef struct RowsBlock {
  TValue *raw;  /* its elements as they are; NULL: packed, or all nil */
  lu_byte *packed;  /* (with 'raw' too: it's being unpacked, or packed) */
  RowsShape *shape;  /* what's packed: tables, all of this; NULL: plain values */
  unsigned int size;  /* of 'packed' */
  unsigned int looked;  /* the look into any of them that was its last */
  lu_byte marked;  /* the collector's cycle that has marked its elements */
  lu_byte chosen;  /* the one at whose end it's to be packed; 0: none */
  lu_byte rest;  /* cycles till it's tried again: something else is in it */
  lu_byte strings;  /* there are some in 'packed' */
} RowsBlock;

/* what the 'array' of such a list is ('sizearray' 0, and 'strs' says so) */
typedef struct Rows {
  unsigned int n;  /* its elements are 1 to n (the last ones may be nil), */
  unsigned int asize;  /* and nil from there to this, its array's size in Lua */
  unsigned int later;  /* what that's going to be ('luaR_resize'): else, it */
  int size;  /* blocks there's room for */
  RowsBlock *block;
  RowsShape *shapes;
  int blocks;  /* those it has */
  lu_byte *count;  /* the elements of each: ROWS, but of the last... */
  int room;  /* ('count''s own, while they grow) */
  int even;  /* and of those from here on, that some were taken out of */
  int last;  /* the block found last, */
  unsigned int from;  /* and how many elements are before it */
  int hot;  /* cycles in a row in which all of it was looked into */
  unsigned int looks;  /* how many there had been in the last one */
} Rows;

LUAI_DDEC TString *const luaR_is[1];
#define isrows(t)	((t)->strs == (TString **)luaR_is)
#define rowsof(t)	((Rows *)(t)->array)

/* In a table's 'marked': it's never one of these. (A look into a packed block
   takes memory: what the game's own code looks into, in no call that an error
   would end, isn't to need any.) */
#define NEVERBIT	6
#define luaR_never(t)	l_setbit((t)->marked, NEVERBIT)
/* its address has been told: no list it's in is packed with it */
#define TOLDBIT		7
#define luaR_told(t)	l_setbit((t)->marked, TOLDBIT)

/* (All of it is in the cartridge, n64/sm64.ld's LUA_COLD: what the rest of Lua
   looks at itself is whether a table is one of these.) */

/* 't''s array is to have this size: 1 if it's one of these, from now on or yet.
   There's the memory then for what comes from its nodes, which are to be put in
   anew: once there's that for them too, 'later' is its 'asize' */
LUAI_COLD LUAI_FUNC int luaR_resize (lua_State *L, Table *t,
                                     unsigned int asize);
/* its elements counted as 'rehash' does */
LUAI_COLD LUAI_FUNC unsigned int luaR_count (const Table *t,
                                             unsigned int *nums);
/* back to one of Lua's own */
LUAI_COLD LUAI_FUNC void luaR_expand (Table *t);
LUAI_COLD LUAI_FUNC void luaR_free (lua_State *L, Table *t);
/* where element 'key' is; NULL: past its end, or one of a block of nils */
LUAI_COLD LUAI_FUNC TValue *luaR_get (Table *t, lua_Integer key);
/* a new place for one there's none for, of 'asize' at most */
LUAI_COLD LUAI_FUNC TValue *luaR_new (lua_State *L, Table *t, unsigned int key);
/* 'table.remove' of the running function's first argument: element 'pos' taken
   out, of 'size'; 0: the next ones are to be moved, one by one */
LUAI_COLD LUAI_FUNC int luaR_remove (lua_State *L, lua_Integer pos,
                                     lua_Integer size);
/* 'luaH_getn' (all of 'asize': it may go on in the nodes), and 'luaH_next' as
   far as it's in this; 0: 'key' is one of the nodes', or nil, for the first */
LUAI_COLD LUAI_FUNC unsigned int luaR_getn (const Table *t);
LUAI_COLD LUAI_FUNC int luaR_next (lua_State *L, Table *t, StkId key);

/* the collector's (lgc.c), which gives its 'reallymarkobject' */
typedef void (*luaR_Mark) (global_State *g, GCObject *o);
/* what's in a list marked, but for the blocks to be packed at the cycle's end */
LUAI_COLD LUAI_FUNC lu_mem luaR_traverse (global_State *g, Table *h,
                                          luaR_Mark mark);
/* one whose metatable has a '__mode' since, for its values: Lua's own, without
   the tables that are packed, which nothing else has; 0: no memory for that */
LUAI_COLD LUAI_FUNC int luaR_weaken (global_State *g, Table *h);
/* they're packed, and what can't be is marked, and what weak tables have of
   them, once all that's strongly accessible is; 1: once more, when that has
   been traversed */
LUAI_COLD LUAI_FUNC int luaR_pack (global_State *g, luaR_Mark mark);
/* and those that nothing else has a table of have them no more */
LUAI_COLD LUAI_FUNC void luaR_packed (global_State *g, luaR_Mark mark);
/* what's kept for all of them, as their state closes */
LUAI_COLD LUAI_FUNC void luaR_close (lua_State *L);

#endif

#endif
