/*
** $Id: ltable.c,v 2.118.1.4 2018/06/08 16:22:51 roberto Exp $
** Lua tables (hash)
** See Copyright Notice in lua.h
*/

#define ltable_c
#define LUA_CORE

#include "lprefix.h"


/*
** Implementation of tables (aka arrays, objects, or hash tables).
** Tables keep its elements in two parts: an array part and a hash part.
** Non-negative integer keys are all candidates to be kept in the array
** part. The actual size of the array is the largest 'n' such that
** more than half the slots between 1 and n are in use.
** Hash uses a mix of chained scatter table with Brent's variation.
** A main invariant of these tables is that, if an element is not
** in its main position (i.e. the 'original' position that its hash gives
** to it), then the colliding element is in its own main position.
** Hence even when the load factor reaches 100%, performance remains good.
*/

#include <math.h>
#include <string.h>
#include <limits.h>

#include "lua.h"

#include "ldebug.h"
#include "ldo.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lrows.h"
#include "lstate.h"
#include "lstring.h"
#include "ltable.h"
#include "lvm.h"
#if defined(LUA_AOT) && defined(TARGET_N64)
#include <stddef.h>
const void *n64_paging_peek(const void *from, unsigned int size);
#endif


/*
** Maximum size of array part (MAXASIZE) is 2^MAXABITS. MAXABITS is
** the largest integer such that MAXASIZE fits in an unsigned int.
*/
#define MAXABITS	cast_int(sizeof(int) * CHAR_BIT - 1)
#define MAXASIZE	(1u << MAXABITS)

/*
** Maximum size of hash part is 2^MAXHBITS. MAXHBITS is the largest
** integer such that 2^MAXHBITS fits in a signed int. (Note that the
** maximum number of elements in a table, 2^MAXABITS + 2^MAXHBITS, still
** fits comfortably in an unsigned int.)
*/
#if defined(LUA_AOT)
#define MAXHBITS	14	/* a node's 'next' is a short */
#else
#define MAXHBITS	(MAXABITS - 1)
#endif


#define hashpow2(t,n)		(gnode(t, lmod((n), sizenode(t))))

#define hashstr(t,str)		hashpow2(t, (str)->hash)
#define hashboolean(t,p)	hashpow2(t, p)
#define hashint(t,i)		hashpow2(t, i)


/*
** for some types, it is better to avoid modulus by power of 2, as
** they tend to have many 2 factors.
*/
#define hashmod(t,n)	(gnode(t, ((n) % ((sizenode(t)-1)|1))))


#define hashpointer(t,p)	hashmod(t, point2uint(p))


#define dummynode		(&dummynode_)

static const Node dummynode_ = {
#if defined(LUA_AOT)
  {NILCONSTANT, 0, LUA_TNIL, {NULL}}
#else
  {NILCONSTANT},  /* value */
  {{NILCONSTANT, 0}}  /* key */
#endif
};


/*
** Hash for floating-point numbers.
** The main computation should be just
**     n = frexp(n, &i); return (n * INT_MAX) + i
** but there are some numerical subtleties.
** In a two-complement representation, INT_MAX does not has an exact
** representation as a float, but INT_MIN does; because the absolute
** value of 'frexp' is smaller than 1 (unless 'n' is inf/NaN), the
** absolute value of the product 'frexp * -INT_MIN' is smaller or equal
** to INT_MAX. Next, the use of 'unsigned int' avoids overflows when
** adding 'i'; the use of '~u' (instead of '-u') avoids problems with
** INT_MIN.
*/
#if !defined(l_hashfloat)
static int l_hashfloat (lua_Number n) {
  int i;
  lua_Integer ni;
  n = l_mathop(frexp)(n, &i) * -cast_num(INT_MIN);
  if (!lua_numbertointeger(n, &ni)) {  /* is 'n' inf/-inf/NaN? */
    lua_assert(luai_numisnan(n) || l_mathop(fabs)(n) == cast_num(HUGE_VAL));
    return 0;
  }
  else {  /* normal case */
    unsigned int u = cast(unsigned int, i) + cast(unsigned int, ni);
    return cast_int(u <= cast(unsigned int, INT_MAX) ? u : ~u);
  }
}
#endif


/*
** returns the 'main' position of an element in a table (that is, the index
** of its hash value)
*/
static Node *mainposition (const Table *t, const TValue *key) {
  switch (ttype(key)) {
    case LUA_TNUMINT:
      return hashint(t, ivalue(key));
    case LUA_TNUMFLT:
      return hashmod(t, l_hashfloat(fltvalue(key)));
    case LUA_TSHRSTR:
      return hashstr(t, tsvalue(key));
    case LUA_TLNGSTR:
      return hashpow2(t, luaS_hashlongstr(tsvalue(key)));
    case LUA_TBOOLEAN:
      return hashboolean(t, bvalue(key));
    case LUA_TLIGHTUSERDATA:
      return hashpointer(t, pvalue(key));
    case LUA_TLCF:
      return hashpointer(t, fvalue(key));
    default:
      lua_assert(!ttisdeadkey(key));
      return hashpointer(t, gcvalue(key));
  }
}


