/*
** $Id: lvm.c,v 2.268.1.1 2017/04/19 17:39:34 roberto Exp $
** Lua virtual machine
** See Copyright Notice in lua.h
*/

#define lvm_c
#define LUA_CORE

#include "lprefix.h"

#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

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

#if defined(TARGET_N64)  /* loaded apart from the game: n64/src/apart.c */
void n64_apart_pause (void);
void n64_lua_apart_alone (void);
#endif
#if defined(TARGET_N64)
#include "n64/src/lua_host.h"
#endif


/* limit for table tag-method chains (to avoid loops) */
#define MAXTAGLOOP	2000



/*
** 'l_intfitsf' checks whether a given integer can be converted to a
** float without rounding. Used in comparisons. Left undefined if
** all integers fit in a float precisely.
*/
#if !defined(l_intfitsf)

/* number of bits in the mantissa of a float */
#define NBM		(l_mathlim(MANT_DIG))

/*
** Check whether some integers may not fit in a float, that is, whether
** (maxinteger >> NBM) > 0 (that implies (1 << NBM) <= maxinteger).
** (The shifts are done in parts to avoid shifting by more than the size
** of an integer. In a worst case, NBM == 113 for long double and
** sizeof(integer) == 32.)
*/
#if ((((LUA_MAXINTEGER >> (NBM / 4)) >> (NBM / 4)) >> (NBM / 4)) \
	>> (NBM - (3 * (NBM / 4))))  >  0

#define l_intfitsf(i)  \
  (-((lua_Integer)1 << NBM) <= (i) && (i) <= ((lua_Integer)1 << NBM))

#endif

#endif



/*
** Try to convert a value to a float. The float case is already handled
** by the macro 'tonumber'.
*/
int luaV_tonumber_ (const TValue *obj, lua_Number *n) {
  TValue v;
  if (ttisinteger(obj)) {
    *n = cast_num(ivalue(obj));
    return 1;
  }
  else if (cvt2num(obj) &&  /* string convertible to number? */
            luaO_str2num(svalue(obj), &v) == vslen(obj) + 1) {
    *n = nvalue(&v);  /* convert result of 'luaO_str2num' to a float */
    return 1;
  }
  else
    return 0;  /* conversion failed */
}


/*
** try to convert a value to an integer, rounding according to 'mode':
** mode == 0: accepts only integral values
** mode == 1: takes the floor of the number
** mode == 2: takes the ceil of the number
*/
int luaV_tointeger (const TValue *obj, lua_Integer *p, int mode) {
  TValue v;
 again:
  if (ttisfloat(obj)) {
    lua_Number n = fltvalue(obj);
    lua_Number f = l_floor(n);
    if (n != f) {  /* not an integral value? */
      if (mode == 0) return 0;  /* fails if mode demands integral value */
      else if (mode > 1)  /* needs ceil? */
        f += 1;  /* convert floor to ceil (remember: n != f) */
    }
    return lua_numbertointeger(f, p);
  }
  else if (ttisinteger(obj)) {
    *p = ivalue(obj);
    return 1;
  }
  else if (cvt2num(obj) &&
            luaO_str2num(svalue(obj), &v) == vslen(obj) + 1) {
    obj = &v;
    goto again;  /* convert result from 'luaO_str2num' to an integer */
  }
  return 0;  /* conversion failed */
}


/*
** Try to convert a 'for' limit to an integer, preserving the
** semantics of the loop.
** (The following explanation assumes a non-negative step; it is valid
** for negative steps mutatis mutandis.)
** If the limit can be converted to an integer, rounding down, that is
** it.
** Otherwise, check whether the limit can be converted to a number.  If
** the number is too large, it is OK to set the limit as LUA_MAXINTEGER,
** which means no limit.  If the number is too negative, the loop
** should not run, because any initial integer value is larger than the
** limit. So, it sets the limit to LUA_MININTEGER. 'stopnow' corrects
** the extreme case when the initial value is LUA_MININTEGER, in which
** case the LUA_MININTEGER limit would still run the loop once.
*/
static int forlimit (const TValue *obj, lua_Integer *p, lua_Integer step,
                     int *stopnow) {
  *stopnow = 0;  /* usually, let loops run */
  if (!luaV_tointeger(obj, p, (step < 0 ? 2 : 1))) {  /* not fit in integer? */
    lua_Number n;  /* try to convert to float */
    if (!tonumber(obj, &n)) /* cannot convert to float? */
      return 0;  /* not a number */
    if (luai_numlt(0, n)) {  /* if true, float is larger than max integer */
      *p = LUA_MAXINTEGER;
      if (step < 0) *stopnow = 1;
    }
    else {  /* float is smaller than min integer */
      *p = LUA_MININTEGER;
      if (step >= 0) *stopnow = 1;
    }
  }
  return 1;
}


#if defined(LUA_AOT) && defined(TARGET_N64)
/*
** What coopdx's sync tables' metamethods do, without a call: '__index' is
** "return rawget(t, '_table')[k]" (the table to look in, or NULL: another
** function, called), and '__newindex' nothing if the value is what's there.
*/
/* whether all a sync table has of its own are names with a '_' first: then a
   name without isn't looked for among them (shortstrof) */
static int ownnames (const Table *h) {
  int i;
  if (h->sizearray != 0 || luaH_numbers(h) != NULL) return 0;
  for (i = 0; i < sizenode(h); i++) {
    const Node *n = gnode(h, i);
    TValue aux;
    const TValue *key = nodekey(n, &aux);
    if (!ttisnil(gval(n)) &&
        !(ttisshrstring(key) && (tsvalue(key)->extra & AOT_UNDERSCORE)))
      return 0;
  }
  return 1;
}

static const TValue *synctable (const TValue *t, const TValue *tm) {
  const struct n64_LuaSyncTables *s = &gN64LuaSyncTables;
  const void *f = gcvalue(tm);
  if (ttisLclosure(tm) && (f == s->index || f == s->readonly_index) &&
      ttistable(t)) {
    const TValue *in = luaH_getshortstr(hvalue(t), s->table);
    if (ttistable(in)) {
      if (hvalue(in)->metatable == NULL && ownnames(hvalue(t)))
        hvalue(t)->synced = hvalue(in);
      return in;
    }
  }
  return NULL;
}

static int syncsame (const TValue *t, const TValue *tm, const TValue *key,
                     const TValue *val) {
  const struct n64_LuaSyncTables *s = &gN64LuaSyncTables;
  if (ttisLclosure(tm) && gcvalue(tm) == s->newindex && ttistable(t)) {
    const TValue *in;
    if (hvalue(t)->synced != NULL)
      return luaV_rawequalobj(luaH_get(hvalue(t)->synced, key), val);
    in = luaH_getshortstr(hvalue(t), s->table);
    if (ttistable(in) && hvalue(in)->metatable == NULL)
      return luaV_rawequalobj(luaH_get(hvalue(in), key), val);
  }
  return 0;
}
#else
#define synctable(t,tm)	NULL
#define syncsame(t,tm,key,val)	0
#endif


/*
** Finish the table access 'val = t[key]'.
** if 'slot' is NULL, 't' is not a table; otherwise, 'slot' points to
** t[k] entry (which must be nil).
*/
void luaV_finishget (lua_State *L, const TValue *t, TValue *key, StkId val,
                      const TValue *slot) {
  int loop;  /* counter to avoid infinite loops */
  const TValue *tm;  /* metamethod */
  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    if (slot == NULL) {  /* 't' is not a table? */
      lua_assert(!ttistable(t));
      if (luai_objectfield(n64_lua_field_get, t, key, val)) return;
      tm = luaT_gettmbyobj(L, t, TM_INDEX);
      if (ttisnil(tm))
        luaG_typeerror(L, t, "index");  /* no metamethod */
      /* else will try the metamethod */
    }
    else {  /* 't' is a table */
      lua_assert(ttisnil(slot));
#if defined(LUA_AOT)
      if (hvalue(t)->synced != NULL) {  /* a sync table (synctable) */
        setobj2s(L, val, luaH_get(hvalue(t)->synced, key));
        return;
      }
#endif
      tm = fasttm(L, hvalue(t)->metatable, TM_INDEX);  /* table's metamethod */
      if (tm == NULL) {  /* no metamethod? */
        setnilvalue(val);  /* result is nil */
        return;
      }
      /* else will try the metamethod */
    }
    if (ttisfunction(tm)) {  /* is metamethod a function? */
      const TValue *in = synctable(t, tm);
      if (in == NULL) {
        luaT_callTM(L, tm, t, key, val, 1);  /* call it */
        return;
      }
      tm = in;
    }
    t = tm;  /* else try to access 'tm[key]' */
    if (luaV_fastget(L,t,key,slot,luaH_get)) {  /* fast track? */
      setobj2s(L, val, slot);  /* done */
      return;
    }
    /* else repeat (tail call 'luaV_finishget') */
  }
  luaG_runerror(L, "'__index' chain too long; possible loop");
}


/*
** Finish a table assignment 't[key] = val'.
** If 'slot' is NULL, 't' is not a table.  Otherwise, 'slot' points
** to the entry 't[key]', or to 'luaO_nilobject' if there is no such
** entry.  (The value at 'slot' must be nil, otherwise 'luaV_fastset'
** would have done the job.)
*/
void luaV_finishset (lua_State *L, const TValue *t, TValue *key,
                     StkId val, const TValue *slot) {
  int loop;  /* counter to avoid infinite loops */
  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    const TValue *tm;  /* '__newindex' metamethod */
    if (slot != NULL) {  /* is 't' a table? */
      Table *h = hvalue(t);  /* save 't' table */
      lua_assert(ttisnil(slot));  /* old value must be nil */
      tm = fasttm(L, h->metatable, TM_NEWINDEX);  /* get metamethod */
      if (tm == NULL) {  /* no metamethod? */
#if defined(LUA_AOT)
        if (ttisnil(val)) return;  /* (it has nil, and still would) */
        if (slot != luaO_nilobject && aotkept(h))
          luaV_aotgets(L, h, key, slot, 0);
#endif
        if (slot == luaO_nilobject)  /* no previous entry? */
          slot = luaH_newkey(L, h, key);  /* create one */
        /* no metamethod and (now) there is an entry with given key */
        setobj2t(L, cast(TValue *, slot), val);  /* set its new value */
        invalidateTMcache(h);
        luaC_barrierback(L, h, val);
        return;
      }
      /* else will try the metamethod */
    }
    else {  /* not a table; check metamethod */
      if (luai_objectfield(n64_lua_field_set, t, key, val)) return;
      if (ttisnil(tm = luaT_gettmbyobj(L, t, TM_NEWINDEX)))
        luaG_typeerror(L, t, "index");
    }
    /* try the metamethod */
    if (ttisfunction(tm)) {
      if (syncsame(t, tm, key, val)) return;
      luaT_callTM(L, tm, t, key, val, 0);
      return;
    }
    t = tm;  /* else repeat assignment over 'tm' */
    if (luaV_fastset(L, t, key, slot, luaH_get, val))
      return;  /* done */
    /* else loop */
  }
  luaG_runerror(L, "'__newindex' chain too long; possible loop");
}


