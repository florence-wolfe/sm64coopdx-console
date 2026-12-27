/*
** $Id: ltable.h,v 2.23.1.2 2018/05/24 19:39:05 roberto Exp $
** Lua tables (hash)
** See Copyright Notice in lua.h
*/

#ifndef ltable_h
#define ltable_h

#include "lobject.h"


#define gnode(t,i)	(&(t)->node[i])
#define gval(n)		(&(n)->i_val)
#if defined(LUA_AOT)

#define gnext(n)	((n)->u.next)

/* a node's key, as a value in 'aux' */
static inline const TValue *nodekey (const Node *n, TValue *aux) {
  aux->value_ = n->u.key_val;
  aux->tt_ = n->u.key_tt;
  return aux;
}
#define keyisshrstr(n,s) \
  ((n)->u.key_tt == ctb(LUA_TSHRSTR) && (n)->u.key_val.gc == obj2gco(s))
#define keyisint(n,k)	((n)->u.key_tt == LUA_TNUMINT && (n)->u.key_val.i == (k))
#define keyisnil(n)	((n)->u.key_tt == LUA_TNIL)
#define setkeynil(n)	((n)->u.key_tt = LUA_TNIL)
#define keyiswhite(n) \
  (((n)->u.key_tt & BIT_ISCOLLECTABLE) && iswhite((n)->u.key_val.gc))
#define setkeydead(n)	((n)->u.key_tt = LUA_TDEADKEY)

#else

#define gnext(n)	((n)->i_key.nk.next)


/* 'const' to avoid wrong writings that can mess up field 'next' */
#define gkey(n)		cast(const TValue*, (&(n)->i_key.tvk))

/*
** writable version of 'gkey'; allows updates to individual fields,
** but not to the whole (which has incompatible type)
*/
#define wgkey(n)		(&(n)->i_key.nk)

#define nodekey(n,aux)	((void)(aux), gkey(n))
#define keyisshrstr(n,s)	(ttisshrstring(gkey(n)) && eqshrstr(tsvalue(gkey(n)), s))
#define keyisint(n,k)	(ttisinteger(gkey(n)) && ivalue(gkey(n)) == (k))
#define keyisnil(n)	ttisnil(gkey(n))
#define setkeynil(n)	setnilvalue(wgkey(n))
#define keyiswhite(n)	valiswhite(gkey(n))
#define setkeydead(n)	setdeadvalue(wgkey(n))

#endif

#if defined(LUA_AOT)
/* a bit of a table's flags past its metamethods': compiled scripts have kept
   where some of its globals are (lvm.c's luaV_aotglobal). Those that move are
   found again, and one that comes in, or gets a value, is where it was looked
   for and there was none: forgetting all of them cost some tenth of a second,
   each script's functions run from the cartridge for it */
#define AOT_KEPT	0x80
#define aotkept(t)	((t)->flags & AOT_KEPT)
/* and one more: other tables' globals are looked for in it when they haven't
   them, their metatables' '__index' */
#define AOT_BEHIND	0x40
#define invalidateTMcache(t)	((t)->flags &= AOT_KEPT | AOT_BEHIND)
/* those of table 't', which goes; all; the name 's''s, which has moved */
LUAI_FUNC void luaV_aotforget (lua_State *L, const Table *t);
LUAI_FUNC void luaV_aotreplaceall (lua_State *L);
LUAI_FUNC void luaV_aotreplace (lua_State *L, const TString *s);
/* 't' has a new place for 'key' ('fresh'), or one that had nil gets a value */
LUAI_FUNC void luaV_aotgets (lua_State *L, const Table *t, const TValue *key,
                             const TValue *slot, int fresh);
/* before 't' has another value for a string: what's kept of what it had */
#define aotwrites(L,t,s,v) \
  { if (((s)->extra & (AOT_TABLE | AOT_GRANTED)) || ttisnil(v)) \
      luaV_aotwrites(L, t, s, v); }
#define aotwritesto(L,t,k,v) \
  { if (ttisshrstring(k) && ttistable(t)) \
      aotwrites(L, hvalue(t), tsvalue(k), v) }
LUAI_FUNC void luaV_aotwrites (lua_State *L, Table *t, TString *s,
                               const TValue *v);
#else
#define invalidateTMcache(t)	((t)->flags = 0)
#define aotwrites(L,t,s,v)	((void)0)
#define aotwritesto(L,t,k,v)	((void)0)
#endif


#if defined(LUA_AOT)
/* the list in the cartridge that a table is still (lobject.h), or NULL */
#define luaH_numbers(t) \
  ((t)->sizearray == 0 ? (const laot_Numbers *)(t)->array : NULL)
LUAI_FUNC void luaH_list (lua_State *L, Table *t, const unsigned short *n,
                                               TString **strs);
/* what's kept of those of constants, as their state closes */
LUAI_FUNC void luaH_forget (lua_State *L);
LUAI_FUNC void luaH_record (lua_State *L, Table *t, int lsize, int lastfree);
#endif


/* true when 't' is using 'dummynode' as its hash part */
#define isdummy(t)		((t)->lastfree == NULL)


/* allocated size for hash nodes */
#define allocsizenode(t)	(isdummy(t) ? 0 : sizenode(t))


/* returns the key, given the value of a table entry */
#define keyfromval(v) \
  (gkey(cast(Node *, cast(char *, (v)) - offsetof(Node, i_val))))


LUAI_FUNC const TValue *luaH_getint (Table *t, lua_Integer key);
LUAI_FUNC void luaH_setint (lua_State *L, Table *t, lua_Integer key,
                                                    TValue *value);
LUAI_FUNC const TValue *luaH_getshortstr (Table *t, TString *key);
LUAI_FUNC const TValue *luaH_getstr (Table *t, TString *key);
LUAI_FUNC const TValue *luaH_get (Table *t, const TValue *key);
LUAI_FUNC TValue *luaH_newkey (lua_State *L, Table *t, const TValue *key);
LUAI_FUNC TValue *luaH_set (lua_State *L, Table *t, const TValue *key);
LUAI_FUNC Table *luaH_new (lua_State *L);
LUAI_FUNC void luaH_resize (lua_State *L, Table *t, unsigned int nasize,
                                                    unsigned int nhsize);
LUAI_FUNC void luaH_resizearray (lua_State *L, Table *t, unsigned int nasize);
#if defined(LUA_AOT)
LUAI_FUNC void luaH_size (lua_State *L, Table *t, unsigned int nasize,
                                                  unsigned int nhsize);
LUAI_FUNC void luaH_copy (lua_State *L, const Table *t, Table *to);
#endif
LUAI_FUNC void luaH_free (lua_State *L, Table *t);
LUAI_FUNC int luaH_next (lua_State *L, Table *t, StkId key);
LUAI_FUNC lua_Unsigned luaH_getn (Table *t);


#if defined(LUA_DEBUG)
LUAI_FUNC Node *luaH_mainposition (const Table *t, const TValue *key);
LUAI_FUNC int luaH_isdummy (const Table *t);
#endif


#endif
