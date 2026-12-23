/*
** What Lua functions compiled to C use (the app's convert/lua_c.rs makes
** them: each instruction as 'luaV_execute' did it, lvm.c): Lua's
** internals and that loop's macros.
*/

#ifndef laot_h
#define laot_h

#include "lprefix.h"

#include "lua.h"

#include "ldebug.h"
#include "ldo.h"
#include "lfunc.h"
#include "lgc.h"
#include "lobject.h"
#include "lopcodes.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "ltm.h"
#include "lvm.h"


/* a float constant, exactly: its bits */
static inline lua_Number luaV_aotfloat (unsigned long long bits) {
  union { unsigned long long u; lua_Number n; } x;
  x.u = bits;
  return x.n;
}


#define Protect(x)	{ {x;}; base = ci->u.l.base; }

/*
** What compiled code calls of the runtime: from a mod's pack, through a
** table of jumps to them (laottable.c) at LAOT_TABLE, the same in every
** version of the game (n64/sm64.ld), so that its code is the same
** wherever each is. Packs keep their code: only add to its end.
*/
#define LAOT_FUNCTIONS(X) \
  X(luaV_aotload) \
  X(luaD_call) \
  X(luaD_poscall) \
  X(luaV_aotgetstr) \
  X(luaV_aotgetint) \
  X(luaV_aotget) \
  X(luaV_aotsetstr) \
  X(luaV_aotsetint) \
  X(luaV_aotset) \
  X(luaV_aotself) \
  X(luaV_aotadd) \
  X(luaV_aotsub) \
  X(luaV_aotmul) \
  X(luaV_aotdiv) \
  X(luaV_aotmod) \
  X(luaV_aotidiv) \
  X(luaV_aotpow) \
  X(luaV_aotband) \
  X(luaV_aotbor) \
  X(luaV_aotbxor) \
  X(luaV_aotshl) \
  X(luaV_aotshr) \
  X(luaV_aotunm) \
  X(luaV_aotbnot) \
  X(luaV_aotnewtable) \
  X(luaV_aotconcat) \
  X(luaV_aotforloop) \
  X(luaV_aottforcall) \
  X(luaV_forprep) \
  X(luaV_closure) \
  X(luaV_vararg) \
  X(luaV_setlist) \
  X(luaV_objlen) \
  X(luaV_equalobj) \
  X(luaV_lessthan) \
  X(luaV_lessequal) \
  X(luaF_close) \
  X(luaC_upvalbarrier_) \
  X(luaV_aotglobal) \
  X(luaV_aotdraws)

#if defined(LAOT_PACK)  /* compiled for a pack */
#include "laottable.h"
#define LAOT_INDEX(f)	laot_i_##f,
enum { LAOT_FUNCTIONS(LAOT_INDEX) laot_count };
#define laot_f(f)	(*(__typeof__(&f))(LAOT_TABLE + 8 * laot_i_##f))
#define luaV_aotload	laot_f(luaV_aotload)
#define luaD_call	laot_f(luaD_call)
#define luaD_poscall	laot_f(luaD_poscall)
#define luaV_aotgetstr	laot_f(luaV_aotgetstr)
#define luaV_aotgetint	laot_f(luaV_aotgetint)
#define luaV_aotget	laot_f(luaV_aotget)
#define luaV_aotsetstr	laot_f(luaV_aotsetstr)
#define luaV_aotsetint	laot_f(luaV_aotsetint)
#define luaV_aotset	laot_f(luaV_aotset)
#define luaV_aotself	laot_f(luaV_aotself)
#define luaV_aotadd	laot_f(luaV_aotadd)
#define luaV_aotsub	laot_f(luaV_aotsub)
#define luaV_aotmul	laot_f(luaV_aotmul)
#define luaV_aotdiv	laot_f(luaV_aotdiv)
#define luaV_aotmod	laot_f(luaV_aotmod)
#define luaV_aotidiv	laot_f(luaV_aotidiv)
#define luaV_aotpow	laot_f(luaV_aotpow)
#define luaV_aotband	laot_f(luaV_aotband)
#define luaV_aotbor	laot_f(luaV_aotbor)
#define luaV_aotbxor	laot_f(luaV_aotbxor)
#define luaV_aotshl	laot_f(luaV_aotshl)
#define luaV_aotshr	laot_f(luaV_aotshr)
#define luaV_aotunm	laot_f(luaV_aotunm)
#define luaV_aotbnot	laot_f(luaV_aotbnot)
#define luaV_aotnewtable	laot_f(luaV_aotnewtable)
#define luaV_aotconcat	laot_f(luaV_aotconcat)
#define luaV_aotforloop	laot_f(luaV_aotforloop)
#define luaV_aottforcall	laot_f(luaV_aottforcall)
#define luaV_forprep	laot_f(luaV_forprep)
#define luaV_closure	laot_f(luaV_closure)
#define luaV_vararg	laot_f(luaV_vararg)
#define luaV_setlist	laot_f(luaV_setlist)
#define luaV_objlen	laot_f(luaV_objlen)
#define luaV_equalobj	laot_f(luaV_equalobj)
#define luaV_lessthan	laot_f(luaV_lessthan)
#define luaV_lessequal	laot_f(luaV_lessequal)
#define luaF_close	laot_f(luaF_close)
#define luaC_upvalbarrier_	laot_f(luaC_upvalbarrier_)
#define luaV_aotglobal	laot_f(luaV_aotglobal)
#define luaV_aotdraws	laot_f(luaV_aotdraws)
#endif

#endif