/*
** Compare two strings 'ls' x 'rs', returning an integer smaller-equal-
** -larger than zero if 'ls' is smaller-equal-larger than 'rs'.
** The code is a little tricky because it allows '\0' in the strings
** and it uses 'strcoll' (to respect locales) for each segments
** of the strings.
*/
static int l_strcmp (const TString *ls, const TString *rs) {
  const char *l = getstr(ls);
  size_t ll = tsslen(ls);
  const char *r = getstr(rs);
  size_t lr = tsslen(rs);
  for (;;) {  /* for each segment */
    int temp = strcoll(l, r);
    if (temp != 0)  /* not equal? */
      return temp;  /* done */
    else {  /* strings are equal up to a '\0' */
      size_t len = strlen(l);  /* index of first '\0' in both strings */
      if (len == lr)  /* 'rs' is finished? */
        return (len == ll) ? 0 : 1;  /* check 'ls' */
      else if (len == ll)  /* 'ls' is finished? */
        return -1;  /* 'ls' is smaller than 'rs' ('rs' is not finished) */
      /* both strings longer than 'len'; go on comparing after the '\0' */
      len++;
      l += len; ll -= len; r += len; lr -= len;
    }
  }
}


/*
** Check whether integer 'i' is less than float 'f'. If 'i' has an
** exact representation as a float ('l_intfitsf'), compare numbers as
** floats. Otherwise, if 'f' is outside the range for integers, result
** is trivial. Otherwise, compare them as integers. (When 'i' has no
** float representation, either 'f' is "far away" from 'i' or 'f' has
** no precision left for a fractional part; either way, how 'f' is
** truncated is irrelevant.) When 'f' is NaN, comparisons must result
** in false.
*/
static int LTintfloat (lua_Integer i, lua_Number f) {
#if defined(l_intfitsf)
  if (!l_intfitsf(i)) {
    if (f >= -cast_num(LUA_MININTEGER))  /* -minint == maxint + 1 */
      return 1;  /* f >= maxint + 1 > i */
    else if (f > cast_num(LUA_MININTEGER))  /* minint < f <= maxint ? */
      return (i < cast(lua_Integer, f));  /* compare them as integers */
    else  /* f <= minint <= i (or 'f' is NaN)  -->  not(i < f) */
      return 0;
  }
#endif
  return luai_numlt(cast_num(i), f);  /* compare them as floats */
}


/*
** Check whether integer 'i' is less than or equal to float 'f'.
** See comments on previous function.
*/
static int LEintfloat (lua_Integer i, lua_Number f) {
#if defined(l_intfitsf)
  if (!l_intfitsf(i)) {
    if (f >= -cast_num(LUA_MININTEGER))  /* -minint == maxint + 1 */
      return 1;  /* f >= maxint + 1 > i */
    else if (f >= cast_num(LUA_MININTEGER))  /* minint <= f <= maxint ? */
      return (i <= cast(lua_Integer, f));  /* compare them as integers */
    else  /* f < minint <= i (or 'f' is NaN)  -->  not(i <= f) */
      return 0;
  }
#endif
  return luai_numle(cast_num(i), f);  /* compare them as floats */
}


/*
** Return 'l < r', for numbers.
*/
static int LTnum (const TValue *l, const TValue *r) {
  if (ttisinteger(l)) {
    lua_Integer li = ivalue(l);
    if (ttisinteger(r))
      return li < ivalue(r);  /* both are integers */
    else  /* 'l' is int and 'r' is float */
      return LTintfloat(li, fltvalue(r));  /* l < r ? */
  }
  else {
    lua_Number lf = fltvalue(l);  /* 'l' must be float */
    if (ttisfloat(r))
      return luai_numlt(lf, fltvalue(r));  /* both are float */
    else if (luai_numisnan(lf))  /* 'r' is int and 'l' is float */
      return 0;  /* NaN < i is always false */
    else  /* without NaN, (l < r)  <-->  not(r <= l) */
      return !LEintfloat(ivalue(r), lf);  /* not (r <= l) ? */
  }
}


/*
** Return 'l <= r', for numbers.
*/
static int LEnum (const TValue *l, const TValue *r) {
  if (ttisinteger(l)) {
    lua_Integer li = ivalue(l);
    if (ttisinteger(r))
      return li <= ivalue(r);  /* both are integers */
    else  /* 'l' is int and 'r' is float */
      return LEintfloat(li, fltvalue(r));  /* l <= r ? */
  }
  else {
    lua_Number lf = fltvalue(l);  /* 'l' must be float */
    if (ttisfloat(r))
      return luai_numle(lf, fltvalue(r));  /* both are float */
    else if (luai_numisnan(lf))  /* 'r' is int and 'l' is float */
      return 0;  /*  NaN <= i is always false */
    else  /* without NaN, (l <= r)  <-->  not(r < l) */
      return !LTintfloat(ivalue(r), lf);  /* not (r < l) ? */
  }
}


/*
** Main operation less than; return 'l < r'.
*/
int luaV_lessthan (lua_State *L, const TValue *l, const TValue *r) {
  int res;
  if (ttisnumber(l) && ttisnumber(r))  /* both operands are numbers? */
    return LTnum(l, r);
  else if (ttisstring(l) && ttisstring(r))  /* both are strings? */
    return l_strcmp(tsvalue(l), tsvalue(r)) < 0;
  else if ((res = luaT_callorderTM(L, l, r, TM_LT)) < 0)  /* no metamethod? */
    luaG_ordererror(L, l, r);  /* error */
  return res;
}


/*
** Main operation less than or equal to; return 'l <= r'. If it needs
** a metamethod and there is no '__le', try '__lt', based on
** l <= r iff !(r < l) (assuming a total order). If the metamethod
** yields during this substitution, the continuation has to know
** about it (to negate the result of r<l); bit CIST_LEQ in the call
** status keeps that information.
*/
int luaV_lessequal (lua_State *L, const TValue *l, const TValue *r) {
  int res;
  if (ttisnumber(l) && ttisnumber(r))  /* both operands are numbers? */
    return LEnum(l, r);
  else if (ttisstring(l) && ttisstring(r))  /* both are strings? */
    return l_strcmp(tsvalue(l), tsvalue(r)) <= 0;
  else if ((res = luaT_callorderTM(L, l, r, TM_LE)) >= 0)  /* try 'le' */
    return res;
  else {  /* try 'lt': */
    L->ci->callstatus |= CIST_LEQ;  /* mark it is doing 'lt' for 'le' */
    res = luaT_callorderTM(L, r, l, TM_LT);
    L->ci->callstatus ^= CIST_LEQ;  /* clear mark */
    if (res < 0)
      luaG_ordererror(L, l, r);
    return !res;  /* result is negated */
  }
}


/*
** Main operation for equality of Lua values; return 't1 == t2'.
** L == NULL means raw equality (no metamethods)
*/
int luaV_equalobj (lua_State *L, const TValue *t1, const TValue *t2) {
  const TValue *tm;
  if (ttype(t1) != ttype(t2)) {  /* not the same variant? */
    if (ttnov(t1) != ttnov(t2) || ttnov(t1) != LUA_TNUMBER)
      return 0;  /* only numbers can be equal with different variants */
    else {  /* two numbers with different variants */
      lua_Integer i1, i2;  /* compare them as integers */
      return (tointeger(t1, &i1) && tointeger(t2, &i2) && i1 == i2);
    }
  }
  /* values have same type and same variant */
  switch (ttype(t1)) {
    case LUA_TNIL: return 1;
    case LUA_TNUMINT: return (ivalue(t1) == ivalue(t2));
    case LUA_TNUMFLT: return luai_numeq(fltvalue(t1), fltvalue(t2));
    case LUA_TBOOLEAN: return bvalue(t1) == bvalue(t2);  /* true must be 1 !! */
    case LUA_TLIGHTUSERDATA: return pvalue(t1) == pvalue(t2);
    case LUA_TLCF: return fvalue(t1) == fvalue(t2);
    case LUA_TSHRSTR: return eqshrstr(tsvalue(t1), tsvalue(t2));
    case LUA_TLNGSTR: return luaS_eqlngstr(tsvalue(t1), tsvalue(t2));
    case LUA_TUSERDATA: {
      if (uvalue(t1) == uvalue(t2)) return 1;
      else if (L == NULL) return 0;
      tm = fasttm(L, uvalue(t1)->metatable, TM_EQ);
      if (tm == NULL)
        tm = fasttm(L, uvalue(t2)->metatable, TM_EQ);
      break;  /* will try TM */
    }
    case LUA_TTABLE: {
      if (hvalue(t1) == hvalue(t2)) return 1;
      else if (L == NULL) return 0;
      tm = fasttm(L, hvalue(t1)->metatable, TM_EQ);
      if (tm == NULL)
        tm = fasttm(L, hvalue(t2)->metatable, TM_EQ);
      break;  /* will try TM */
    }
    default:
      return gcvalue(t1) == gcvalue(t2);
  }
  if (tm == NULL)  /* no TM? */
    return 0;  /* objects are different */
  luaT_callTM(L, tm, t1, t2, L->top, 1);  /* call TM */
  return !l_isfalse(L->top);
}


/* macro used by 'luaV_concat' to ensure that element at 'o' is a string */
#define tostring(L,o)  \
	(ttisstring(o) || (cvt2str(o) && (luaO_tostring(L, o), 1)))

#define isemptystr(o)	(ttisshrstring(o) && tsvalue(o)->shrlen == 0)

/* copy strings in stack from top - n up to top - 1 to buffer */
static void copy2buff (StkId top, int n, char *buff) {
  size_t tl = 0;  /* size already copied */
  do {
    size_t l = vslen(top - n);  /* length of string being copied */
    memcpy(buff + tl, svalue(top - n), l * sizeof(char));
    tl += l;
  } while (--n > 0);
}


/*
** Main operation for concatenation: concat 'total' values in the stack,
** from 'L->top - total' up to 'L->top - 1'.
*/
void luaV_concat (lua_State *L, int total) {
  lua_assert(total >= 2);
  do {
    StkId top = L->top;
    int n = 2;  /* number of elements handled in this pass (at least 2) */
    if (!(ttisstring(top-2) || cvt2str(top-2)) || !tostring(L, top-1))
      luaT_trybinTM(L, top-2, top-1, top-2, TM_CONCAT);
    else if (isemptystr(top - 1))  /* second operand is empty? */
      cast_void(tostring(L, top - 2));  /* result is first operand */
    else if (isemptystr(top - 2)) {  /* first operand is an empty string? */
      setobjs2s(L, top - 2, top - 1);  /* result is second op. */
    }
    else {
      /* at least two non-empty string values; get as many as possible */
      size_t tl = vslen(top - 1);
      TString *ts;
      /* collect total length and number of strings */
      for (n = 1; n < total && tostring(L, top - n - 1); n++) {
        size_t l = vslen(top - n - 1);
        if (l >= (MAX_SIZE/sizeof(char)) - tl)
          luaG_runerror(L, "string length overflow");
        tl += l;
      }
      if (tl <= LUAI_MAXSHORTLEN) {  /* is result a short string? */
        char buff[LUAI_MAXSHORTLEN];
        copy2buff(top, n, buff);  /* copy strings to buffer */
        ts = luaS_newlstr(L, buff, tl);
      }
      else {  /* long string; copy strings directly to final result */
        ts = luaS_createlngstrobj(L, tl);
        copy2buff(top, n, getstr(ts));
      }
      setsvalue2s(L, top - n, ts);  /* create result */
    }
    total -= n-1;  /* got 'n' strings to create 1 new */
    L->top -= n-1;  /* popped 'n' strings and pushed one */
  } while (total > 1);  /* repeat until only 1 result left */
}