/*
** returns the index for 'key' if 'key' is an appropriate key to live in
** the array part of the table, 0 otherwise.
*/
static unsigned int arrayindex (const TValue *key) {
  if (ttisinteger(key)) {
    lua_Integer k = ivalue(key);
    if (0 < k && (lua_Unsigned)k <= MAXASIZE)
      return cast(unsigned int, k);  /* 'key' is an appropriate array index */
  }
  return 0;  /* 'key' did not match some condition */
}


/*
** returns the index of a 'key' for table traversals. First goes all
** elements in the array part, then elements in the hash part. The
** beginning of a traversal is signaled by 0.
*/
static unsigned int findindex (lua_State *L, Table *t, StkId key) {
  unsigned int i;
  if (ttisnil(key)) return 0;  /* first iteration */
  i = arrayindex(key);
  if (i != 0 && i <= t->sizearray)  /* is 'key' inside array part? */
    return i;  /* yes; that's the index */
  else {
    int nx;
    TValue aux;
    Node *n = mainposition(t, key);
    for (;;) {  /* check whether 'key' is somewhere in the chain */
      const TValue *k = nodekey(n, &aux);
      /* key may be dead already, but it is ok to use it in 'next' */
      if (luaV_rawequalobj(k, key) ||
            (ttisdeadkey(k) && iscollectable(key) &&
             deadvalue(k) == gcvalue(key))) {
        i = cast_int(n - gnode(t, 0));  /* key index in hash table */
        /* hash elements are numbered after array ones */
        return (i + 1) + t->sizearray;
      }
      nx = gnext(n);
      if (nx == 0)
        luaG_runerror(L, "invalid key to 'next'");  /* key not found */
      else n += nx;
    }
  }
}


#if defined(LUA_AOT)
/* (the state its memory is asked of: a look-up is given none) */
static lua_State *lists;

/* 't', a new table, the list 'n' */
void luaH_list (lua_State *L, Table *t, const unsigned short *n,
                TString **strs) {
  lists = G(L)->mainthread;
  t->array = (TValue *)n;
  t->strs = strs;
  invalidateTMcache(t);  /* (it may have a metatable's fields) */
}

/* The next of a literal's 16-bit words, read from the cartridge 64 bytes at a
   time where its page isn't in memory (n64/src/paging.c) */
typedef struct Words { const unsigned short *next, *has; int left; } Words;
static unsigned int word (Words *w) {
  if (w->left == 0) {
#if defined(TARGET_N64)
    w->has = (const unsigned short *)n64_paging_peek(w->next, 64);
    w->left = 32;
#else
    w->has = w->next;
    w->left = 1;
#endif
    w->next += w->left;
  }
  w->left--;
  return *w->has++;
}
static int long_word (Words *w) {
  unsigned int high = word(w);
  return (int)(high << 16 | word(w));
}

/* what a key or a value of it is (the app's literals.rs) */
enum { LIT_FALSE, LIT_TRUE, LIT_SHORT, LIT_INT, LIT_FLOAT, LIT_STRING,
       LIT_TABLE, LIT_NUMBERS, LIT_EMPTY };
static void constant (Words *w, int kind, const unsigned short *in,
                      TString **strs, TValue *to) {
  switch (kind) {
    case LIT_FALSE: case LIT_TRUE: setbvalue(to, kind); break;
    case LIT_SHORT: setivalue(to, (short)word(w)); break;
    case LIT_INT: setivalue(to, long_word(w)); break;
    case LIT_FLOAT: {
      union { unsigned long long bits; double is; } n;
      n.bits = (unsigned int)long_word(w);
      n.bits = n.bits << 32 | (unsigned int)long_word(w);
      setfltvalue(to, n.is);
      break;
    }
    case LIT_STRING: {
      TString *s = strs[word(w)];
      setsvalue(lists, to, s);
      break;
    }
    default: {  /* another table, as this one was: how far on it is */
      Table *t = luaH_new(lists);
      if (kind != LIT_EMPTY)
        luaH_list(lists, t, in + long_word(w), kind == LIT_TABLE ? strs : NULL);
      sethvalue(lists, to, t);
      break;
    }
  }
}

