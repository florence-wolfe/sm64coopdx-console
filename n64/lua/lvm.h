/*
** $Id: lvm.h,v 2.41.1.1 2017/04/19 17:20:42 roberto Exp $
** Lua virtual machine
** See Copyright Notice in lua.h
*/

#ifndef lvm_h
#define lvm_h


#include "ldo.h"
#include "lobject.h"
#include "ltm.h"


#if !defined(LUA_NOCVTN2S)
#define cvt2str(o)	ttisnumber(o)
#else
#define cvt2str(o)	0	/* no conversion from numbers to strings */
#endif


#if !defined(LUA_NOCVTS2N)
#define cvt2num(o)	ttisstring(o)
#else
#define cvt2num(o)	0	/* no conversion from strings to numbers */
#endif


/*
** You can define LUA_FLOORN2I if you want to convert floats to integers
** by flooring them (instead of raising an error if they are not
** integral values)
*/
#if !defined(LUA_FLOORN2I)
#define LUA_FLOORN2I		0
#endif


#define tonumber(o,n) \
	(ttisfloat(o) ? (*(n) = fltvalue(o), 1) : luaV_tonumber_(o,n))

#define tointeger(o,i) \
    (ttisinteger(o) ? (*(i) = ivalue(o), 1) : luaV_tointeger(o,i,LUA_FLOORN2I))

#define intop(op,v1,v2) l_castU2S(l_castS2U(v1) op l_castS2U(v2))

#define luaV_rawequalobj(t1,t2)		luaV_equalobj(NULL,t1,t2)


/*
** fast track for 'gettable': if 't' is a table and 't[k]' is not nil,
** return 1 with 'slot' pointing to 't[k]' (final result).  Otherwise,
** return 0 (meaning it will have to check metamethod) with 'slot'
** pointing to a nil 't[k]' (if 't' is a table) or NULL (otherwise).
** 'f' is the raw get function to use.
*/
#define luaV_fastget(L,t,k,slot,f) \
  (!ttistable(t)  \
   ? (slot = NULL, 0)  /* not a table; 'slot' is NULL and result is 0 */  \
   : (slot = f(hvalue(t), k),  /* else, do raw access */  \
      !ttisnil(slot)))  /* result not nil? */

/*
** standard implementation for 'gettable'
*/
#define luaV_gettable(L,t,k,v) { const TValue *slot; \
  if (luaV_fastget(L,t,k,slot,luaH_get)) { setobj2s(L, v, slot); } \
  else luaV_finishget(L,t,k,v,slot); }


/*
** Fast track for set table. If 't' is a table and 't[k]' is not nil,
** call GC barrier, do a raw 't[k]=v', and return true; otherwise,
** return false with 'slot' equal to NULL (if 't' is not a table) or
** 'nil'. (This is needed by 'luaV_finishget'.) Note that, if the macro
** returns true, there is no need to 'invalidateTMcache', because the
** call is not creating a new entry.
*/
#define luaV_fastset(L,t,k,slot,f,v) \
  (!ttistable(t) \
   ? (slot = NULL, 0) \
   : (slot = f(hvalue(t), k), \
     ttisnil(slot) ? 0 \
     : (luaC_barrierback(L, hvalue(t), v), \
        setobj2t(L, cast(TValue *,slot), v), \
        1)))


#define luaV_settable(L,t,k,v) { const TValue *slot; \
  if (!luaV_fastset(L,t,k,slot,luaH_get,v)) \
    luaV_finishset(L,t,k,v,slot); }



/* the game's objects' fields, read and written with no call where they can
   be (n64/src/lua_fields.c): 0 if not */
#if defined(LUA_AOT) && defined(TARGET_N64)
int n64_lua_field_get (const TValue *t, const TString *key, TValue *val);
int n64_lua_field_set (const TValue *t, const TString *key, const TValue *v);
void n64_lua_fields_clear (void);
/* what coopdx's _G's metatable has for a name it hasn't, the cartridge's, and
   whether that has it (n64/src/lua_globals.c) */
int n64_lua_global (lua_State *L);
LUAI_COLD int n64_lua_global_is (const char *name);
/* a metatable that a mod gives _G, at 2, as the console has it: that metatable
   of coopdx's, with the mod's in AOT_THEIRS, whose '__index' comes after */
#define AOT_THEIRS	1
void n64_lua_global_metatable (lua_State *L);
/* coopdx's sync tables (gGlobalSyncTable, gPlayerSyncTable[i], n64/src/
   lua_fields.c): their metatables' functions, whose reads are of the table
   in their field '_table' */
extern struct n64_LuaSyncTables {
  const void *index, *readonly_index, *newindex;
  TString *table;  /* "_table" */
} gN64LuaSyncTables;
#define luai_objectfield(f,t,key,v) \
  (ttisfulluserdata(t) && ttisshrstring(key) && f(t, tsvalue(key), v))
#else
#define luai_objectfield(f,t,key,v)	0
#define n64_lua_fields_clear()	((void)0)
#endif
/* compiled functions run often are kept in RAM (n64/src/lua_code.c), from
   the code of 'aot': each one's first run in a frame, and one freed */