/*
** Main operation 'ra' = #rb'.
*/
void luaV_objlen (lua_State *L, StkId ra, const TValue *rb) {
  const TValue *tm;
  switch (ttype(rb)) {
    case LUA_TTABLE: {
      Table *h = hvalue(rb);
      tm = fasttm(L, h->metatable, TM_LEN);
      if (tm) break;  /* metamethod? break switch to call it */
      setivalue(ra, luaH_getn(h));  /* else primitive len */
      return;
    }
    case LUA_TSHRSTR: {
      setivalue(ra, tsvalue(rb)->shrlen);
      return;
    }
    case LUA_TLNGSTR: {
      setivalue(ra, tsvalue(rb)->u.lnglen);
      return;
    }
    default: {  /* try metamethod */
      tm = luaT_gettmbyobj(L, rb, TM_LEN);
      if (ttisnil(tm))  /* no metamethod? */
        luaG_typeerror(L, rb, "get length of");
      break;
    }
  }
  luaT_callTM(L, tm, rb, rb, ra, 1);
}


/*
** Integer division; return 'm // n', that is, floor(m/n).
** C division truncates its result (rounds towards zero).
** 'floor(q) == trunc(q)' when 'q >= 0' or when 'q' is integer,
** otherwise 'floor(q) == trunc(q) - 1'.
*/
lua_Integer luaV_div (lua_State *L, lua_Integer m, lua_Integer n) {
  if (l_castS2U(n) + 1u <= 1u) {  /* special cases: -1 or 0 */
    if (n == 0)
      luaG_runerror(L, "attempt to divide by zero");
    return intop(-, 0, m);   /* n==-1; avoid overflow with 0x80000...//-1 */
  }
  else {
    lua_Integer q = m / n;  /* perform C division */
    if ((m ^ n) < 0 && m % n != 0)  /* 'm/n' would be negative non-integer? */
      q -= 1;  /* correct result for different rounding */
    return q;
  }
}


/*
** Integer modulus; return 'm % n'. (Assume that C '%' with
** negative operands follows C99 behavior. See previous comment
** about luaV_div.)
*/
lua_Integer luaV_mod (lua_State *L, lua_Integer m, lua_Integer n) {
  if (l_castS2U(n) + 1u <= 1u) {  /* special cases: -1 or 0 */
    if (n == 0)
      luaG_runerror(L, "attempt to perform 'n%%0'");
    return 0;   /* m % -1 == 0; avoid overflow with 0x80000...%-1 */
  }
  else {
    lua_Integer r = m % n;
    if (r != 0 && (m ^ n) < 0)  /* 'm/n' would be non-integer negative? */
      r += n;  /* correct result for different rounding */
    return r;
  }
}


/* number of bits in an integer */
#define NBITS	cast_int(sizeof(lua_Integer) * CHAR_BIT)

/*
** Shift left operation. (Shift right just negates 'y'.)
*/
lua_Integer luaV_shiftl (lua_Integer x, lua_Integer y) {
  if (y < 0) {  /* shift right? */
    if (y <= -NBITS) return 0;
    else return intop(>>, x, -y);
  }
  else {  /* shift left */
    if (y >= NBITS) return 0;
    else return intop(<<, x, y);
  }
}


/*
** check whether cached closure in prototype 'p' may be reused, that is,
** whether there is a cached closure with the same upvalues needed by
** new closure to be created.
*/
static LClosure *getcached (Proto *p, UpVal **encup, StkId base) {
  LClosure *c = p->cache;
  if (c != NULL) {  /* is there a cached closure? */
    int nup = p->sizeupvalues;
    Upvaldesc *uv = p->upvalues;
    int i;
    for (i = 0; i < nup; i++) {  /* check whether it has right upvalues */
      TValue *v = uv[i].instack ? base + uv[i].idx : encup[uv[i].idx]->v;
      if (c->upvals[i]->v != v)
        return NULL;  /* wrong upvalue; cannot reuse closure */
    }
  }
  return c;  /* return cached closure (or NULL if no cached closure) */
}


/*
** create a new Lua closure, push it in the stack, and initialize
** its upvalues. Note that the closure is not cached if prototype is
** already black (which means that 'cache' was already cleared by the
** GC).
*/
static void pushclosure (lua_State *L, Proto *p, UpVal **encup, StkId base,
                         StkId ra) {
  int nup = p->sizeupvalues;
  Upvaldesc *uv = p->upvalues;
  int i;
  LClosure *ncl = luaF_newLclosure(L, nup);
  ncl->p = p;
  setclLvalue(L, ra, ncl);  /* anchor new closure in stack */
  for (i = 0; i < nup; i++) {  /* fill in its upvalues */
    if (uv[i].instack)  /* upvalue refers to local variable? */
      ncl->upvals[i] = luaF_findupval(L, base + uv[i].idx);
    else  /* get upvalue from enclosing function */
      ncl->upvals[i] = encup[uv[i].idx];
    ncl->upvals[i]->refcount++;
    /* new closure is white, so we do not need a barrier here */
  }
  if (!isblack(p))  /* cache will not break GC invariant? */
    p->cache = ncl;  /* save it on cache for reuse */
}


/*
** finish execution of an opcode interrupted by an yield
*/
void luaV_finishOp (lua_State *L) {
  CallInfo *ci = L->ci;
  StkId base = ci->u.l.base;
  Instruction inst = *(ci->u.l.savedpc - 1);  /* interrupted instruction */
  OpCode op = GET_OPCODE(inst);
  switch (op) {  /* finish its execution */
    case OP_ADD: case OP_SUB: case OP_MUL: case OP_DIV: case OP_IDIV:
    case OP_BAND: case OP_BOR: case OP_BXOR: case OP_SHL: case OP_SHR:
    case OP_MOD: case OP_POW:
    case OP_UNM: case OP_BNOT: case OP_LEN:
    case OP_GETTABUP: case OP_GETTABLE: case OP_SELF: {
      setobjs2s(L, base + GETARG_A(inst), --L->top);
      break;
    }
    case OP_LE: case OP_LT: case OP_EQ: {
      int res = !l_isfalse(L->top - 1);
      L->top--;
      if (ci->callstatus & CIST_LEQ) {  /* "<=" using "<" instead? */
        lua_assert(op == OP_LE);
        ci->callstatus ^= CIST_LEQ;  /* clear mark */
        res = !res;  /* negate result */
      }
      lua_assert(GET_OPCODE(*ci->u.l.savedpc) == OP_JMP);
      if (res != GETARG_A(inst))  /* condition failed? */
        ci->u.l.savedpc++;  /* skip jump instruction */
      break;
    }
    case OP_CONCAT: {
      StkId top = L->top - 1;  /* top when 'luaT_trybinTM' was called */
      int b = GETARG_B(inst);      /* first element to concatenate */
      int total = cast_int(top - 1 - (base + b));  /* yet to concatenate */
      setobj2s(L, top - 2, top);  /* put TM result in proper position */
      if (total > 1) {  /* are there elements to concat? */
        L->top = top - 1;  /* top is one after last element (at top-2) */
        luaV_concat(L, total);  /* concat them (may yield again) */
      }
      /* move final result to final position */
      setobj2s(L, ci->u.l.base + GETARG_A(inst), L->top - 1);
      L->top = ci->top;  /* restore top */
      break;
    }
    case OP_TFORCALL: {
      lua_assert(GET_OPCODE(*ci->u.l.savedpc) == OP_TFORLOOP);
      L->top = ci->top;  /* correct top */
      break;
    }
    case OP_CALL: {
      if (GETARG_C(inst) - 1 >= 0)  /* nresults >= 0? */
        L->top = ci->top;  /* adjust results */
      break;
    }
    case OP_TAILCALL: case OP_SETTABUP: case OP_SETTABLE:
      break;
    default: lua_assert(0);
  }
}




#if defined(LUA_AOT)
/*
** {==================================================================
** Functions compiled to C (laot.h): no interpreter; each function's
** prototype has its compiled code, which does what 'luaV_execute' did
** for each of its instructions, and is called where it was. Its calls
** are C calls (luaD_call), so a tail call keeps its caller's frame
** until it returns. What some instructions do, too long to be in each
** function's code, is here.
** ===================================================================
*/

void luaV_execute (lua_State *L) {
  CallInfo *ci = L->ci;
  Proto *p = clLvalue(ci->func)->p;
  ci->callstatus |= CIST_FRESH;  /* fresh invocation of 'luaV_execute" */
  if (p->aot == NULL)
    luaG_runerror(L, "attempt to call a function not compiled");
#if defined(TARGET_N64)
  if (p->aotdraws != 0) {
    int drawn = n64_draws_again(ci, p);
    if (drawn == N64_DRAWS_DRAWN) {
      luaD_poscall(L, ci, ci->u.l.base, 0);
      return;
    }
    n64_pages_called(p->aot);
    luai_ran(p);
    p->aot(L, ci);
    if (drawn == N64_DRAWS_NOTED)
      n64_draws_done(L, p);
    return;
  }
#endif
  n64_pages_called(p->aot);
  luai_ran(p);
  p->aot(L, ci);
}


/* OP_FORPREP, but for its jump */
void luaV_forprep (lua_State *L, StkId ra) {
  TValue *init = ra;
  TValue *plimit = ra + 1;
  TValue *pstep = ra + 2;
  lua_Integer ilimit;
  int stopnow;
  if (ttisinteger(init) && ttisinteger(pstep) &&
      forlimit(plimit, &ilimit, ivalue(pstep), &stopnow)) {
    /* all values are integer */
    lua_Integer initv = (stopnow ? 0 : ivalue(init));
    setivalue(plimit, ilimit);
    setivalue(init, intop(-, initv, ivalue(pstep)));
  }
  else {  /* try making all values floats */
    lua_Number ninit; lua_Number nlimit; lua_Number nstep;
    if (!tonumber(plimit, &nlimit))
      luaG_runerror(L, "'for' limit must be a number");
    setfltvalue(plimit, nlimit);
    if (!tonumber(pstep, &nstep))
      luaG_runerror(L, "'for' step must be a number");
    setfltvalue(pstep, nstep);
    if (!tonumber(init, &ninit))
      luaG_runerror(L, "'for' initial value must be a number");
    setfltvalue(init, luai_numsub(L, ninit, nstep));
  }
}


/* OP_CLOSURE */
void luaV_closure (lua_State *L, LClosure *cl, int bx, StkId base,
                   StkId ra) {
  Proto *p = cl->p->p[bx];
  LClosure *ncl = getcached(p, cl->upvals, base);  /* cached closure */
  if (ncl == NULL)  /* no match? */
    pushclosure(L, p, cl->upvals, base, ra);  /* create a new one */
  else
    setclLvalue(L, ra, ncl);  /* push cashed closure */
  luaC_condGC(L, L->top = ra + 1, L->top = L->ci->top);
}


/* OP_VARARG (its caller's 'base' to update after) */
void luaV_vararg (lua_State *L, CallInfo *ci, int a, int b) {
  StkId base = ci->u.l.base;
  StkId ra = base + a;
  int j;
  int n = cast_int(base - ci->func) - clLvalue(ci->func)->p->numparams - 1;
  b--;  /* required results */
  if (n < 0)  /* less arguments than parameters? */
    n = 0;  /* no vararg arguments */
  if (b < 0) {  /* B == 0? */
    b = n;  /* get all var. arguments */
    luaD_checkstack(L, n);
    base = ci->u.l.base;  /* previous call may change the stack */
    ra = base + a;
    L->top = ra + n;
  }
  for (j = 0; j < b && j < n; j++)
    setobjs2s(L, ra + j, base - n + j);
  for (; j < b; j++)  /* complete required results with nil */
    setnilvalue(ra + j);
}