static void setnodevector (lua_State *L, Table *t, unsigned int size);
struct Kept;
typedef struct Literal {
  Table *t;
  const unsigned short *from;
  TString **strs;
  struct Kept *kept;
} Literal;
static void write_literal (lua_State *L, void *ud) {
  const Literal *of = (const Literal *)ud;
  Words w = { of->from, NULL, 0 };
  unsigned int narray = word(&w), nhash = word(&w), hashed = word(&w);
  unsigned int listed = word(&w), i;
  luaH_size(L, of->t, narray, nhash);
  for (i = 0; i < hashed; i++) {
    unsigned int kinds = word(&w);
    TValue key, value, *to;
    constant(&w, kinds & 15, of->from, of->strs, &key);
    constant(&w, kinds >> 4, of->from, of->strs, &value);
    to = luaH_newkey(L, of->t, &key);
    setobj2t(L, to, &value);
  }
  for (i = 0; i < listed; i++) {
    TValue value;
    constant(&w, word(&w), of->from, of->strs, &value);
    setobj2t(L, &of->t->array[i], &value);
  }
}

/* One made each time its function is run is looked into as often: from the
   second time on, its array and nodes as they are when they're made, copied for
   the next, a tenth of what making them takes; of tables in it, where they are
   (a light userdata, or a light C function: a list of numbers) */
#define KEPT		16
#define KEPT_MOST	512  /* bytes of each */
static struct Kept {
  char *parts;  /* NULL: it's been looked into once */
  unsigned int sizearray;
  int nodes, lastfree, tables, again;
} kept[KEPT];
static const unsigned short *keptfrom[KEPT];
#define keptsize(k) \
  ((k)->sizearray * sizeof(TValue) + (k)->nodes * sizeof(Node))

static void forget_literal (global_State *g, int i) {
  struct Kept *k = &kept[i];
  if (k->parts != NULL) (*g->frealloc)(g->ud, k->parts, keptsize(k), 0);
  k->parts = NULL;
  keptfrom[i] = NULL;
}
void luaH_forget (lua_State *L) {
  int i;
  for (i = 0; i < KEPT; i++) forget_literal(G(L), i);
}

/* the place of the one at 'from'; else one for it, of one that hasn't been
   looked into again since the last time it could have been its */
static struct Kept *keptof (const unsigned short *from) {
  static int next = 0;
  int i;
  for (i = 0; i < KEPT; i++) {
    if (keptfrom[i] == from) {
      kept[i].again = 1;
      return &kept[i];
    }
  }
  while (kept[next].again) {
    kept[next].again = 0;
    next = (next + 1) % KEPT;
  }
  i = next;
  next = (next + 1) % KEPT;
  forget_literal(G(lists), i);
  keptfrom[i] = from;
  return &kept[i];
}

static void keep_literal (struct Kept *k, const Table *t) {
  global_State *g = G(lists);
  unsigned int i;
  k->sizearray = t->sizearray;
  k->nodes = allocsizenode(t);
  k->lastfree = isdummy(t) ? 0 : cast_int(t->lastfree - t->node);
  k->tables = 0;
  if (keptsize(k) == 0 || keptsize(k) > KEPT_MOST) return;
  k->parts = (char *)(*g->frealloc)(g->ud, NULL, 0, keptsize(k));
  if (k->parts == NULL) return;  /* (it's done without) */
  memcpy(k->parts, t->array, k->sizearray * sizeof(TValue));
  memcpy((TValue *)k->parts + k->sizearray, t->node, k->nodes * sizeof(Node));
  for (i = 0; i < k->sizearray + k->nodes; i++) {
    TValue *v = (i < k->sizearray) ? (TValue *)k->parts + i
      : gval((Node *)((TValue *)k->parts + k->sizearray) + (i - k->sizearray));
    if (ttistable(v)) {
      const Table *in = hvalue(v);
      k->tables++;
      if (in->array != NULL && in->strs == NULL) {
        setfvalue(v, cast(lua_CFunction, in->array));
      }
      else setpvalue(v, in->array);
    }
  }
}

static void copy_literal (lua_State *L, void *ud) {
  const Literal *of = (const Literal *)ud;
  const struct Kept *k = of->kept;
  Table *t = of->t;
  unsigned int i;
  if (k->sizearray > 0) {
    t->array = luaM_newvector(L, k->sizearray, TValue);
    t->sizearray = k->sizearray;
    memcpy(t->array, k->parts, k->sizearray * sizeof(TValue));
  }
  if (k->nodes > 0) {
    t->node = luaM_newvector(L, k->nodes, Node);
    t->lsizenode = cast_byte(luaO_ceillog2(k->nodes));
    t->lastfree = gnode(t, k->lastfree);
    memcpy(t->node, (TValue *)k->parts + k->sizearray, k->nodes * sizeof(Node));
  }
  for (i = 0; k->tables > 0 && i < k->sizearray + k->nodes; i++) {
    TValue *v = (i < k->sizearray) ? &t->array[i]
                                   : gval(gnode(t, i - k->sizearray));
    if (ttislightuserdata(v) || ttislcf(v)) {
      Table *in = luaH_new(L);
      if (ttislcf(v)) luaH_list(L, in, (const unsigned short *)fvalue(v), NULL);
      else if (pvalue(v) != NULL)
        luaH_list(L, in, (const unsigned short *)pvalue(v), of->strs);
      sethvalue(L, v, in);
    }
  }
}

