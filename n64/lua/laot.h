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


/* the C library's that Lua's arithmetic calls (llimits.h): its
   math.h, the console's, isn't the compiler's */
double floor (double x);
double fmod (double x, double y);
double pow (double x, double y);


/* a float constant, exactly: its bits */
static inline lua_Number luaV_aotfloat (unsigned long long bits) {
  union { unsigned long long u; lua_Number n; } x;
  x.u = bits;
  return x.n;
}


#define Protect(x)	{ {x;}; base = ci->u.l.base; }

#define checkGC(L,c)  \
	{ luaC_condGC(L, L->top = (c),  /* limit of live values */ \
                         Protect(L->top = ci->top));  /* restore top */ \
           luai_threadyield(L); }

/*
** copy of 'luaV_gettable', but protecting the call to potential
** metamethod (which can reallocate the stack)
*/
#define gettableProtected(L,t,k,v)  { const TValue *slot; \
  if (luaV_fastget(L,t,k,slot,luaH_get)) { setobj2s(L, v, slot); } \
  else Protect(luaV_finishget(L,t,k,v,slot)); }

/* same for 'luaV_settable' */
#define settableProtected(L,t,k,v) { const TValue *slot; \
  if (!luaV_fastset(L,t,k,slot,luaH_get,v)) \
    Protect(luaV_finishset(L,t,k,v,slot)); }

/*
** the same, a key a constant: a short string ('s', a TString *) or an
** integer ('i'), looked for as 'luaH_get' would look for it
*/
#define getshrstrProtected(L,t,s,v)  { const TValue *slot; \
  if (luaV_fastget(L,t,s,slot,luaH_getshortstr)) { setobj2s(L, v, slot); } \
  else Protect(luaV_finishgetstr(L,t,s,v,slot)); }

#define getintProtected(L,t,i,v)  { const TValue *slot; \
  if (luaV_fastget(L,t,i,slot,luaH_getint)) { setobj2s(L, v, slot); } \
  else Protect(luaV_finishgetint(L,t,i,v,slot)); }

#define setshrstrProtected(L,t,s,v) { const TValue *slot; \
  if (!luaV_fastset(L,t,s,slot,luaH_getshortstr,v)) \
    Protect(luaV_finishsetstr(L,t,s,v,slot)); }

#define setintProtected(L,t,i,v) { const TValue *slot; \
  if (!luaV_fastset(L,t,i,slot,luaH_getint,v)) \
    Protect(luaV_finishsetint(L,t,i,v,slot)); }

#endif