/* OP_SETLIST, its C (an OP_EXTRAARG's if 0) given */
void luaV_setlist (lua_State *L, CallInfo *ci, StkId ra, int n, int c) {
  unsigned int last;
  Table *h;
  if (n == 0) n = cast_int(L->top - ra) - 1;
  h = hvalue(ra);
  last = ((c-1)*LFIELDS_PER_FLUSH) + n;
  if (last > h->sizearray)  /* needs more space? */
    luaH_resizearray(L, h, last);  /* preallocate it at once */
  for (; n > 0; n--) {
    TValue *val = ra+n;
    luaH_setint(L, h, last--, val);
    luaC_barrierback(L, h, val);
  }
  L->top = ci->top;  /* correct top (in case of previous open call) */
}


/* 'luaV_gettable', its key any value, a short string or an integer */
void luaV_aotget (lua_State *L, const TValue *t, TValue *key, StkId val) {
  luaV_gettable(L, t, key, val);
}

/* 'luaH_getshortstr' in place */
static inline const TValue *shortstr (const Table *h, const TString *key) {
  const Node *n = gnode(h, lmod(key->hash, sizenode(h)));
  while (!keyisshrstr(n, key)) {
    int nx = gnext(n);
    if (nx == 0)  /* (one of constants, not looked at yet, has none) */
      return h->strs == NULL ? luaO_nilobject
             : luaH_getshortstr(cast(Table *, h), cast(TString *, key));
    n += nx;
  }
  return gval(n);
}

/* a table's own, or a sync table's in its other; whose value is nil: neither's
   (nor its metatable's, if it's a sync table) */
static inline const TValue *shortstrof (const Table *h, const TString *key) {
  const TValue *slot;
  if (h->synced != NULL && !(key->extra & AOT_UNDERSCORE))
    return shortstr(h->synced, key);
  slot = shortstr(h, key);
  if (ttisnil(slot) && h->synced != NULL) slot = shortstr(h->synced, key);
  return slot;
}

/* most of a mod's reads: a table's field, one of a sync table's, or one of
   an object of the game's; the rest of them 'luaV_finishget' */
void luaV_aotgetstr (lua_State *L, const TValue *t, TString *s, StkId val) {
  const TValue *slot;
  TValue key;
  if (ttistable(t)) {
    const Table *h = hvalue(t);
    slot = shortstrof(h, s);
    if (!ttisnil(slot) || h->metatable == NULL || h->synced != NULL) {
      setobj2s(L, val, slot);
      return;
    }
    slot = luaO_nilobject;
  }
  else {
#if defined(TARGET_N64)
    if (ttisfulluserdata(t) && n64_lua_field_get(t, s, val)) return;
#endif
    slot = NULL;
  }
  setsvalue(L, &key, s);
  luaV_finishget(L, t, &key, val, slot);
}

/* where a name's value is when that isn't known: a value of no type, which
   typed code tells from any (laot.h's ttisaotnone) */
static const TValue aotnone = { { NULL }, LUA_TAOTNONE };

/* whether the function 'f', a metatable's '__index', has something for 's':
   AOT_NOTCOOPDX if it's coopdx's _G's, and this is none of coopdx's names */
static int aotcoopdxs (const TValue *f, TString *s) {
#if defined(TARGET_N64)
  if (ttislcf(f) && fvalue(f) == n64_lua_global) {
    if (!(s->extra & (AOT_COOPDX | AOT_NOTCOOPDX)))
      s->extra |= n64_lua_global_is(getstr(s)) ? AOT_COOPDX : AOT_NOTCOOPDX;
    return s->extra & (AOT_COOPDX | AOT_NOTCOOPDX);
  }
#endif
  UNUSED(f); UNUSED(s);
  return 0;
}

/* where 's' is looked for when 't' hasn't it: its metatable's '__index', or
   NULL: nowhere. coopdx's _G finds its own names first, by a function, and
   then what a mod's metatable for it has */
static const TValue *aotnext (lua_State *L, const Table *t, TString *s) {
  const TValue *tm = fasttm(L, t->metatable, TM_INDEX);
  if (tm == NULL || ttistable(tm) || aotcoopdxs(tm, s) != AOT_NOTCOOPDX)
    return tm;
#if defined(TARGET_N64)
  tm = luaH_getint(t->metatable, AOT_THEIRS);
  if (ttistable(tm)) return fasttm(L, hvalue(tm), TM_INDEX);
#endif
  return NULL;
}

/*
** OP_GETTABUP of a script's _ENV, 't', by a name of its (AotStrings'): it's
** where it was found last while neither 't' nor what its metatable has for
** the rest (coopdx's _G) has had a name more, or moved (AOT_KEPT).
** luaO_nilobject: in none. One of 't''s own that's had something and has nil
** now stays its place, for as long as it's nowhere else.
*/
/* where that is, with nothing called: 't''s own place for it though it has
   nil now, if it's nowhere; NULL: that would take a call */
static const TValue *aotplace (lua_State *L, Table *t, TString *name) {
  const TValue *own = luaO_nilobject;
  int loop;
  for (loop = 0; loop < MAXTAGLOOP; loop++) {
    const TValue *slot = shortstr(t, name), *tm;
    t->flags |= (loop == 0) ? AOT_KEPT : AOT_KEPT | AOT_BEHIND;
    if (!ttisnil(slot)) return slot;
    if (loop == 0) own = slot;
    tm = aotnext(L, t, name);
    if (tm == NULL) {
      name->extra |= AOT_NIL;
      return own;
    }
    if (!ttistable(tm)) return NULL;
    t = hvalue(tm);
  }
  return NULL;
}

/* whether 't''s metatable has something for 's', by which it isn't nil if
   't' has nothing for it */
static int aotelsewhere (lua_State *L, const Table *t, TString *s) {
  const TValue *tm = aotnext(L, t, s);
  if (tm == NULL) return 0;
  if (ttistable(tm)) {
    const TValue *slot = aotplace(L, hvalue(tm), s);
    return slot == NULL || !ttisnil(slot);
  }
  return 1;
}

/* a name of a script's: its place, or none (NULL) till it's wanted */
static void aotkeep (TString **name, Table *t, const TValue *slot) {
  name[1] = (slot != NULL) ? (TString *)t : NULL;
  name[2] = (TString *)((slot != NULL) ? slot : &aotnone);
}

#define aotnames(L,a,i,name) \
  for (a = G(L)->aotstrings; a != NULL; a = a->next) \
    for (i = 0; i < a->globals && (name = &a->s[AOT_GLOBAL * i], 1); i++) \
      if (name[1] != NULL)

void luaV_aotreplaceall (lua_State *L) {
  AotStrings *a;
  TString **name;
  int i;
  aotnames(L, a, i, name)
    aotkeep(name, (Table *)name[1], aotplace(L, (Table *)name[1], *name));
}

void luaV_aotreplace (lua_State *L, const TString *s) {
  AotStrings *a;
  TString **name;
  int i;
  aotnames(L, a, i, name)
    if (*name == s)
      aotkeep(name, (Table *)name[1], aotplace(L, (Table *)name[1], *name));
}

/* whether a script whose own table is 'h' comes to 't' for 's' before the
   place 'slot', where that was */
static int aotcomes (lua_State *L, const Table *h, const Table *t, TString *s,
                     const TValue *slot) {
  int loop;
  for (loop = 0; h != t && loop < MAXTAGLOOP; loop++) {
    const TValue *tm = aotnext(L, h, s);
    if (tm == NULL || !ttistable(tm) ||
        (!ttisnil(slot) && shortstr(h, s) == slot)) return 0;
    h = hvalue(tm);
  }
  return h == t;
}

/* A script's own table's place for a name comes before one its metatable has,
   and that before none: which some script may have kept if it has looked for
   it when there was no other (AOT_NIL; its own table's is kept as it's made,
   and stays so while it has nil). */
void luaV_aotgets (lua_State *L, const Table *t, const TValue *key,
                   const TValue *slot, int fresh) {
  AotStrings *a;
  TString **name, *s;
  const TValue *tm;
  int i, kept;
  if (!ttisshrstring(key)) return;
  s = tsvalue(key);
  kept = (s->extra & AOT_NIL) && (fresh || (t->flags & AOT_BEHIND));
  tm = aotnext(L, t, s);
  if (!kept && tm != NULL && ttistable(tm)) {
    const TValue *other = aotplace(L, hvalue(tm), s);
    kept = (other != NULL && !ttisnil(other));
  }
  if (!kept) return;
  aotnames(L, a, i, name)
    if (*name == s && aotcomes(L, (const Table *)name[1], t, s,
                               (const TValue *)name[2]))
      name[2] = (TString *)slot;
}

static void aotfind (lua_State *L, const TValue *t, TString **name,
                     StkId val) {
  Table *h = hvalue(t);
  const TValue *slot = aotplace(L, h, *name);
  if (slot != NULL) {
    setobj2s(L, val, slot);
  }
  else {  /* one of coopdx's, the first time: its _G has it from then on */
    TValue key;
    setsvalue(L, &key, *name);
    luaV_gettable(L, t, &key, val);
    slot = aotplace(L, h, *name);
  }
  aotkeep(name, h, slot);
}

/* a script's names whose places were forgotten, found again, all of them */
static void aotfindall (lua_State *L, AotStrings *a) {
  int i;
  for (i = 0; i < a->globals; i++) {
    TString **name = &a->s[AOT_GLOBAL * i];
    if (name[1] == NULL) aotkeep(name, a->env, aotplace(L, a->env, *name));
  }
}

void luaV_aotglobal (lua_State *L, const TValue *t, TString **name,
                     StkId val) {
  const TValue *slot = (const TValue *)name[2];
  if (name[1] == (TString *)gcvalue(t)) {
    setobj2s(L, val, slot);
  }
  else aotfind(L, t, name, val);
}

static int aotforgot;  /* there are such names (luaV_aotfound) */

void luaV_aotforget (lua_State *L, const Table *t) {
  AotStrings *a;
  TString **name;
  int i;
  for (a = G(L)->aotstrings; a != NULL; a = a->next)
    if (a->env == t) a->env = NULL;
  aotnames(L, a, i, name)
    if (name[1] == (TString *)t) {
      aotkeep(name, NULL, NULL);
      aotforgot = 1;
    }
}

/* The scripts' names whose places were forgotten found again, before a typed
   function that comes to one goes on in its other form for that once, which
   the console reads from its cartridge (n64/src/lua_code.c, each frame) */
void luaV_aotfound (lua_State *L) {
  AotStrings *a;
  if (!aotforgot) return;
  aotforgot = 0;
  for (a = G(L)->aotstrings; a != NULL; a = a->next)
    if (a->ready == AOT_READY && a->env != NULL) aotfindall(L, a);
}

/* whether 'v' is what a global is taken for; -1: a script's own isn't there
   yet */
static int aotis (lua_State *L, const TValue *v, const TString *name,
                  const lua_AotGranted *g) {
  if (g->own && ttisnil(v)) return -1;
  if (g->kind == LUA_AOTLIBRARY) {  /* one of its functions, or its number */
    if (!ttistable(v)) return 0;
    v = luaH_getstr(hvalue(v), luaS_new(L, g->of));
    return (g->n == 0) ? ttislcf(v)
                       : ttisfloat(v) && luai_numeq(fltvalue(v), g->n);
  }
  if (!g->own || g->of != NULL)
    return luaV_aotcoopdxs(v, g->of != NULL ? g->of : getstr(name), g);
  switch (g->kind) {
    case LUA_AOTINTEGER: return ttisinteger(v) && ivalue(v) == g->i;
    case LUA_AOTFLOAT: return ttisfloat(v) && luai_numeq(fltvalue(v), g->n);
    default: return ttisboolean(v) && bvalue(v) == (int)g->i;
  }
}