/* a table of constants with what its script writes in it, put there as it
   would; without the memory for it, as it was */
static void __attribute__((noinline)) literal (Table *t) {
  const unsigned short *from = (const unsigned short *)t->array;
  Literal of = { t, from, t->strs, NULL };
  if (isrows(t)) { luaR_expand(t); return; }
  of.kept = keptof(from);
  t->array = NULL;
  t->strs = NULL;
  if (isblack(obj2gco(t))) luaC_barrierback_(lists, t);
  if (luaD_rawrunprotected(lists, of.kept->parts != NULL ? copy_literal
                                  : write_literal, &of) != LUA_OK) {
    if (!isdummy(t)) luaM_freearray(lists, t->node, sizenode(t));
    luaM_freearray(lists, t->array, t->sizearray);
    setnodevector(lists, t, 0);
    t->sizearray = 0;
    t->array = (TValue *)from;
    t->strs = of.strs;
    luaD_throw(lists, LUA_ERRMEM);
  }
  if (of.kept->parts == NULL && of.kept->again) keep_literal(of.kept, t);
}

/* a list's table with its numbers */
static void __attribute__((noinline)) numbers (Table *t) {
  const laot_Numbers *n = luaH_numbers(t);
  if (t->strs != NULL) { literal(t); return; }
  unsigned int i, count = laot_count(n);
  TValue *array = luaM_newvector(lists, count, TValue);
  for (i = 0; i < count; i++) {
    setivalue(&array[i], n->sign ? (short)n->of[i] : n->of[i]);
  }
  t->array = array;
  t->sizearray = count;
}
#define islist(t)	__builtin_expect(luaH_numbers(t) != NULL, 0)
#define fill(t)	{ if (islist(t)) numbers(t); }
/* one of lrows.h's, which some of these know, and leave as it is */
#define islong(t)	(islist(t) && isrows(t))
#define fillshort(t)	{ if (islist(t) && !isrows(t)) numbers(t); }

#else
#define fill(t)	{ (void)0; }
#endif


int luaH_next (lua_State *L, Table *t, StkId key) {
  unsigned int i;
#if defined(LUA_AOT)
  if (islong(t)) { if (luaR_next(L, t, key)) return 1; }
  else fill(t);
#endif
  i = findindex(L, t, key);  /* find original element */
  for (; i < t->sizearray; i++) {  /* try first array part */
    if (!ttisnil(&t->array[i])) {  /* a non-nil value? */
      setivalue(key, i + 1);
      setobj2s(L, key+1, &t->array[i]);
      return 1;
    }
  }
  for (i -= t->sizearray; cast_int(i) < sizenode(t); i++) {  /* hash part */
    if (!ttisnil(gval(gnode(t, i)))) {  /* a non-nil value? */
      TValue aux;
      setobj2s(L, key, nodekey(gnode(t, i), &aux));
      setobj2s(L, key+1, gval(gnode(t, i)));
      return 1;
    }
  }
  return 0;  /* no more elements */
}


/*
** {=============================================================
** Rehash
** ==============================================================
*/

/*
** Compute the optimal size for the array part of table 't'. 'nums' is a
** "count array" where 'nums[i]' is the number of integers in the table
** between 2^(i - 1) + 1 and 2^i. 'pna' enters with the total number of
** integer keys in the table and leaves with the number of keys that
** will go to the array part; return the optimal size.
*/
static unsigned int computesizes (unsigned int nums[], unsigned int *pna) {
  int i;
  unsigned int twotoi;  /* 2^i (candidate for optimal size) */
  unsigned int a = 0;  /* number of elements smaller than 2^i */
  unsigned int na = 0;  /* number of elements to go to array part */
  unsigned int optimal = 0;  /* optimal size for array part */
  /* loop while keys can fill more than half of total size */
  for (i = 0, twotoi = 1;
       twotoi > 0 && *pna > twotoi / 2;
       i++, twotoi *= 2) {
    if (nums[i] > 0) {
      a += nums[i];
      if (a > twotoi/2) {  /* more than half elements present? */
        optimal = twotoi;  /* optimal size (till now) */
        na = a;  /* all elements up to 'optimal' will go to array part */
      }
    }
  }
  lua_assert((optimal == 0 || optimal / 2 < na) && na <= optimal);
  *pna = na;
  return optimal;
}


static int countint (const TValue *key, unsigned int *nums) {
  unsigned int k = arrayindex(key);
  if (k != 0) {  /* is 'key' an appropriate array index? */
    nums[luaO_ceillog2(k)]++;  /* count as such */
    return 1;
  }
  else
    return 0;
}