#if defined(LUA_AOT) && defined(TARGET_N64)
extern unsigned short gN64LuaFrame;
void n64_lua_code_ran (Proto *p);
void n64_lua_code_forget (Proto *p);
#define luai_ran(p)	{ if ((p)->aotframe != gN64LuaFrame) n64_lua_code_ran(p); }
lua_AotFunction n64_lua_code_home (Proto *p);
/* one that only draws (n64/src/draws.c): what it drew is drawn again, and it
   isn't run; or it's run, and what it draws noted; or just run */
enum { N64_DRAWS_RUN, N64_DRAWS_DRAWN, N64_DRAWS_NOTED };
int n64_draws_again (CallInfo *ci, Proto *p);
void n64_draws_done (lua_State *L, Proto *p);
extern TValue *gN64LuaPrelude;  /* coopdx's own Lua's strings, as its functions have them */
#else
#define n64_lua_code_forget(p)	((void)0)
#define luai_ran(p)	((void)0)
#endif
#if defined(N64_PAGES)  /* n64/src/paging.c */
void n64_pages_called (const void *function);
#else
#define n64_pages_called(f)	((void)0)
#endif

LUAI_FUNC int luaV_equalobj (lua_State *L, const TValue *t1, const TValue *t2);
LUAI_FUNC int luaV_lessthan (lua_State *L, const TValue *l, const TValue *r);
LUAI_FUNC int luaV_lessequal (lua_State *L, const TValue *l, const TValue *r);
LUAI_FUNC int luaV_tonumber_ (const TValue *obj, lua_Number *n);
LUAI_FUNC int luaV_tointeger (const TValue *obj, lua_Integer *p, int mode);
LUAI_FUNC void luaV_finishget (lua_State *L, const TValue *t, TValue *key,
                               StkId val, const TValue *slot);
LUAI_FUNC void luaV_finishset (lua_State *L, const TValue *t, TValue *key,
                               StkId val, const TValue *slot);
LUAI_FUNC void luaV_finishOp (lua_State *L);
LUAI_FUNC void luaV_execute (lua_State *L);
LUAI_FUNC void luaV_concat (lua_State *L, int total);
LUAI_FUNC lua_Integer luaV_div (lua_State *L, lua_Integer x, lua_Integer y);
LUAI_FUNC lua_Integer luaV_mod (lua_State *L, lua_Integer x, lua_Integer y);
LUAI_FUNC lua_Integer luaV_shiftl (lua_Integer x, lua_Integer y);
LUAI_FUNC void luaV_objlen (lua_State *L, StkId ra, const TValue *rb);
#if defined(LUA_AOT)
LUAI_FUNC void luaV_forprep (lua_State *L, StkId ra);
LUAI_FUNC void luaV_closure (lua_State *L, LClosure *cl, int bx, StkId base,
                             StkId ra);
LUAI_FUNC void luaV_vararg (lua_State *L, CallInfo *ci, int a, int b);
LUAI_FUNC void luaV_setlist (lua_State *L, CallInfo *ci, StkId ra, int n,
                             int c);
LUAI_FUNC void luaV_aotget (lua_State *L, const TValue *t, TValue *key,
                            StkId val);
LUAI_FUNC void luaV_aotgetstr (lua_State *L, const TValue *t, TString *s,
                               StkId val);
LUAI_FUNC void luaV_aotgetint (lua_State *L, const TValue *t, lua_Integer i,
                               StkId val);
LUAI_FUNC void luaV_aotset (lua_State *L, const TValue *t, TValue *key,
                            StkId val);
LUAI_FUNC void luaV_aotsetstr (lua_State *L, const TValue *t, TString *s,
                               StkId val);
LUAI_FUNC void luaV_aotsetint (lua_State *L, const TValue *t, lua_Integer i,
                               StkId val);
LUAI_FUNC void luaV_aotself (lua_State *L, StkId ra, StkId rb, TString *key);
#define aotbinary(name)	LUAI_FUNC void name (lua_State *L, StkId ra, \
                                       const TValue *rb, const TValue *rc)
aotbinary(luaV_aotadd);
aotbinary(luaV_aotsub);
aotbinary(luaV_aotmul);
aotbinary(luaV_aotmod);
aotbinary(luaV_aotidiv);
aotbinary(luaV_aotdiv);
aotbinary(luaV_aotpow);
aotbinary(luaV_aotband);
aotbinary(luaV_aotbor);
aotbinary(luaV_aotbxor);
aotbinary(luaV_aotshl);
aotbinary(luaV_aotshr);
LUAI_FUNC void luaV_aotunm (lua_State *L, StkId ra, const TValue *rb);
LUAI_FUNC void luaV_aotbnot (lua_State *L, StkId ra, const TValue *rb);
LUAI_FUNC void luaV_aotnewtable (lua_State *L, StkId ra, unsigned int nasize,
                                 unsigned int nhsize);