/* 't' is getting 'v' for 's': another table for coopdx's sync tables' own;
   nil, its value may be what 't''s metatable has from now on; and if it's
   one of the globals typed functions take for something else, none of those
   functions is run any more (in their typed form) */
void luaV_aotwrites (lua_State *L, Table *t, TString *s,
                     const TValue *v) {
  if (s->extra & AOT_TABLE) t->synced = NULL;
  if (ttisnil(v) && aotkept(t)) {
    /* (looked for again as it's wanted: a script's own table may have a place
       for it, which it'd be in once it has a value) */
    if ((t->flags & AOT_BEHIND) || aotelsewhere(L, t, s)) {
      AotStrings *a;
      TString **name;
      int i;
      aotnames(L, a, i, name)
        if (*name == s) aotkeep(name, NULL, NULL);
    }
    else s->extra |= AOT_NIL;
  }
  if (s->extra & AOT_GRANTED) {
    AotStrings *a;
    int i;
    int all = (t == hvalue(luaH_getint(hvalue(&G(L)->l_registry),
                                       LUA_RIDX_GLOBALS)));
    for (a = G(L)->aotstrings; a != NULL; a = a->next) {
      if (a->ready != AOT_READY || !(all || a->env == t)) continue;
      for (i = 0; i < a->typed->ngranted; i++) {
        const lua_AotGranted *g = &a->typed->granted[i];
        if (a->s[g->name] == s && aotis(L, v, s, g) != 1) {
          luai_aotrefused(getstr(s));
          a->ready = AOT_REFUSED;
        }
      }
    }
  }
}

void luaV_aotgetint (lua_State *L, const TValue *t, lua_Integer i,
                     StkId val) {
  const TValue *slot;
  if (luaV_fastget(L, t, i, slot, luaH_getint)) { setobj2s(L, val, slot); }
  else {
    TValue key;
    setivalue(&key, i);
    luaV_finishget(L, t, &key, val, slot);
  }
}


/* and 'luaV_settable' */
void luaV_aotset (lua_State *L, const TValue *t, TValue *key, StkId val) {
  aotwritesto(L, t, key, val);
  luaV_settable(L, t, key, val);
}

void luaV_aotsetstr (lua_State *L, const TValue *t, TString *s, StkId val) {
  const TValue *slot;
  if (luaV_fastset(L, t, s, slot, luaH_getshortstr, val)) {
    aotwrites(L, hvalue(t), s, val);
  }
  else {
    TValue key;
    if (ttistable(t) && !ttisnil(val)) aotwrites(L, hvalue(t), s, val);
    setsvalue(L, &key, s);
    luaV_finishset(L, t, &key, val, slot);
  }
}

void luaV_aotsetint (lua_State *L, const TValue *t, lua_Integer i,
                     StkId val) {
  const TValue *slot;
  if (!luaV_fastset(L, t, i, slot, luaH_getint, val)) {
    TValue key;
    setivalue(&key, i);
    luaV_finishset(L, t, &key, val, slot);
  }
}


/* OP_SELF */
void luaV_aotself (lua_State *L, StkId ra, StkId rb, TString *key) {
  const TValue *aux;
  setobjs2s(L, ra + 1, rb);
  if (luaV_fastget(L, rb, key, aux, luaH_getstr)) { setobj2s(L, ra, aux); }
  else {
    TValue k;
    setsvalue(L, &k, key);
    luaV_finishget(L, rb, &k, ra, aux);
  }
}


/* the arithmetic: 'i' of two integers, else 'n' of two numbers, else its
   metamethod */
#define aotarith(name,i,n,tm) \
void name (lua_State *L, StkId ra, const TValue *rb, const TValue *rc) { \
  lua_Number nb; lua_Number nc; \
  if (ttisinteger(rb) && ttisinteger(rc)) { \
    lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc); \
    setivalue(ra, i); \
  } \
  else if (tonumber(rb, &nb) && tonumber(rc, &nc)) { setfltvalue(ra, n); } \
  else { luaT_trybinTM(L, rb, rc, ra, tm); } }

static lua_Number aotnummod (lua_State *L, lua_Number a, lua_Number b) {
  lua_Number m;
  UNUSED(L);
  luai_nummod(L, a, b, m);
  return m;
}

aotarith(luaV_aotadd, intop(+, ib, ic), luai_numadd(L, nb, nc), TM_ADD)
aotarith(luaV_aotsub, intop(-, ib, ic), luai_numsub(L, nb, nc), TM_SUB)
aotarith(luaV_aotmul, intop(*, ib, ic), luai_nummul(L, nb, nc), TM_MUL)
aotarith(luaV_aotmod, luaV_mod(L, ib, ic), aotnummod(L, nb, nc), TM_MOD)
aotarith(luaV_aotidiv, luaV_div(L, ib, ic), luai_numidiv(L, nb, nc), TM_IDIV)

/* those always of floats */
#define aotfloat(name,n,tm) \
void name (lua_State *L, StkId ra, const TValue *rb, const TValue *rc) { \
  lua_Number nb; lua_Number nc; \
  if (tonumber(rb, &nb) && tonumber(rc, &nc)) { setfltvalue(ra, n); } \
  else { luaT_trybinTM(L, rb, rc, ra, tm); } }

aotfloat(luaV_aotdiv, luai_numdiv(L, nb, nc), TM_DIV)
aotfloat(luaV_aotpow, luai_numpow(L, nb, nc), TM_POW)

/* and of integers */
#define aotbits(name,i,tm) \
void name (lua_State *L, StkId ra, const TValue *rb, const TValue *rc) { \
  lua_Integer ib; lua_Integer ic; \
  if (tointeger(rb, &ib) && tointeger(rc, &ic)) { setivalue(ra, i); } \
  else { luaT_trybinTM(L, rb, rc, ra, tm); } }

aotbits(luaV_aotband, intop(&, ib, ic), TM_BAND)
aotbits(luaV_aotbor, intop(|, ib, ic), TM_BOR)
aotbits(luaV_aotbxor, intop(^, ib, ic), TM_BXOR)
aotbits(luaV_aotshl, luaV_shiftl(ib, ic), TM_SHL)
aotbits(luaV_aotshr, luaV_shiftl(ib, -ic), TM_SHR)

void luaV_aotunm (lua_State *L, StkId ra, const TValue *rb) {
  lua_Number nb;
  if (ttisinteger(rb)) { setivalue(ra, intop(-, 0, ivalue(rb))); }
  else if (tonumber(rb, &nb)) { setfltvalue(ra, luai_numunm(L, nb)); }
  else { luaT_trybinTM(L, rb, rb, ra, TM_UNM); }
}

void luaV_aotbnot (lua_State *L, StkId ra, const TValue *rb) {
  lua_Integer ib;
  if (tointeger(rb, &ib)) { setivalue(ra, intop(^, ~l_castS2U(0), ib)); }
  else { luaT_trybinTM(L, rb, rb, ra, TM_BNOT); }
}


/* 'checkGC', 'c' the limit of the live values (the stack may move) */
#define aotcheckGC(L,c) \
	luaC_condGC(L, L->top = (c), L->top = L->ci->top)

/* OP_NEWTABLE, its sizes given */
void luaV_aotnewtable (lua_State *L, StkId ra, unsigned int nasize,
                       unsigned int nhsize) {
  Table *t = luaH_new(L);
  sethvalue(L, ra, t);
  luaH_size(L, t, nasize, nhsize);
  aotcheckGC(L, ra + 1);
}


/* OP_NEWTABLE, and all of the OP_SETLISTs after it: a list (ltable.h) */
void luaV_aotnumbers (lua_State *L, StkId ra, const unsigned short *n) {
  Table *t = luaH_new(L);
  sethvalue(L, ra, t);
  luaH_list(L, t, n, NULL);
  aotcheckGC(L, ra + 1);
}

/* and all that's put in it: a table of constants (lobject.h) */
void luaV_aotliteral (lua_State *L, StkId ra, TString **strs,
                      const unsigned short *n) {
  Table *t = luaH_new(L);
  sethvalue(L, ra, t);
  luaH_list(L, t, n, strs);
  aotcheckGC(L, ra + 1);
}

/* OP_NEWTABLE of one whose names are known, as { x = a, y = b } is: with its
   nodes, 2^'lsize' of them, for the OP_SETTABLEs after it to fill, each
   where Lua would have it in the end (the app's literals.rs) */
void luaV_aotrecord (lua_State *L, StkId ra, int lsize, int lastfree) {
  Table *t = luaH_new(L);
  sethvalue(L, ra, t);
  luaH_record(L, t, lsize, lastfree);
  aotcheckGC(L, ra + 1);
}

/* one of those: 'at' is its node, and in its upper half what's 'next' of it */
void luaV_aotput (lua_State *L, const TValue *t, int at, TString *s,
                  const TValue *val) {
  Table *h = hvalue(t);
  Node *n = gnode(h, at & 0xFFFF);
  TValue key;
  setsvalue(L, &key, s);
  setobj2t(L, gval(n), val);
  setnodekey(L, n, &key);
  gnext(n) = at >> 16;
  if (isblack(obj2gco(h))) luaC_barrierback_(L, h);
}


/* OP_CONCAT: its registers */
void luaV_aotconcat (lua_State *L, int a, int b, int c) {
  StkId ra; StkId rb;
  L->top = L->ci->u.l.base + c + 1;
  luaV_concat(L, c - b + 1);
  ra = L->ci->u.l.base + a;  /* (it may have moved the stack) */
  rb = L->ci->u.l.base + b;
  setobjs2s(L, ra, rb);
  aotcheckGC(L, (ra >= rb ? ra + 1 : rb));
  L->top = L->ci->top;
}


/* OP_FORLOOP: whether it goes on */
int luaV_aotforloop (lua_State *L, StkId ra) {
  UNUSED(L);
  if (ttisinteger(ra)) {
    lua_Integer step = ivalue(ra + 2);
    lua_Integer idx = intop(+, ivalue(ra), step);
    lua_Integer limit = ivalue(ra + 1);
    if ((0 < step) ? (idx <= limit) : (limit <= idx)) {
      chgivalue(ra, idx);
      setivalue(ra + 3, idx);
      return 1;
    }
  }
  else {
    lua_Number step = fltvalue(ra + 2);
    lua_Number idx = luai_numadd(L, fltvalue(ra), step);
    lua_Number limit = fltvalue(ra + 1);
    if (luai_numlt(0, step) ? luai_numle(idx, limit)
                            : luai_numle(limit, idx)) {
      chgfltvalue(ra, idx);
      setfltvalue(ra + 3, idx);
      return 1;
    }
  }
  return 0;
}


/* OP_TFORCALL: a table's next, or the next of its list, as nearly all
   loops ask for, with no call, which took ten times as long */
void luaV_aottforcall (lua_State *L, StkId ra, int c) {
  StkId cb = ra + 3;
  if (ttislcf(ra) && ttistable(ra + 1) && L->hookmask == 0) {
    Table *t = hvalue(ra + 1);
    if (fvalue(ra) == luaB_next) {
      setobjs2s(L, cb, ra + 2);
      if (!luaH_next(L, t, cb)) {
        setnilvalue(cb);
        setnilvalue(cb + 1);
      }
      for (; c > 2; c--) setnilvalue(cb + c - 1);
      return;
    }
    if (fvalue(ra) == luaB_ipairsaux && ttisinteger(ra + 2)) {
      lua_Integer i = intop(+, ivalue(ra + 2), 1);
      const TValue *v = luaH_getint(t, i);
      if (!ttisnil(v) || fasttm(L, t->metatable, TM_INDEX) == NULL) {
        if (ttisnil(v)) { setnilvalue(cb); }
        else setivalue(cb, i);
        setobj2s(L, cb + 1, v);
        for (; c > 2; c--) setnilvalue(cb + c - 1);
        return;
      }
    }
  }
  setobjs2s(L, cb + 2, ra + 2);
  setobjs2s(L, cb + 1, ra + 1);
  setobjs2s(L, cb, ra);
  L->top = cb + 3;
  luaD_call(L, cb, c);
  L->top = L->ci->top;
}