/*
** Count keys in array part of table 't': Fill 'nums[i]' with
** number of keys that will go into corresponding slice and return
** total number of non-nil keys.
*/
static unsigned int numusearray (const Table *t, unsigned int *nums) {
  int lg;
  unsigned int ttlg;  /* 2^lg */
  unsigned int ause = 0;  /* summation of 'nums' */
  unsigned int i = 1;  /* count to traverse all array keys */
  /* traverse each slice */
  for (lg = 0, ttlg = 1; lg <= MAXABITS; lg++, ttlg *= 2) {
    unsigned int lc = 0;  /* counter */
    unsigned int lim = ttlg;
    if (lim > t->sizearray) {
      lim = t->sizearray;  /* adjust upper limit */
      if (i > lim)
        break;  /* no more elements to count */
    }
    /* count elements in range (2^(lg - 1), 2^lg] */
    for (; i <= lim; i++) {
      if (!ttisnil(&t->array[i-1]))
        lc++;
    }
    nums[lg] += lc;
    ause += lc;
  }
  return ause;
}


static int numusehash (const Table *t, unsigned int *nums, unsigned int *pna) {
  int totaluse = 0;  /* total number of elements */
  int ause = 0;  /* elements added to 'nums' (can go to array part) */
  int i = sizenode(t);
  while (i--) {
    Node *n = &t->node[i];
    if (!ttisnil(gval(n))) {
      TValue aux;
      ause += countint(nodekey(n, &aux), nums);
      totaluse++;
    }
  }
  *pna += ause;
  return totaluse;
}


static void setarrayvector (lua_State *L, Table *t, unsigned int size) {
  unsigned int i;
  luaM_reallocvector(L, t->array, t->sizearray, size, TValue);
  for (i=t->sizearray; i<size; i++)
     setnilvalue(&t->array[i]);
  t->sizearray = size;
}


static void setnodevector (lua_State *L, Table *t, unsigned int size) {
  if (size == 0) {  /* no elements to hash part? */
    t->node = cast(Node *, dummynode);  /* use common 'dummynode' */
    t->lsizenode = 0;
    t->lastfree = NULL;  /* signal that it is using dummy node */
  }
  else {
    int i;
    int lsize = luaO_ceillog2(size);
    if (lsize > MAXHBITS)
      luaG_runerror(L, "table overflow");
    size = twoto(lsize);
    t->node = luaM_newvector(L, size, Node);
    for (i = 0; i < (int)size; i++) {
      Node *n = gnode(t, i);
      gnext(n) = 0;
      setkeynil(n);
      setnilvalue(gval(n));
    }
    t->lsizenode = cast_byte(lsize);
    t->lastfree = gnode(t, size);  /* all positions are free */
  }
}


typedef struct {
  Table *t;
  unsigned int nhsize;
} AuxsetnodeT;


static void auxsetnode (lua_State *L, void *ud) {
  AuxsetnodeT *asn = cast(AuxsetnodeT *, ud);
  setnodevector(L, asn->t, asn->nhsize);
}


void luaH_resize (lua_State *L, Table *t, unsigned int nasize,
                                          unsigned int nhsize) {
  unsigned int i;
  int j;
  AuxsetnodeT asn;
  unsigned int oldasize;
  int oldhsize;
  Node *nold;
#if defined(LUA_AOT)
  int kept = aotkept(t);
  t->flags &= ~AOT_KEPT;
  if (!islong(t) || nasize > 0)
#endif
  fill(t);
  oldhsize = allocsizenode(t);
  nold = t->node;  /* save old hash ... */
  oldasize = t->sizearray;
  if (nasize > oldasize)  /* array part must grow? */
    setarrayvector(L, t, nasize);
  /* create new hash part with appropriate size */
  asn.t = t; asn.nhsize = nhsize;
  if (luaD_rawrunprotected(L, auxsetnode, &asn) != LUA_OK) {  /* mem. error? */
#if defined(LUA_AOT)
    if (islong(t)) rowsof(t)->later = rowsof(t)->asize;
    if (nasize > oldasize)  /* (a long list's 'array' isn't one) */
#endif
    setarrayvector(L, t, oldasize);  /* array back to its original size */
#if defined(LUA_AOT)
    t->flags |= kept;
#endif
    luaD_throw(L, LUA_ERRMEM);  /* rethrow memory error */
  }
#if defined(LUA_AOT)
  if (islong(t)) rowsof(t)->asize = rowsof(t)->later;
#endif
  if (nasize < oldasize) {  /* array part must shrink? */
    TValue *array = t->array;
    t->sizearray = nasize;
    if (nasize == 0) t->array = NULL;  /* (else it'd be a list: lobject.h) */
    /* re-insert elements from vanishing slice */
    for (i=nasize; i<oldasize; i++) {
      if (!ttisnil(&array[i]))
        luaH_setint(L, t, i + 1, &array[i]);
    }
    /* shrink array */
    luaM_reallocvector(L, array, oldasize, nasize, TValue);
    t->array = array;
  }
  /* re-insert elements from hash part */
  for (j = oldhsize - 1; j >= 0; j--) {
    Node *old = nold + j;
    if (!ttisnil(gval(old))) {
      /* doesn't need barrier/invalidate cache, as entry was
         already present in the table */
      TValue aux;
#if defined(LUA_AOT)
      if (ttisshrstring(nodekey(old, &aux))) {  /* (none has two places) */
        TValue *to = luaH_newkey(L, t, &aux);
        setobjt2t(L, to, gval(old));
        continue;
      }
#endif
      setobjt2t(L, luaH_set(L, t, nodekey(old, &aux)), gval(old));
    }
  }
  if (oldhsize > 0)  /* not the dummy node? */
    luaM_freearray(L, nold, cast(size_t, oldhsize)); /* free old hash */
#if defined(LUA_AOT)
  if (kept) luaV_aotreplaceall(L);
#endif
}