LUAI_FUNC void luaV_aotnumbers (lua_State *L, StkId ra, const unsigned short *n);
LUAI_FUNC void luaV_aotliteral (lua_State *L, StkId ra, TString **strs,
                                const unsigned short *n);
LUAI_FUNC void luaV_aotrecord (lua_State *L, StkId ra, int lsize, int lastfree);
LUAI_FUNC void luaV_aotput (lua_State *L, const TValue *t, int at, TString *s,
                            const TValue *val);
LUAI_FUNC void luaV_aotconcat (lua_State *L, int a, int b, int c);
LUAI_FUNC int luaV_aotforloop (lua_State *L, StkId ra);
LUAI_FUNC void luaV_aottforcall (lua_State *L, StkId ra, int c);
/* lbaselib.c's 'next', what its 'ipairs' gives, 'pairs' and 'ipairs' */
LUAI_FUNC int luaB_next (lua_State *L);
LUAI_FUNC int luaB_ipairsaux (lua_State *L);
LUAI_FUNC int luaB_pairs (lua_State *L);
LUAI_FUNC int luaB_ipairs (lua_State *L);
LUAI_FUNC int luaV_aotload (lua_State *L, const char *protos, size_t size,
                            const lua_AotFunction *functions, int count,
                            const char *texts, const unsigned int *lengths,
                            int nstrings, int nglobals,
                            const lua_AotTyped *typed, const char *name);
LUAI_FUNC void luaV_aotdraws (lua_State *L, const lua_AotDraws *draws, int count);
LUAI_FUNC const lua_AotDraws *luaV_aotdrawsof (const Proto *p);
LUAI_FUNC void luaV_aotglobal (lua_State *L, const TValue *t, TString **name,
                               StkId val);
/* the typed forms' (laot.h) */
LUAI_FUNC void luaV_aotstart (lua_State *L, LClosure *cl);
LUAI_FUNC int luaV_aotready (lua_State *L);
LUAI_FUNC void luaV_aotfound (lua_State *L);
LUAI_FUNC void luaV_aotbail (lua_State *L, CallInfo *ci, int pc);
LUAI_FUNC void luaV_aotunready (lua_State *L, CallInfo *ci, int pc);
LUAI_FUNC StkId luaV_aotcall (lua_State *L, StkId ra, int b, int results);
LUAI_FUNC const TValue *luaV_aotindex (lua_State *L, const TValue *t,
                                       TString *s, StkId to);
LUAI_FUNC const TValue *luaV_aotindexint (lua_State *L, const TValue *t,
                                          int i, StkId to);
LUAI_FUNC const TValue *luaV_aotindexkey (lua_State *L, const TValue *t,
                                          TValue *key, StkId to);
LUAI_FUNC int luaV_aoteqint (const TValue *o, int i);
LUAI_FUNC int luaV_aoteqnum (const TValue *o, lua_Number n);
LUAI_FUNC int luaV_aotnumber (const TValue *o, lua_Number *n);
LUAI_FUNC int luaV_aotinteger (const TValue *o, int *i);
/* the game's objects (on the console, n64/src/lua_fields.c): the address of
   the one 'o' is, if it's one of kind 'lot' and there still, else NULL; and
   Lua's object of one (nil: NULL) */
LUAI_FUNC void *luaV_aotobject (const TValue *o, int lot);
LUAI_FUNC void luaV_aotpushobject (lua_State *L, StkId to, void *p, int lot);
/* what its functions take: a texture as coopdx's have one (NULL: it's none),
   a table's or an object's x, y and z (0: it hasn't those), and them back */
LUAI_FUNC void *luaV_aottexture (const TValue *o);
LUAI_FUNC int luaV_aotvec (const TValue *o, float *v);
LUAI_FUNC void luaV_aotvecback (const TValue *o, const float *v);
LUAI_FUNC int luaV_aotlength (const TValue *o);
LUAI_FUNC int luaV_aotinsert (lua_State *L, const TValue *t, const TValue *v);
/* what the console has of n64/tools/lua_known.txt (made by lua_known.py) */
extern const void *const gN64LuaNatives[];
extern const unsigned int gN64LuaNativeCount, gN64LuaKnown;
/* whether global 'name', which has 'v' (nil: it isn't in Lua's tables yet),
   is coopdx's own, as 'g' has it (n64/src/lua_globals.c) */
LUAI_FUNC LUAI_COLD int luaV_aotcoopdxs (const TValue *v, const char *name,
                               const lua_AotGranted *g);
/* what isn't as it's taken for, in the tests' log */
#if defined(N64_AUTOPLAY)
int printf (const char *format, ...);
#define luai_aotrefused(name)	printf("lua: %s isn't what it was taken for\n", name)
#elif !defined(luai_aotrefused)
#define luai_aotrefused(name)	((void)0)
#endif
/* the function's other form is the one that's run from now on (n64/src/
   lua_code.c) */
LUAI_FUNC void luaV_aotgiveup (Proto *p, lua_AotFunction other,
                               unsigned int size);
#endif

#endif