typedef struct AotBuffer {
  const char *s;
  size_t size;
} AotBuffer;

static const char *aotreader (lua_State *L, void *ud, size_t *size) {
  AotBuffer *b = (AotBuffer *)ud;
  UNUSED(L);
  *size = b->size;
  b->size = 0;
  return (*size == 0) ? NULL : b->s;
}

/* 'p' and the functions it makes (in their order, depth first) given
   their code, from functions[n] on, and their script's strings (as their
   constants, which they have none of); how many there were */
static int aotattach (Proto *p, const lua_AotFunction *functions, int count,
                      int n, TString **strings, const char *end) {
  int i;
  if (n < count) {
    /* its code goes to the next one's, the last's to 'end', if the
       compiler has them in their order */
    const char *code = (const char *)functions[n];
    const char *next = (n + 1 < count) ? (const char *)functions[n + 1] : end;
    p->aot = functions[n];
    p->aotsize = (next > code) ? (unsigned int)(next - code) : 0;
    p->aotnumber = cast(unsigned short, n);
  }
  p->k = (TValue *)strings;
  n++;
  for (i = 0; i < p->sizep; i++)
    n = aotattach(p->p[i], functions, count, n, strings, end);
  return n;
}

/* function 'n''s other form, and its size (0: it isn't known) */
static lua_AotFunction aotother (const lua_AotTyped *typed, int n,
                                 unsigned int *size) {
  const char *code = (const char *)typed->others[n];
  const char *next = NULL;
  for (n++; next == NULL && n < typed->count; n++)
    next = (const char *)typed->others[n];
  *size = (next > code) ? (unsigned int)(next - code) : 0;
  return (lua_AotFunction)code;
}

/* all that have another form have it */
static void aotothers (Proto *p, const lua_AotTyped *typed) {
  int i;
  if (typed->others[p->aotnumber] != NULL)
    p->aot = aotother(typed, p->aotnumber, &p->aotsize);
  for (i = 0; i < p->sizep; i++)
    aotothers(p->p[i], typed);
}

typedef struct AotStringsMade {
  const char *texts;
  const unsigned int *lengths;
  int n;
  int globals;
  const lua_AotTyped *typed;
} AotStringsMade;

/* a script's strings made, kept by the collector from the first */
static int aotstrings (lua_State *L) {
  AotStringsMade *m = (AotStringsMade *)lua_touserdata(L, 1);
  global_State *g = G(L);
  size_t size = sizeaotstrings(m->n, m->globals, m->typed ? m->typed->nlinks : 0);
  AotStrings *a = (AotStrings *)luaM_malloc(L, size);
  const char *text = m->texts;
  int i;
  memset(a, 0, size);
  a->size = m->n;
  a->globals = m->globals;
  a->fixed = 0;
  a->typed = m->typed;
  a->ready = AOT_LOADING;
  for (i = 0; i < m->globals; i++)
    a->s[AOT_GLOBAL * i + 2] = (TString *)&aotnone;
  if (m->typed != NULL) {
    const void **links = (const void **)&a->s[aotstringat(a, m->n)];
    a->links = links;
    for (i = 0; i < m->typed->nlinks; i++)
      links[i] = gN64LuaNatives[m->typed->links[i]];
  }
  a->next = g->aotstrings;
  g->aotstrings = a;
  for (; a->n < m->n; a->n++) {
    a->s[aotstringat(a, a->n)] = luaS_newlstr(L, text, m->lengths[a->n]);
    text += m->lengths[a->n];
#if defined(TARGET_N64)
    if (a->n % 32 == 31) n64_lua_apart_alone();
#endif
  }
  return 0;
}

/*
** A compiled script: its strings made (from 'texts', each 'lengths'
** long: its constants, which its prototypes don't keep), then its functions' prototypes (its bytecode without
** its instructions, constants or debug information) loaded as lua_load
** does, each given its code (all its functions', in their order, depth
** first); pushes its main function (else the error). 'typed': what those
** of its functions that have a typed form need, if it's of this game (its
** other forms are run, if it isn't).
*/
int luaV_aotload (lua_State *L, const char *protos, size_t size,
                  const lua_AotFunction *functions, int count,
                  const char *texts, const unsigned int *lengths,
                  int nstrings, int nglobals, const lua_AotTyped *typed,
                  const char *name) {
  AotBuffer b;
  AotStringsMade m;
  TString **strings;
  int status;
  m.texts = texts;
  m.lengths = lengths;
  m.n = nstrings;
  m.globals = nglobals;
  m.typed = (typed != NULL && typed->known == gN64LuaKnown) ? typed : NULL;
  lua_pushcfunction(L, aotstrings);
  lua_pushlightuserdata(L, &m);
  status = lua_pcall(L, 1, 0, 0);
  if (status != LUA_OK)
    return status;
  strings = G(L)->aotstrings->s;
  b.s = protos;
  b.size = size;
  status = lua_load(L, aotreader, &b, name, "b");
  if (status == LUA_OK &&
      aotattach(clLvalue(L->top - 1)->p, functions, count, 0, strings,
                (const char *)__builtin_return_address(0)) != count) {
    lua_pop(L, 1);
    lua_pushfstring(L, "%s: its functions and their code don't match", name);
    status = LUA_ERRSYNTAX;
  }
  if (status == LUA_OK && typed != NULL && m.typed == NULL)
    aotothers(clLvalue(L->top - 1)->p, typed);
  return status;
}

/* the script just loaded (its main function pushed): 'draws', 'count' of
   its functions, are those that only draw */
static int aotdraws (Proto *p, const lua_AotDraws *draws, int count, int n) {
  int i;
  for (i = 0; i < count; i++) {
    if (draws[i].function == n)
      p->aotdraws = cast_byte(i + 1);
  }
  n++;
  for (i = 0; i < p->sizep; i++)
    n = aotdraws(p->p[i], draws, count, n);
  return n;
}

void luaV_aotdraws (lua_State *L, const lua_AotDraws *draws, int count) {
  G(L)->aotstrings->draws = draws;
  aotdraws(clLvalue(L->top - 1)->p, draws, count, 0);
}

const lua_AotDraws *luaV_aotdrawsof (const Proto *p) {
  return &aotstringsof(p->k)->draws[p->aotdraws - 1];
}


/*
** {======================================================
** Typed forms (the app's convert/typed.rs): what they call, and when they
** are run
** =======================================================
*/

/* a script's main function is run: its _ENV */
void luaV_aotstart (lua_State *L, LClosure *cl) {
  AotStrings *a = aotstringsof(cl->p->k);
  UNUSED(L);
  if (cl->nupvalues > 0 && ttistable(cl->upvals[0]->v))
    a->env = hvalue(cl->upvals[0]->v);
}

static int aotgranted (lua_State *L, AotStrings *a, const lua_AotGranted *g) {
  Table *globals = hvalue(luaH_getint(hvalue(&G(L)->l_registry),
                                      LUA_RIDX_GLOBALS));
  const TString *name = a->s[g->name];
  const TValue *v = shortstr(a->env, name);
  if (ttisnil(v)) v = shortstr(globals, name);
  return aotis(L, v, name, g);
}

/*
** The scripts loaded have run: those of whose typed functions take nothing
** for granted that isn't so have them run from now on. Whether all have.
*/
int luaV_aotready (lua_State *L) {
  AotStrings *a;
  int i, all = 1;
  for (a = G(L)->aotstrings; a != NULL; a = a->next) {
    if (a->typed == NULL || a->ready != AOT_LOADING) continue;
    if (a->env == NULL) { all = 0; continue; }  /* (it hasn't run) */
    a->ready = AOT_READY;
    for (i = 0; i < a->typed->ngranted; i++) {
      const lua_AotGranted *g = &a->typed->granted[i];
      int is = aotgranted(L, a, g);
      if (is <= 0) {  /* (not there yet: perhaps of a script to come) */
        if (is == 0) luai_aotrefused(getstr(a->s[g->name]));
        a->ready = (is == 0) ? AOT_REFUSED : AOT_LOADING;
        all = 0;
        break;
      }
      a->s[g->name]->extra |= AOT_GRANTED;
    }
    if (a->ready == AOT_READY) aotfindall(L, a);
#if defined(TARGET_N64)
    n64_apart_pause();  /* (none of the script's functions is running) */
#endif
  }
  return all;
}

/* the function goes on in its other form from instruction 'pc', as something
   wasn't what it took it for: too often, and that form is its only one from
   then on (each some seconds, half of the times are forgotten: n64/src/
   lua_code.c) */
#define AOT_BAILS	200
void luaV_aotbail (lua_State *L, CallInfo *ci, int pc) {
  Proto *p = clLvalue(ci->func)->p;
  const lua_AotTyped *typed = aotstringsof(p->k)->typed;
  ci->u.l.savedpc = (const Instruction *)(size_t)pc;
  if (p->aotbails < AOT_BAILS && ++p->aotbails == AOT_BAILS) {
    unsigned int size;
    lua_AotFunction other = aotother(typed, p->aotnumber, &size);
    luaV_aotgiveup(p, other, size);
  }
  typed->others[p->aotnumber](L, ci);
}

/* and as its script is still loading, or a global isn't found yet; or as
   what its script took for granted isn't so (any more) */
void luaV_aotunready (lua_State *L, CallInfo *ci, int pc) {
  Proto *p = clLvalue(ci->func)->p;
  AotStrings *a = aotstringsof(p->k);
  if (a->ready == AOT_REFUSED) {
    if (p->aotbails < AOT_BAILS) p->aotbails = AOT_BAILS - 1;
    luaV_aotbail(L, ci, pc);
    return;
  }
  if (a->ready == AOT_READY) aotfindall(L, a);
  ci->u.l.savedpc = (const Instruction *)(size_t)pc;
  a->typed->others[p->aotnumber](L, ci);
}

/* where t[key] is, till anything's done to Lua's tables: in one, or 'to' */
const TValue *luaV_aotindex (lua_State *L, const TValue *t, TString *s,
                             StkId to) {
  ptrdiff_t at;
  if (ttistable(t)) {
    const Table *h = hvalue(t);
    const TValue *slot = shortstrof(h, s);
    if (!ttisnil(slot) || h->metatable == NULL || h->synced != NULL)
      return slot;
  }
  at = savestack(L, to);
  luaV_aotgetstr(L, t, s, to);
  return restorestack(L, at);
}

const TValue *luaV_aotindexint (lua_State *L, const TValue *t, int i,
                                StkId to) {
  ptrdiff_t at;
  if (ttistable(t)) {
    const Table *h = hvalue(t);
    const TValue *slot;
    /* (a sync table has no numbers of its own) */
    if (h->synced != NULL) return luaH_getint(h->synced, i);
    slot = luaH_getint(hvalue(t), i);
    if (!ttisnil(slot) || h->metatable == NULL) return slot;
  }
  at = savestack(L, to);
  luaV_aotgetint(L, t, i, to);
  return restorestack(L, at);
}