#if defined(LUA_AOT)
/* a new table's parts, of these sizes: 'luaH_resize' with nothing to keep */
void luaH_size (lua_State *L, Table *t, unsigned int nasize,
                                        unsigned int nhsize) {
  if (nasize > 0)
    setarrayvector(L, t, nasize);
  if (nhsize > 0)
    setnodevector(L, t, nhsize);
}


/* a table made with the nodes its script fills one by one, each where it's
   going to be (the app's literals.rs), and how far down they're taken */
void luaH_record (lua_State *L, Table *t, int lsize, int lastfree) {
  setnodevector(L, t, twoto(lsize));
  t->lastfree = gnode(t, lastfree);
  invalidateTMcache(t);
}


/* what 't' has, in the new table 'to' as it is there: as big, each where it
   was */
void luaH_copy (lua_State *L, const Table *t, Table *to) {
  if (t->strs != NULL) literal(cast(Table *, t));  /* (its tables are both's) */
  luaH_size(L, to, t->sizearray, allocsizenode(t));
  invalidateTMcache(to);
  if (islist(t))
    to->array = t->array;
  if (t->sizearray > 0)
    memcpy(to->array, t->array, t->sizearray * sizeof(TValue));
  if (!isdummy(t)) {
    memcpy(to->node, t->node, sizenode(t) * sizeof(Node));
    to->lastfree = to->node + (t->lastfree - t->node);
  }
}
#endif


void luaH_resizearray (lua_State *L, Table *t, unsigned int nasize) {
  int nsize = allocsizenode(t);
  luaH_resize(L, t, nasize, nsize);
}

/*
** nums[i] = number of keys 'k' where 2^(i - 1) < k <= 2^i
*/
static void rehash (lua_State *L, Table *t, const TValue *ek) {
  unsigned int asize;  /* optimal size for array part */
  unsigned int na;  /* number of keys in the array part */
  unsigned int nums[MAXABITS + 1];
  int i;
  int totaluse;
  for (i = 0; i <= MAXABITS; i++) nums[i] = 0;  /* reset counts */
#if defined(LUA_AOT)
  if (islong(t)) na = luaR_count(t, nums);
  else
#endif
  na = numusearray(t, nums);  /* count keys in array part */
  totaluse = na;  /* all those keys are integer keys */
  totaluse += numusehash(t, nums, &na);  /* count keys in hash part */
  /* count extra key */
  na += countint(ek, nums);
  totaluse++;
  /* compute new size for array part */
  asize = computesizes(nums, &na);
#if defined(LUA_AOT)
  if (islong(t) || t->sizearray >= ROWS_LEAST) {  /* (lrows.h) */
    if (luaR_resize(L, t, asize)) asize = 0;
  }
#endif
  /* resize the table to new computed sizes */
  luaH_resize(L, t, asize, totaluse - na);
}



/*
** }=============================================================
*/


Table *luaH_new (lua_State *L) {
  GCObject *o = luaC_newobj(L, LUA_TTABLE, sizeof(Table));
  Table *t = gco2t(o);
  t->metatable = NULL;
  t->flags = 0x3F;  /* (but AOT_KEPT and AOT_BEHIND) */
  t->synced = NULL;
  t->strs = NULL;
  t->array = NULL;
  t->sizearray = 0;
  setnodevector(L, t, 0);
  return t;
}


void luaH_free (lua_State *L, Table *t) {
#if defined(LUA_AOT)
  if (aotkept(t)) luaV_aotforget(L, t);
  if (islong(t)) luaR_free(L, t);
#endif
  if (!isdummy(t))
    luaM_freearray(L, t->node, cast(size_t, sizenode(t)));
  if (t->sizearray > 0)
    luaM_freearray(L, t->array, t->sizearray);
  luaM_free(L, t);
}


static Node *getfreepos (Table *t) {
  if (!isdummy(t)) {
    while (t->lastfree > t->node) {
      t->lastfree--;
      if (keyisnil(t->lastfree))
        return t->lastfree;
    }
  }
  return NULL;  /* could not find a free place */
}



/*
** inserts a new key into a hash table; first, check whether key's main
** position is free. If not, check whether colliding node is in its main
** position or not: if it is not, move colliding node to an empty place and
** put new key in its main position; otherwise (colliding node is in its main
** position), new key goes to an empty position.
*/
TValue *luaH_newkey (lua_State *L, Table *t, const TValue *key) {
  Node *mp;
  TValue aux;
#if defined(LUA_AOT)
  const TString *moved = NULL;  /* a name whose place the new one takes */
  TValue was;
  t->synced = NULL;  /* (it may have other names than its own now) */
  fillshort(t);
#endif
  if (ttisnil(key)) luaG_runerror(L, "table index is nil");
  else if (ttisfloat(key)) {
    lua_Integer k;
    if (luaV_tointeger(key, &k, 0)) {  /* does index fit in an integer? */
      setivalue(&aux, k);
      key = &aux;  /* insert it as an integer */
    }
    else if (luai_numisnan(fltvalue(key)))
      luaG_runerror(L, "table index is NaN");
  }
#if defined(LUA_AOT)
  if (islong(t) && arrayindex(key) - 1 < rowsof(t)->asize)
    return luaR_new(L, t, arrayindex(key));
#endif
  mp = mainposition(t, key);
  if (!ttisnil(gval(mp)) || isdummy(t)) {  /* main position is taken? */
    Node *othern;
    TValue okey;
    Node *f = getfreepos(t);  /* get a free place */
    if (f == NULL) {  /* cannot find a free place? */
      rehash(L, t, key);  /* grow table */
      /* whatever called 'newkey' takes care of TM cache */
      return luaH_set(L, t, key);  /* insert key into grown table */
    }
    lua_assert(!isdummy(t));
    othern = mainposition(t, nodekey(mp, &okey));
    if (othern != mp) {  /* is colliding node out of its main position? */
      /* yes; move colliding node into free position */
      while (othern + gnext(othern) != mp)  /* find previous */
        othern += gnext(othern);
      gnext(othern) = cast_int(f - othern);  /* rechain to point to 'f' */
      *f = *mp;  /* copy colliding node into free pos. (mp->next also goes) */
      if (gnext(mp) != 0) {
        gnext(f) += cast_int(mp - f);  /* correct 'next' */
        gnext(mp) = 0;  /* now 'mp' is free */
      }
      setnilvalue(gval(mp));
#if defined(LUA_AOT)
      if (ttisshrstring(&okey)) moved = tsvalue(&okey);
#endif
    }
    else {  /* colliding node is in its own main position */
      /* new node will go into free position */
      if (gnext(mp) != 0)
        gnext(f) = cast_int((mp + gnext(mp)) - f);  /* chain new position */
      else lua_assert(gnext(f) == 0);
      gnext(mp) = cast_int(f - mp);
      mp = f;
    }
  }
#if defined(LUA_AOT)
  if (aotkept(t)) {
    if (moved == NULL && ttisshrstring(nodekey(mp, &was)))
      moved = tsvalue(&was);
    setnodekey(L, mp, key);
    if (moved != NULL) luaV_aotreplace(L, moved);
    luaV_aotgets(L, t, key, gval(mp), 1);
  }
#endif
  setnodekey(L, mp, key);
  luaC_barrierback(L, t, key);
  lua_assert(ttisnil(gval(mp)));
  return gval(mp);
}


/*
** search function for integers
*/
const TValue *luaH_getint (Table *t, lua_Integer key) {
  /* (1 <= key && key <= t->sizearray) */
  if (l_castS2U(key) - 1 < t->sizearray)
    return &t->array[key - 1];
#if defined(LUA_AOT)
  else if (islist(t) && !isrows(t)) {
    numbers(t);
    return luaH_getint(t, key);
  }
#endif
  else {
    Node *n;
#if defined(LUA_AOT)
    if (islong(t)) {
      const TValue *v = luaR_get(t, key);
      if (v != NULL) return v;
    }
#endif
    n = hashint(t, key);
    for (;;) {  /* check whether 'key' is somewhere in the chain */
      if (keyisint(n, key))
        return gval(n);  /* that's it */
      else {
        int nx = gnext(n);
        if (nx == 0) break;
        n += nx;
      }
    }
    return luaO_nilobject;
  }
}


/*
** search function for short strings
*/
const TValue *luaH_getshortstr (Table *t, TString *key) {
  Node *n = hashstr(t, key);
  lua_assert(key->tt == LUA_TSHRSTR);
  for (;;) {  /* check whether 'key' is somewhere in the chain */
    if (keyisshrstr(n, key))
      return gval(n);  /* that's it */
    else {
      int nx = gnext(n);
      if (nx == 0) {
#if defined(LUA_AOT)
        if (t->strs != NULL && !isrows(t)) {
          literal(t);
          return luaH_getshortstr(t, key);
        }
#endif
        return luaO_nilobject;  /* not found */
      }
      n += nx;
    }
  }
}