const TValue *luaV_aotindexkey (lua_State *L, const TValue *t, TValue *key,
                                StkId to) {
  ptrdiff_t at;
  if (ttistable(t)) {
    const TValue *slot = luaH_get(hvalue(t), key);
    if (!ttisnil(slot) || hvalue(t)->metatable == NULL) return slot;
  }
  at = savestack(L, to);
  luaV_aotget(L, t, key, to);
  return restorestack(L, at);
}

/* '#o' of a table with no metatable, or a string; -1: something else's */
int luaV_aotlength (const TValue *o) {
  if (ttistable(o)) {
    if (hvalue(o)->metatable == NULL) return cast_int(luaH_getn(hvalue(o)));
  }
  else if (ttisstring(o)) return cast_int(vslen(o));
  return -1;
}

/* 'table.insert(t, v)'; 0: it isn't a plain table */
int luaV_aotinsert (lua_State *L, const TValue *t, const TValue *v) {
  TValue what;
  Table *h;
  if (!ttistable(t) || hvalue(t)->metatable != NULL) return 0;
  h = hvalue(t);
  setobj(L, &what, v);  /* (it may be in this one, which may grow) */
  luaH_setint(L, h, luaH_getn(h) + 1, &what);
  luaC_barrierback(L, h, &what);
  return 1;
}

int luaV_aoteqint (const TValue *o, int i) {
  if (ttisinteger(o)) return ivalue(o) == i;
  return ttisfloat(o) && luai_numeq(fltvalue(o), cast_num(i));
}

int luaV_aoteqnum (const TValue *o, lua_Number n) {
  lua_Integer i;
  if (ttisfloat(o)) return luai_numeq(fltvalue(o), n);
  return ttisinteger(o) && n == l_floor(n) &&
         lua_numbertointeger(n, &i) && i == ivalue(o);
}

/* a number, as a float that's just that */
int luaV_aotnumber (const TValue *o, lua_Number *n) {
  if (ttisfloat(o)) *n = fltvalue(o);
  else if (!ttisinteger(o)) return 0;
  else if (ivalue(o) == (int)ivalue(o)) *n = cast_num((int)ivalue(o));
  else if (!l_intfitsf(ivalue(o))) return 0;
  else *n = cast_num(ivalue(o));
  return 1;
}

/* a number, as coopdx's functions take one for an integer of 32 bits */
int luaV_aotinteger (const TValue *o, int *i) {
  if (ttisinteger(o)) *i = (int)(unsigned int)l_castS2U(ivalue(o));
  else if (ttisfloat(o) && fltvalue(o) > -2147483648.0 &&
           fltvalue(o) < 2147483648.0)
    *i = (int)fltvalue(o);
  else return 0;
  return 1;
}

/* }====================================================== */

#else
/*
** {==================================================================
** Function 'luaV_execute': main interpreter loop
** ===================================================================
*/


/*
** some macros for common tasks in 'luaV_execute'
*/


#define RA(i)	(base+GETARG_A(i))
#define RB(i)	check_exp(getBMode(GET_OPCODE(i)) == OpArgR, base+GETARG_B(i))
#define RC(i)	check_exp(getCMode(GET_OPCODE(i)) == OpArgR, base+GETARG_C(i))
#define RKB(i)	check_exp(getBMode(GET_OPCODE(i)) == OpArgK, \
	ISK(GETARG_B(i)) ? k+INDEXK(GETARG_B(i)) : base+GETARG_B(i))
#define RKC(i)	check_exp(getCMode(GET_OPCODE(i)) == OpArgK, \
	ISK(GETARG_C(i)) ? k+INDEXK(GETARG_C(i)) : base+GETARG_C(i))


/* execute a jump instruction */
#define dojump(ci,i,e) \
  { int a = GETARG_A(i); \
    if (a != 0) luaF_close(L, ci->u.l.base + a - 1); \
    ci->u.l.savedpc += GETARG_sBx(i) + e; }

/* for test instructions, execute the jump instruction that follows it */
#define donextjump(ci)	{ i = *ci->u.l.savedpc; dojump(ci, i, 1); }


#define Protect(x)	{ {x;}; base = ci->u.l.base; }

#define checkGC(L,c)  \
	{ luaC_condGC(L, L->top = (c),  /* limit of live values */ \
                         Protect(L->top = ci->top));  /* restore top */ \
           luai_threadyield(L); }


/* fetch an instruction and prepare its execution */
#define vmfetch()	{ \
  i = *(ci->u.l.savedpc++); \
  if (L->hookmask & (LUA_MASKLINE | LUA_MASKCOUNT)) \
    Protect(luaG_traceexec(L)); \
  ra = RA(i); /* WARNING: any stack reallocation invalidates 'ra' */ \
  lua_assert(base == ci->u.l.base); \
  lua_assert(base <= L->top && L->top < L->stack + L->stacksize); \
}

#define vmdispatch(o)	switch(o)
#define vmcase(l)	case l:
#define vmbreak		break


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