/*
** "Generic" get version. (Not that generic: not valid for integers,
** which may be in array part, nor for floats with integral values.)
*/
static const TValue *getgeneric (Table *t, const TValue *key) {
  TValue aux;
  Node *n;
#if defined(LUA_AOT)
  if (t->strs != NULL && !isrows(t)) literal(t);
#endif
  n = mainposition(t, key);
  for (;;) {  /* check whether 'key' is somewhere in the chain */
    if (luaV_rawequalobj(nodekey(n, &aux), key))
      return gval(n);  /* that's it */
    else {
      int nx = gnext(n);
      if (nx == 0)
        return luaO_nilobject;  /* not found */
      n += nx;
    }
  }
}


const TValue *luaH_getstr (Table *t, TString *key) {
  if (key->tt == LUA_TSHRSTR)
    return luaH_getshortstr(t, key);
  else {  /* for long strings, use generic case */
    TValue ko;
    setsvalue(cast(lua_State *, NULL), &ko, key);
    return getgeneric(t, &ko);
  }
}


/*
** main search function
*/
const TValue *luaH_get (Table *t, const TValue *key) {
  switch (ttype(key)) {
    case LUA_TSHRSTR: return luaH_getshortstr(t, tsvalue(key));
    case LUA_TNUMINT: return luaH_getint(t, ivalue(key));
    case LUA_TNIL: return luaO_nilobject;
    case LUA_TNUMFLT: {
      lua_Integer k;
      if (luaV_tointeger(key, &k, 0)) /* index is int? */
        return luaH_getint(t, k);  /* use specialized version */
      /* else... */
    }  /* FALLTHROUGH */
    default:
      return getgeneric(t, key);
  }
}


/*
** beware: when using this function you probably need to check a GC
** barrier and invalidate the TM cache.
*/
TValue *luaH_set (lua_State *L, Table *t, const TValue *key) {
  const TValue *p = luaH_get(t, key);
  if (p != luaO_nilobject)
    return cast(TValue *, p);
  else return luaH_newkey(L, t, key);
}


void luaH_setint (lua_State *L, Table *t, lua_Integer key, TValue *value) {
  const TValue *p = luaH_getint(t, key);
  TValue *cell;
  if (p != luaO_nilobject)
    cell = cast(TValue *, p);
  else {
    TValue k;
    setivalue(&k, key);
    cell = luaH_newkey(L, t, &k);
  }
  setobj2t(L, cell, value);
}


static lua_Unsigned unbound_search (Table *t, lua_Unsigned j) {
  lua_Unsigned i = j;  /* i is zero or a present index */
  j++;
  /* find 'i' and 'j' such that i is present and j is not */
  while (!ttisnil(luaH_getint(t, j))) {
    i = j;
    if (j > l_castS2U(LUA_MAXINTEGER) / 2) {  /* overflow? */
      /* table was built with bad purposes: resort to linear search */
      i = 1;
      while (!ttisnil(luaH_getint(t, i))) i++;
      return i - 1;
    }
    j *= 2;
  }
  /* now do a binary search between them */
  while (j - i > 1) {
    lua_Unsigned m = (i+j)/2;
    if (ttisnil(luaH_getint(t, m))) j = m;
    else i = m;
  }
  return i;
}


/*
** Try to find a boundary in table 't'. A 'boundary' is an integer index
** such that t[i] is non-nil and t[i+1] is nil (and 0 if t[1] is nil).
*/
lua_Unsigned luaH_getn (Table *t) {
  unsigned int j = t->sizearray;
  if (j > 0 && ttisnil(&t->array[j - 1])) {
    /* there is a boundary in the array part: (binary) search for it */
    unsigned int i = 0;
    while (j - i > 1) {
      unsigned int m = (i+j)/2;
      if (ttisnil(&t->array[m - 1])) j = m;
      else i = m;
    }
    return i;
  }
  /* else must find a boundary in hash part */
#if defined(LUA_AOT)
  else if (islong(t)) {
    j = luaR_getn(t);
    if (j < rowsof(t)->asize || isdummy(t)) return j;
    return unbound_search(t, j);
  }
  else if (islist(t)) {
    if (t->strs == NULL) return laot_count(luaH_numbers(t));
    literal(t);
    return luaH_getn(t);
  }
#endif
  else if (isdummy(t))  /* hash part is empty? */
    return j;  /* that is easy... */
  else return unbound_search(t, j);
}



#if defined(LUA_DEBUG)

Node *luaH_mainposition (const Table *t, const TValue *key) {
  return mainposition(t, key);
}

int luaH_isdummy (const Table *t) { return isdummy(t); }

#endif