void luaV_execute (lua_State *L) {
  CallInfo *ci = L->ci;
  LClosure *cl;
  TValue *k;
  StkId base;
  ci->callstatus |= CIST_FRESH;  /* fresh invocation of 'luaV_execute" */
 newframe:  /* reentry point when frame changes (call/return) */
  lua_assert(ci == L->ci);
  cl = clLvalue(ci->func);  /* local reference to function's closure */
  k = cl->p->k;  /* local reference to function's constant table */
  base = ci->u.l.base;  /* local copy of function's base */
  /* main loop of interpreter */
  for (;;) {
    Instruction i;
    StkId ra;
    vmfetch();
    vmdispatch (GET_OPCODE(i)) {
      vmcase(OP_MOVE) {
        setobjs2s(L, ra, RB(i));
        vmbreak;
      }
      vmcase(OP_LOADK) {
        TValue *rb = k + GETARG_Bx(i);
        setobj2s(L, ra, rb);
        vmbreak;
      }
      vmcase(OP_LOADKX) {
        TValue *rb;
        lua_assert(GET_OPCODE(*ci->u.l.savedpc) == OP_EXTRAARG);
        rb = k + GETARG_Ax(*ci->u.l.savedpc++);
        setobj2s(L, ra, rb);
        vmbreak;
      }
      vmcase(OP_LOADBOOL) {
        setbvalue(ra, GETARG_B(i));
        if (GETARG_C(i)) ci->u.l.savedpc++;  /* skip next instruction (if C) */
        vmbreak;
      }
      vmcase(OP_LOADNIL) {
        int b = GETARG_B(i);
        do {
          setnilvalue(ra++);
        } while (b--);
        vmbreak;
      }
      vmcase(OP_GETUPVAL) {
        int b = GETARG_B(i);
        setobj2s(L, ra, cl->upvals[b]->v);
        vmbreak;
      }
      vmcase(OP_GETTABUP) {
        TValue *upval = cl->upvals[GETARG_B(i)]->v;
        TValue *rc = RKC(i);
        gettableProtected(L, upval, rc, ra);
        vmbreak;
      }
      vmcase(OP_GETTABLE) {
        StkId rb = RB(i);
        TValue *rc = RKC(i);
        gettableProtected(L, rb, rc, ra);
        vmbreak;
      }
      vmcase(OP_SETTABUP) {
        TValue *upval = cl->upvals[GETARG_A(i)]->v;
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        settableProtected(L, upval, rb, rc);
        vmbreak;
      }
      vmcase(OP_SETUPVAL) {
        UpVal *uv = cl->upvals[GETARG_B(i)];
        setobj(L, uv->v, ra);
        luaC_upvalbarrier(L, uv);
        vmbreak;
      }
      vmcase(OP_SETTABLE) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        settableProtected(L, ra, rb, rc);
        vmbreak;
      }
      vmcase(OP_NEWTABLE) {
        int b = GETARG_B(i);
        int c = GETARG_C(i);
        Table *t = luaH_new(L);
        sethvalue(L, ra, t);
        if (b != 0 || c != 0)
          luaH_resize(L, t, luaO_fb2int(b), luaO_fb2int(c));
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_SELF) {
        const TValue *aux;
        StkId rb = RB(i);
        TValue *rc = RKC(i);
        TString *key = tsvalue(rc);  /* key must be a string */
        setobjs2s(L, ra + 1, rb);
        if (luaV_fastget(L, rb, key, aux, luaH_getstr)) {
          setobj2s(L, ra, aux);
        }
        else Protect(luaV_finishget(L, rb, rc, ra, aux));
        vmbreak;
      }
      vmcase(OP_ADD) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (ttisinteger(rb) && ttisinteger(rc)) {
          lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc);
          setivalue(ra, intop(+, ib, ic));
        }
        else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_numadd(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_ADD)); }
        vmbreak;
      }
      vmcase(OP_SUB) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (ttisinteger(rb) && ttisinteger(rc)) {
          lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc);
          setivalue(ra, intop(-, ib, ic));
        }
        else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_numsub(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_SUB)); }
        vmbreak;
      }
      vmcase(OP_MUL) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (ttisinteger(rb) && ttisinteger(rc)) {
          lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc);
          setivalue(ra, intop(*, ib, ic));
        }
        else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_nummul(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_MUL)); }
        vmbreak;
      }
      vmcase(OP_DIV) {  /* float division (always with floats) */
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_numdiv(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_DIV)); }
        vmbreak;
      }
      vmcase(OP_BAND) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Integer ib; lua_Integer ic;
        if (tointeger(rb, &ib) && tointeger(rc, &ic)) {
          setivalue(ra, intop(&, ib, ic));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_BAND)); }
        vmbreak;
      }
      vmcase(OP_BOR) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Integer ib; lua_Integer ic;
        if (tointeger(rb, &ib) && tointeger(rc, &ic)) {
          setivalue(ra, intop(|, ib, ic));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_BOR)); }
        vmbreak;
      }
      vmcase(OP_BXOR) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Integer ib; lua_Integer ic;
        if (tointeger(rb, &ib) && tointeger(rc, &ic)) {
          setivalue(ra, intop(^, ib, ic));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_BXOR)); }
        vmbreak;
      }
      vmcase(OP_SHL) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Integer ib; lua_Integer ic;
        if (tointeger(rb, &ib) && tointeger(rc, &ic)) {
          setivalue(ra, luaV_shiftl(ib, ic));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_SHL)); }
        vmbreak;
      }
      vmcase(OP_SHR) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Integer ib; lua_Integer ic;
        if (tointeger(rb, &ib) && tointeger(rc, &ic)) {
          setivalue(ra, luaV_shiftl(ib, -ic));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_SHR)); }
        vmbreak;
      }
      vmcase(OP_MOD) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (ttisinteger(rb) && ttisinteger(rc)) {
          lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc);
          setivalue(ra, luaV_mod(L, ib, ic));
        }
        else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          lua_Number m;
          luai_nummod(L, nb, nc, m);
          setfltvalue(ra, m);
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_MOD)); }
        vmbreak;
      }
      vmcase(OP_IDIV) {  /* floor division */
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (ttisinteger(rb) && ttisinteger(rc)) {
          lua_Integer ib = ivalue(rb); lua_Integer ic = ivalue(rc);
          setivalue(ra, luaV_div(L, ib, ic));
        }
        else if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_numidiv(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_IDIV)); }
        vmbreak;
      }
      vmcase(OP_POW) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        lua_Number nb; lua_Number nc;
        if (tonumber(rb, &nb) && tonumber(rc, &nc)) {
          setfltvalue(ra, luai_numpow(L, nb, nc));
        }
        else { Protect(luaT_trybinTM(L, rb, rc, ra, TM_POW)); }
        vmbreak;
      }
      vmcase(OP_UNM) {
        TValue *rb = RB(i);
        lua_Number nb;
        if (ttisinteger(rb)) {
          lua_Integer ib = ivalue(rb);
          setivalue(ra, intop(-, 0, ib));
        }
        else if (tonumber(rb, &nb)) {
          setfltvalue(ra, luai_numunm(L, nb));
        }
        else {
          Protect(luaT_trybinTM(L, rb, rb, ra, TM_UNM));
        }
        vmbreak;
      }
      vmcase(OP_BNOT) {
        TValue *rb = RB(i);
        lua_Integer ib;
        if (tointeger(rb, &ib)) {
          setivalue(ra, intop(^, ~l_castS2U(0), ib));
        }
        else {
          Protect(luaT_trybinTM(L, rb, rb, ra, TM_BNOT));
        }
        vmbreak;
      }
      vmcase(OP_NOT) {
        TValue *rb = RB(i);
        int res = l_isfalse(rb);  /* next assignment may change this value */
        setbvalue(ra, res);
        vmbreak;
      }
      vmcase(OP_LEN) {
        Protect(luaV_objlen(L, ra, RB(i)));
        vmbreak;
      }
      vmcase(OP_CONCAT) {
        int b = GETARG_B(i);
        int c = GETARG_C(i);
        StkId rb;
        L->top = base + c + 1;  /* mark the end of concat operands */
        Protect(luaV_concat(L, c - b + 1));
        ra = RA(i);  /* 'luaV_concat' may invoke TMs and move the stack */
        rb = base + b;
        setobjs2s(L, ra, rb);
        checkGC(L, (ra >= rb ? ra + 1 : rb));
        L->top = ci->top;  /* restore top */
        vmbreak;
      }
      vmcase(OP_JMP) {
        dojump(ci, i, 0);
        vmbreak;
      }
      vmcase(OP_EQ) {
        TValue *rb = RKB(i);
        TValue *rc = RKC(i);
        Protect(
          if (luaV_equalobj(L, rb, rc) != GETARG_A(i))
            ci->u.l.savedpc++;
          else
            donextjump(ci);
        )
        vmbreak;
      }
      vmcase(OP_LT) {
        Protect(
          if (luaV_lessthan(L, RKB(i), RKC(i)) != GETARG_A(i))
            ci->u.l.savedpc++;
          else
            donextjump(ci);
        )
        vmbreak;
      }
      vmcase(OP_LE) {
        Protect(
          if (luaV_lessequal(L, RKB(i), RKC(i)) != GETARG_A(i))
            ci->u.l.savedpc++;
          else
            donextjump(ci);
        )
        vmbreak;
      }
      vmcase(OP_TEST) {
        if (GETARG_C(i) ? l_isfalse(ra) : !l_isfalse(ra))
            ci->u.l.savedpc++;
          else
          donextjump(ci);
        vmbreak;
      }
      vmcase(OP_TESTSET) {
        TValue *rb = RB(i);
        if (GETARG_C(i) ? l_isfalse(rb) : !l_isfalse(rb))
          ci->u.l.savedpc++;
        else {
          setobjs2s(L, ra, rb);
          donextjump(ci);
        }
        vmbreak;
      }
      vmcase(OP_CALL) {
        int b = GETARG_B(i);
        int nresults = GETARG_C(i) - 1;
        if (b != 0) L->top = ra+b;  /* else previous instruction set top */
        if (luaD_precall(L, ra, nresults)) {  /* C function? */
          if (nresults >= 0)
            L->top = ci->top;  /* adjust results */
          Protect((void)0);  /* update 'base' */
        }
        else {  /* Lua function */
          ci = L->ci;
          goto newframe;  /* restart luaV_execute over new Lua function */
        }
        vmbreak;
      }
      vmcase(OP_TAILCALL) {
        int b = GETARG_B(i);
        if (b != 0) L->top = ra+b;  /* else previous instruction set top */
        lua_assert(GETARG_C(i) - 1 == LUA_MULTRET);
        if (luaD_precall(L, ra, LUA_MULTRET)) {  /* C function? */
          Protect((void)0);  /* update 'base' */
        }
        else {
          /* tail call: put called frame (n) in place of caller one (o) */
          CallInfo *nci = L->ci;  /* called frame */
          CallInfo *oci = nci->previous;  /* caller frame */
          StkId nfunc = nci->func;  /* called function */
          StkId ofunc = oci->func;  /* caller function */
          /* last stack slot filled by 'precall' */
          StkId lim = nci->u.l.base + getproto(nfunc)->numparams;
          int aux;
          /* close all upvalues from previous call */
          if (cl->p->sizep > 0) luaF_close(L, oci->u.l.base);
          /* move new frame into old one */
          for (aux = 0; nfunc + aux < lim; aux++)
            setobjs2s(L, ofunc + aux, nfunc + aux);
          oci->u.l.base = ofunc + (nci->u.l.base - nfunc);  /* correct base */
          oci->top = L->top = ofunc + (L->top - nfunc);  /* correct top */
          oci->u.l.savedpc = nci->u.l.savedpc;
          oci->callstatus |= CIST_TAIL;  /* function was tail called */
          ci = L->ci = oci;  /* remove new frame */
          lua_assert(L->top == oci->u.l.base + getproto(ofunc)->maxstacksize);
          goto newframe;  /* restart luaV_execute over new Lua function */
        }
        vmbreak;
      }
      vmcase(OP_RETURN) {
        int b = GETARG_B(i);
        if (cl->p->sizep > 0) luaF_close(L, base);
        b = luaD_poscall(L, ci, ra, (b != 0 ? b - 1 : cast_int(L->top - ra)));
        if (ci->callstatus & CIST_FRESH)  /* local 'ci' still from callee */
          return;  /* external invocation: return */
        else {  /* invocation via reentry: continue execution */
          ci = L->ci;
          if (b) L->top = ci->top;
          lua_assert(isLua(ci));
          lua_assert(GET_OPCODE(*((ci)->u.l.savedpc - 1)) == OP_CALL);
          goto newframe;  /* restart luaV_execute over new Lua function */
        }
      }
      vmcase(OP_FORLOOP) {
        if (ttisinteger(ra)) {  /* integer loop? */
          lua_Integer step = ivalue(ra + 2);
          lua_Integer idx = intop(+, ivalue(ra), step); /* increment index */
          lua_Integer limit = ivalue(ra + 1);
          if ((0 < step) ? (idx <= limit) : (limit <= idx)) {
            ci->u.l.savedpc += GETARG_sBx(i);  /* jump back */
            chgivalue(ra, idx);  /* update internal index... */
            setivalue(ra + 3, idx);  /* ...and external index */
          }
        }
        else {  /* floating loop */
          lua_Number step = fltvalue(ra + 2);
          lua_Number idx = luai_numadd(L, fltvalue(ra), step); /* inc. index */
          lua_Number limit = fltvalue(ra + 1);
          if (luai_numlt(0, step) ? luai_numle(idx, limit)
                                  : luai_numle(limit, idx)) {
            ci->u.l.savedpc += GETARG_sBx(i);  /* jump back */
            chgfltvalue(ra, idx);  /* update internal index... */
            setfltvalue(ra + 3, idx);  /* ...and external index */
          }
        }
        vmbreak;
      }
      vmcase(OP_FORPREP) {
        TValue *init = ra;
        TValue *plimit = ra + 1;
        TValue *pstep = ra + 2;
        lua_Integer ilimit;
        int stopnow;
        if (ttisinteger(init) && ttisinteger(pstep) &&
            forlimit(plimit, &ilimit, ivalue(pstep), &stopnow)) {
          /* all values are integer */
          lua_Integer initv = (stopnow ? 0 : ivalue(init));
          setivalue(plimit, ilimit);
          setivalue(init, intop(-, initv, ivalue(pstep)));
        }
        else {  /* try making all values floats */
          lua_Number ninit; lua_Number nlimit; lua_Number nstep;
          if (!tonumber(plimit, &nlimit))
            luaG_runerror(L, "'for' limit must be a number");
          setfltvalue(plimit, nlimit);
          if (!tonumber(pstep, &nstep))
            luaG_runerror(L, "'for' step must be a number");
          setfltvalue(pstep, nstep);
          if (!tonumber(init, &ninit))
            luaG_runerror(L, "'for' initial value must be a number");
          setfltvalue(init, luai_numsub(L, ninit, nstep));
        }
        ci->u.l.savedpc += GETARG_sBx(i);
        vmbreak;
      }
      vmcase(OP_TFORCALL) {
        StkId cb = ra + 3;  /* call base */
        setobjs2s(L, cb+2, ra+2);
        setobjs2s(L, cb+1, ra+1);
        setobjs2s(L, cb, ra);
        L->top = cb + 3;  /* func. + 2 args (state and index) */
        Protect(luaD_call(L, cb, GETARG_C(i)));
        L->top = ci->top;
        i = *(ci->u.l.savedpc++);  /* go to next instruction */
        ra = RA(i);
        lua_assert(GET_OPCODE(i) == OP_TFORLOOP);
        goto l_tforloop;
      }
      vmcase(OP_TFORLOOP) {
        l_tforloop:
        if (!ttisnil(ra + 1)) {  /* continue loop? */
          setobjs2s(L, ra, ra + 1);  /* save control variable */
           ci->u.l.savedpc += GETARG_sBx(i);  /* jump back */
        }
        vmbreak;
      }
      vmcase(OP_SETLIST) {
        int n = GETARG_B(i);
        int c = GETARG_C(i);
        unsigned int last;
        Table *h;
        if (n == 0) n = cast_int(L->top - ra) - 1;
        if (c == 0) {
          lua_assert(GET_OPCODE(*ci->u.l.savedpc) == OP_EXTRAARG);
          c = GETARG_Ax(*ci->u.l.savedpc++);
        }
        h = hvalue(ra);
        last = ((c-1)*LFIELDS_PER_FLUSH) + n;
        if (last > h->sizearray)  /* needs more space? */
          luaH_resizearray(L, h, last);  /* preallocate it at once */
        for (; n > 0; n--) {
          TValue *val = ra+n;
          luaH_setint(L, h, last--, val);
          luaC_barrierback(L, h, val);
        }
        L->top = ci->top;  /* correct top (in case of previous open call) */
        vmbreak;
      }
      vmcase(OP_CLOSURE) {
        Proto *p = cl->p->p[GETARG_Bx(i)];
        LClosure *ncl = getcached(p, cl->upvals, base);  /* cached closure */
        if (ncl == NULL)  /* no match? */
          pushclosure(L, p, cl->upvals, base, ra);  /* create a new one */
        else
          setclLvalue(L, ra, ncl);  /* push cashed closure */
        checkGC(L, ra + 1);
        vmbreak;
      }
      vmcase(OP_VARARG) {
        int b = GETARG_B(i) - 1;  /* required results */
        int j;
        int n = cast_int(base - ci->func) - cl->p->numparams - 1;
        if (n < 0)  /* less arguments than parameters? */
          n = 0;  /* no vararg arguments */
        if (b < 0) {  /* B == 0? */
          b = n;  /* get all var. arguments */
          Protect(luaD_checkstack(L, n));
          ra = RA(i);  /* previous call may change the stack */
          L->top = ra + n;
        }
        for (j = 0; j < b && j < n; j++)
          setobjs2s(L, ra + j, base - n + j);
        for (; j < b; j++)  /* complete required results with nil */
          setnilvalue(ra + j);
        vmbreak;
      }
      vmcase(OP_EXTRAARG) {
        lua_assert(0);
        vmbreak;
      }
    }
  }
}

#endif

/* }================================================================== */

