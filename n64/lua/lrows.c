/*
** lrows.c
** Long lists, packed while nobody looks into them (lrows.h)
*/

#define lrows_c
#define LUA_CORE

#include "lprefix.h"


#include <limits.h>
#include <stddef.h>
#include <string.h>

#include "lua.h"

#include "ldo.h"
#include "lgc.h"
#include "lmem.h"
#include "lobject.h"
#include "lrows.h"
#include "lstate.h"
#include "ltable.h"
#include "ltm.h"


#if defined(LUA_AOT)

/* The last blocks looked into aren't packed, whatever the need: a compiled
   function has the last value it looked up by where it is, till it looks up
   another (the app's typed.rs) */
#define RECENT		16
#define COLUMNS		40  /* the most fields of a table that's packed */
#define MOST		2048  /* bytes of a packed block */
#define SHAPES		8  /* a list's */
#define REST		8  /* cycles */
#define CHOSEN		8  /* blocks a cycle packs, some 0.6 ms each */
#define HOT		2  /* cycles */
#define RAW		(ROWS * sizeof(TValue))
#if defined(TARGET_N64)
unsigned int n64_heap_left (void);  /* n64/src/libc.c */
#define scarce()	(n64_heap_left() < 0x40000)
#else
#define scarce()	0
#endif


LUAI_DDEF TString *const luaR_is[1] = { NULL };
static unsigned int looks = RECENT;  /* so far, into any of them */
static lua_State *state;  /* its memory is asked of (a look-up is given none) */
static lu_byte *scratch = NULL;  /* where a block is packed first */
static const RowsBlock *lent = NULL;  /* the one that is there still */
#if defined(N64_AUTOPLAY)
unsigned int luaR_did[2];  /* blocks packed, and unpacked, for the tests */
#define DID(i)	luaR_did[i]++
#else
#define DID(i)	((void)0)
#endif


/*
** {======================================================
** A block, packed
** =======================================================
*/

/* how a column's values are: all the same; whole numbers past the least of
   them; ones of 32 bits; floats that are the console's; whole numbers and
   floats, with as many places after the point at most; of one type; any */
enum { SAME, BYTES, SHORTS, WORDS, FLOATS, PLACES, VALUES, ANY };

typedef struct Column {
  int kind, tt, least, rows;
  int places, width;  /* PLACES': in bits, and a value's bytes */
  unsigned int floats;  /* which are, a bit each */
  const lu_byte *at;
} Column;

/* a float of 64 bits that's one of 32, as that; 0: it isn't. (By its bits: the
   console's processor stops at some of the numbers there are) */
static int narrow (lua_Unsigned n, unsigned int *to) {
  unsigned int high = (unsigned int)(n >> 32), low = (unsigned int)n;
  unsigned int e = high >> 20 & 0x7FF;
  if ((high & 0x7FFFFFFF) == 0 && low == 0) e = 896;  /* a zero */
  else if (e < 897 || e > 1150 || (low & 0x1FFFFFFF) != 0) return 0;
  *to = (high & 0x80000000) | (e - 896) << 23 | (high & 0xFFFFF) << 3 |
        low >> 29;
  return 1;
}

static lua_Unsigned wide (unsigned int f) {
  unsigned int e = f >> 23 & 0xFF;
  unsigned int high = f & 0x80000000;
  if (e != 0) high |= (e + 896) << 20 | (f >> 3 & 0xFFFFF);
  return (lua_Unsigned)high << 32 | f << 29;
}

/* Numbers as whole ones, each times two to the power of the places that the one
   with the most has (a ghost's rows, and between each two of them the mean): how
   many; -1: there are others than numbers, or one that has too many places or
   digits. (No float gets to the processor that it would stop at.) */
static int placesof (const Value *v, const lu_byte *tt, int rows, int *n,
                     unsigned int *floats) {
  int i, places = 0;
  *floats = 0;
  for (i = 0; i < rows; i++) {
    if (tt[i] == LUA_TNUMFLT) *floats |= 1u << i;
    else if (tt[i] != LUA_TNUMINT) return -1;
  }
#define exponent(i)	((int)(l_castS2U(v[i].i) >> 52 & 0x7FF) - 1023)
  for (i = 0; i < rows; i++) {
    lua_Number f;
    if (!(*floats >> i & 1) || v[i].i == 0) continue;
    if (exponent(i) < -14 || exponent(i) + places >= 30) return -1;
    for (f = v[i].n * (1 << places); (lua_Number)(int)f != f; f *= 2)
      if (++places > 14 || exponent(i) + places >= 30) return -1;
  }
  for (i = 0; i < rows; i++) {
    int most = 1 << (30 - places);
    if (*floats >> i & 1) {
      if (exponent(i) + places >= 30) return -1;
      n[i] = (int)(v[i].n * (1 << places));
    }
    else if (v[i].i > -most && v[i].i < most) n[i] = (int)v[i].i * (1 << places);
    else return -1;
  }
#undef exponent
  return places;
}

/* a column of these at 'to'; where it ends */
static lu_byte *packcolumn (lu_byte *to, const Value *v, const lu_byte *tt,
                            int rows) {
  int n[ROWS], places;
  unsigned int floats;
  int i, same = 1, alike = 1;
  for (i = 1; i < rows; i++) {
    alike &= tt[i] == tt[0];
    same &= v[i].i == v[0].i;
  }
  if (alike && same) {
    *to++ = SAME;
    *to++ = tt[0];
    memcpy(to, &v[0], sizeof(Value));
    return to + sizeof(Value);
  }
  if (alike && tt[0] == LUA_TNUMINT) {
    lua_Integer least = v[0].i, most = v[0].i;
    for (i = 1; i < rows; i++) {
      if (v[i].i < least) least = v[i].i;
      if (v[i].i > most) most = v[i].i;
    }
    if (least >= INT_MIN && most <= INT_MAX) {
      int from = (int)least;
      int kind = most - least < 0x100 ? BYTES
               : most - least < 0x10000 ? SHORTS : WORDS;
      *to++ = kind;
      if (kind != WORDS) {
        memcpy(to, &from, sizeof(from));
        to += sizeof(from);
      }
      for (i = 0; i < rows; i++) {
        int n = (int)v[i].i;
        unsigned short past = (unsigned short)(cast(unsigned int, n) - from);
        if (kind == BYTES) *to++ = (lu_byte)past;
        else if (kind == SHORTS) {
          memcpy(to, &past, sizeof(past));
          to += sizeof(past);
        }
        else {
          memcpy(to, &n, sizeof(n));
          to += sizeof(n);
        }
      }
      return to;
    }
  }
  else if ((places = placesof(v, tt, rows, n, &floats)) >= 0) {
    int least = n[0], most = n[0], width;
    for (i = 1; i < rows; i++) {
      if (n[i] < least) least = n[i];
      if (n[i] > most) most = n[i];
    }
    width = (most == least) ? 0 : (most - least < 0x100) ? 1
          : (most - least < 0x10000) ? 2 : 4;
    if (width < 4 || !alike) {  /* (else as floats, if they can be) */
      *to++ = PLACES;
      *to++ = cast_byte(places << 4 | width);
      memcpy(to, &floats, sizeof(floats));
      memcpy(to + sizeof(floats), &least, sizeof(least));
      to += sizeof(floats) + sizeof(least);
      for (i = 0; i < rows; i++) {
        unsigned int past = (unsigned int)(n[i] - least);
        unsigned short few = (unsigned short)past;
        if (width == 1) *to = (lu_byte)past;
        else if (width == 2) memcpy(to, &few, sizeof(few));
        else if (width == 4) memcpy(to, &past, sizeof(past));
        to += width;
      }
      return to;
    }
  }
  if (alike && tt[0] == LUA_TNUMFLT) {
    unsigned int f[ROWS];
    for (i = 0; i < rows && narrow(l_castS2U(v[i].i), &f[i]); i++) {}
    if (i == rows) {
      *to++ = FLOATS;
      memcpy(to, f, rows * sizeof(f[0]));
      return to + rows * sizeof(f[0]);
    }
  }
  *to++ = alike ? VALUES : ANY;
  if (alike) *to++ = tt[0];
  else {
    memcpy(to, tt, rows);
    to += rows;
  }
  memcpy(to, v, rows * sizeof(Value));
  return to + rows * sizeof(Value);
}
#define COLUMN_MOST	(1 + ROWS + ROWS * sizeof(Value))

/* where the columns of a packed block, of 'rows' elements, are; how many */
static int columnsof (const RowsBlock *b, int rows, Column *c) {
  int i, n = b->shape != NULL
             ? cast_int(b->shape->sizearray) + b->shape->nodes : 1;
  const lu_byte *at = b->packed;
  for (i = 0; i < n; i++) {
    int kind = c[i].kind = *at++;
    if (kind == SAME || kind == VALUES) c[i].tt = *at++;
    else if (kind == BYTES || kind == SHORTS) {
      memcpy(&c[i].least, at, sizeof(int));
      at += sizeof(int);
    }
    else if (kind == PLACES) {
      c[i].places = *at >> 4;
      c[i].width = *at++ & 15;
      memcpy(&c[i].floats, at, sizeof(c[i].floats));
      memcpy(&c[i].least, at + sizeof(c[i].floats), sizeof(int));
      at += sizeof(c[i].floats) + sizeof(int);
    }
    c[i].at = at;
    c[i].rows = rows;
    at += kind == SAME ? sizeof(Value) : kind == BYTES ? rows
        : kind == SHORTS ? 2 * rows : kind == VALUES ? rows * sizeof(Value)
        : kind == PLACES ? c[i].width * rows
        : kind == ANY ? rows + rows * sizeof(Value) : 4 * rows;
  }
  return n;
}

static void unpackvalue (const Column *c, int row, TValue *to) {
  switch (c->kind) {
    case BYTES: setivalue(to, (lua_Integer)c->least + c->at[row]); break;
    case SHORTS: {
      unsigned short past;
      memcpy(&past, c->at + row * sizeof(past), sizeof(past));
      setivalue(to, (lua_Integer)c->least + past);
      break;
    }
    case WORDS: {
      int n;
      memcpy(&n, c->at + row * sizeof(n), sizeof(n));
      setivalue(to, n);
      break;
    }
    case FLOATS: {
      unsigned int f;
      memcpy(&f, c->at + row * sizeof(f), sizeof(f));
      val_(to).i = l_castU2S(wide(f));
      settt_(to, LUA_TNUMFLT);
      break;
    }
    case PLACES: {
      const lu_byte *at = c->at + row * c->width;
      unsigned int past = 0;
      unsigned short few;
      int n;
      if (c->width == 1) past = *at;
      else if (c->width == 2) {
        memcpy(&few, at, sizeof(few));
        past = few;
      }
      else if (c->width == 4) memcpy(&past, at, sizeof(past));
      n = (int)((unsigned int)c->least + past);
      if (c->floats >> row & 1) {
        setfltvalue(to, (lua_Number)n / (1 << c->places));
      }
      else setivalue(to, n / (1 << c->places));
      break;
    }
    default: {
      const lu_byte *at = c->at;
      int tt = c->tt;
      if (c->kind == ANY) {
        tt = at[row];
        at += c->rows;
      }
      if (c->kind != SAME) at += row * sizeof(Value);
      memcpy(&val_(to), at, sizeof(Value));
      settt_(to, tt);
      break;
    }
  }
}

/* }====================================================== */


/* memory for the collector: none if there's none */
static void *some (global_State *g, void *p, size_t had, size_t size) {
  void *to = (*g->frealloc)(g->ud, p, p != NULL ? had : 0, size);
  if (to != NULL || size == 0)
    g->GCdebt = (g->GCdebt + size) - (p != NULL ? had : 0);
  return to;
}


/*
** {======================================================
** What may be packed
** =======================================================
*/

/* a value that's itself all there is of it, but for a string's */
static int isplain (const TValue *v) {
  switch (rttype(v)) {
    case LUA_TBOOLEAN: case LUA_TNUMINT: case LUA_TNUMFLT:
    case ctb(LUA_TSHRSTR): case ctb(LUA_TLNGSTR): return 1;
    default: return 0;
  }
}

/* a table and nothing else: what it has, its shape says and its values are (and
   the collector has it as any: none that had a finalizer) */
static int istable (const TValue *v) {
  const Table *t;
  if (!ttistable(v)) return 0;
  t = hvalue(v);
  return !testbits(t->marked, bit2mask(FINALIZEDBIT, TOLDBIT)) &&
         t->metatable == NULL && t->synced == NULL && t->strs == NULL &&
         luaH_numbers(t) == NULL && !(t->flags & (AOT_KEPT | AOT_BEHIND));
}

/* its value 'c', of its array's and then its nodes' */
static const TValue *valueof (const Table *t, int c) {
  int n = cast_int(t->sizearray);
  return c < n ? &t->array[c] : gval(gnode(t, c - n));
}

/* it has plain values only */
static int isflat (const TValue *v) {
  const Table *t = hvalue(v);
  int c, n = cast_int(t->sizearray) + allocsizenode(t);
  if (n > COLUMNS) return 0;
  for (c = 0; c < n; c++) {
    const TValue *in = valueof(t, c);
    if (!ttisnil(in) && !isplain(in)) return 0;
  }
  return 1;
}

static int samekey (int tt, const Value *a, const Value *b) {
  if (tt & BIT_ISCOLLECTABLE) return a->gc == b->gc;
  return tt == LUA_TNIL || (tt == LUA_TBOOLEAN ? a->b == b->b : a->i == b->i);
}

static int hasshape (const Table *t, const RowsShape *s) {
  int i;
  if (t->sizearray != s->sizearray || allocsizenode(t) != s->nodes) return 0;
  if (s->nodes == 0) return 1;
  if (t->lastfree - t->node != s->lastfree) return 0;
  for (i = 0; i < s->nodes; i++) {
    const Node *n = gnode(t, i);
    if (n->u.key_tt != s->key[i].tt || gnext(n) != s->key[i].next ||
        !samekey(s->key[i].tt, &n->u.key_val, &s->key[i].val)) return 0;
  }
  return 1;
}

#define shapesize(nodes) \
  (sizeof(RowsShape) + (nodes) * sizeof(((RowsShape *)0)->key[0]))

/* 't''s, one of the list's or a new one; NULL: there are too many already, or
   it has other names than strings and numbers */
static RowsShape *shapeof (global_State *g, Rows *r, const Table *t) {
  RowsShape *s;
  int i, count = 0, nodes = allocsizenode(t);
  for (s = r->shapes; s != NULL; s = s->next, count++) {
    if (hasshape(t, s)) return s;
  }
  if (count >= SHAPES) return NULL;
  for (i = 0; i < nodes; i++) {
    TValue aux;
    const TValue *key = nodekey(gnode(t, i), &aux);
    if (!ttisnil(key) && (!isplain(key) || ttislngstring(key))) return NULL;
  }
  s = (RowsShape *)some(g, NULL, 0, shapesize(nodes));
  if (s == NULL) return NULL;
  s->sizearray = t->sizearray;
  s->nodes = nodes;
  s->lastfree = nodes > 0 ? cast_int(t->lastfree - t->node) : 0;
  for (i = 0; i < nodes; i++) {
    s->key[i].val = gnode(t, i)->u.key_val;
    s->key[i].next = gnext(gnode(t, i));
    s->key[i].tt = gnode(t, i)->u.key_tt;
  }
  s->next = r->shapes;
  r->shapes = s;
  return s;
}

/* }====================================================== */


/*
** {======================================================
** The collector's (lgc.c)
** =======================================================
*/

/* the blocks to be packed at the end of this cycle: full ones that haven't been
   looked into since the last (as there's no memory, any). Some at a time, all
   of it being in one frame, but for a list that takes the last of the memory:
   a script may make all of one in a call (GeoGuessr's 9000 of a level) */
static void choose (global_State *g, Rows *r) {
  int emergency = (g->gckind == KGC_EMERGENCY);
  int i, can = 0, all = 1, most;
  for (i = 0; i < r->blocks; i++) {
    RowsBlock *b = &r->block[i];
    int warm = b->looked > r->looks;
    b->chosen = 0;
    if (i == r->blocks - 1 && r->count[i] < ROWS) continue;  /* (it grows) */
    if (b->raw == NULL || !warm) all = 0;
    if (b->raw == NULL || b->packed != NULL || r->hot < 0 ||
        looks - b->looked < RECENT || (warm && !emergency)) continue;
    if (b->rest > 0) b->rest--;
    else {
      b->chosen = g->rowscycle;
      can++;
    }
  }
  r->looks = looks;
  if (r->hot >= 0 && !emergency) r->hot = all ? r->hot + 1 : 0;
  most = (can > 4 * CHOSEN) ? can / 4 : CHOSEN;
  if (emergency || can <= most || scarce()) return;
  for (i = 0; can > 0; i++) {  /* the first ones */
    RowsBlock *b = &r->block[i];
    if (b->chosen) {
      can--;
      if (most > 0) most--;
      else b->chosen = 0;
    }
  }
}


/* 'b' has something else in it than what's packed */
static int notnow (RowsBlock *b) {
  b->rest = REST;
  b->shape = NULL;
  b->strings = 0;
  return 0;
}

/* 'b' packed, its elements still there; 0: it can't be */
static int pack (global_State *g, Rows *r, RowsBlock *b, int rows) {
  RowsShape *s = NULL;
  const TValue *e = b->raw;
  lu_byte *to = scratch;
  int i, c, columns = 1, nils = 0;
  if (scratch == NULL || lent != NULL || looks - b->looked < RECENT) return 0;
  for (i = 0; i < rows; i++) nils += ttisnil(&e[i]);
  if (nils == rows) {  /* it's done with */
    b->size = 0;
    b->shape = NULL;
    b->strings = 0;
    return 1;
  }
  if (ttistable(e)) {
    for (i = 0; i < rows; i++) {
      if (!istable(&e[i])) return notnow(b);
      if (!iswhite(gcvalue(&e[i]))) return 0;  /* something has it */
    }
    if (cast_int(hvalue(e)->sizearray) + allocsizenode(hvalue(e)) > COLUMNS ||
        (s = shapeof(g, r, hvalue(e))) == NULL) return notnow(b);
    for (i = 1; i < rows; i++) {
      if (!hasshape(hvalue(&e[i]), s)) return notnow(b);
    }
    columns = cast_int(s->sizearray) + s->nodes;
  }
  b->strings = 0;
  for (c = 0; c < columns; c++) {
    Value v[ROWS];
    lu_byte tt[ROWS];
    if (to + COLUMN_MOST > scratch + MOST) return notnow(b);
    for (i = 0; i < rows; i++) {
      const TValue *o = (s == NULL) ? &e[i] : valueof(hvalue(&e[i]), c);
      v[i].i = 0;  /* (some are less than all of it) */
      tt[i] = cast_byte(rttype(o));
      switch (rttype(o)) {
        case LUA_TNIL:
          if (s == NULL) return notnow(b);
          break;
        case LUA_TBOOLEAN: v[i].b = bvalue(o); break;
        case LUA_TNUMINT: case LUA_TNUMFLT: v[i] = val_(o); break;
        case ctb(LUA_TSHRSTR): case ctb(LUA_TLNGSTR):
          v[i].gc = gcvalue(o);
          b->strings = 1;
          break;
        default: return notnow(b);
      }
    }
    to = packcolumn(to, v, tt, rows);
  }
  if (columns == 0) *to++ = SAME;  /* (they're empty: it's of some size yet) */
  b->size = cast(unsigned int, to - scratch);
  if (s == NULL && b->size > RAW / 2) return notnow(b);
  b->shape = s;
  b->packed = (lu_byte *)some(g, NULL, 0, b->size);
  if (b->packed != NULL) memcpy(b->packed, scratch, b->size);
  else if (b->size <= RAW) {  /* no memory: where its elements are, then */
    b->packed = scratch;
    lent = b;
  }
  else return notnow(b);
  return 1;
}

/* and they go */
static void letgo (global_State *g, RowsBlock *b) {
  if (b == lent) {
    lent = NULL;
    memcpy(b->raw, scratch, b->size);
    b->packed = (lu_byte *)some(g, b->raw, RAW, b->size);
  }
  else some(g, b->raw, RAW, 0);
  b->raw = NULL;
  DID(0);
}

/* or what it was packed in does */
static void keep (global_State *g, RowsBlock *b) {
  if (b == lent) lent = NULL;
  else some(g, b->packed, b->size, 0);
  b->packed = NULL;
  b->shape = NULL;
  b->strings = 0;
}

/* the strings of a packed one marked */
static void markstrings (global_State *g, const RowsBlock *b, int rows,
                         luaR_Mark mark) {
  Column c[COLUMNS];
  int i, j, n = columnsof(b, rows, c);
  for (i = 0; i < n; i++) {
    int kind = c[i].kind;
    if (kind != ANY && !((kind == SAME || kind == VALUES) &&
                         (c[i].tt & BIT_ISCOLLECTABLE))) continue;
    for (j = 0; j < (kind == SAME ? 1 : rows); j++) {
      TValue v;
      unpackvalue(&c[i], j, &v);
      if (iscollectable(&v) && iswhite(gcvalue(&v))) (*mark)(g, gcvalue(&v));
    }
  }
}

/* the names of a list's tables marked */
static void marknames (global_State *g, const Rows *r, luaR_Mark mark) {
  const RowsShape *s;
  int i;
  for (s = r->shapes; s != NULL; s = s->next) {
    for (i = 0; i < s->nodes; i++) {
      if ((s->key[i].tt & BIT_ISCOLLECTABLE) && iswhite(s->key[i].val.gc))
        (*mark)(g, s->key[i].val.gc);
    }
  }
}

/* the elements of one that isn't packed marked */
static void markelements (global_State *g, const RowsBlock *b, luaR_Mark mark) {
  int i;
  for (i = 0; i < ROWS; i++) {
    const TValue *v = &b->raw[i];
    if (iscollectable(v) && iswhite(gcvalue(v))) (*mark)(g, gcvalue(v));
  }
}


#define link(o,p)	((o)->gclist = (p), (p) = obj2gco(o))

/* All of 'h' but its nodes. A block that was marked and hasn't been looked into
   since has nothing new. While some are chosen, it's kept gray, as a weak table
   is, and comes again at the cycle's end; else it's a table as any. */
lu_mem luaR_traverse (global_State *g, Table *h, luaR_Mark mark) {
  Rows *r = rowsof(h);
  lu_mem work = sizeof(Rows) + r->blocks * sizeof(RowsBlock);
  int i, left = 0;
  if (g->gcstate == GCSpropagate) choose(g, r);
  marknames(g, r, mark);
  for (i = 0; i < r->blocks; i++) {
    RowsBlock *b = &r->block[i];
    if (b->chosen != g->rowscycle) b->chosen = 0;  /* (that was given up) */
    left |= b->chosen;
    if (b->chosen || b->marked == g->rowscycle) continue;
    b->marked = g->rowscycle;
    if (b->strings) {
      markstrings(g, b, r->count[i], mark);
      work += b->size;
    }
    if (b->raw != NULL) {
      markelements(g, b, mark);
      work += RAW;
    }
  }
  if (left) {
    resetbit(h->marked, BLACKBIT);
    if (g->gcstate == GCSpropagate) link(h, g->grayagain);
    else link(h, g->rows);
  }
  return work;
}


/* a table of a block that's packed, till it's known whether it goes */
#define ROWBIT		5
#define isrow(v) \
	(ttistable(v) && testbit(gcvalue(v)->marked, ROWBIT) && iswhite(gcvalue(v)))

static int markrow (global_State *g, const TValue *v, luaR_Mark mark) {
  if (!isrow(v)) return 0;
  (*mark)(g, gcvalue(v));
  return 1;
}

/* those that a weak table has stay: it'd be seen that they had gone. 1: there
   were some, and what they lead to may be other weak tables */
static int markweak (global_State *g, GCObject *l, luaR_Mark mark) {
  int any = 0;
  for (; l != NULL; l = gco2t(l)->gclist) {
    const Table *h = gco2t(l);
    unsigned int i;
    int j;
    for (i = 0; i < h->sizearray; i++) any |= markrow(g, &h->array[i], mark);
    for (j = 0; j < allocsizenode(h); j++) {
      TValue aux;
      const TValue *key = nodekey(gnode(h, j), &aux), *v = gval(gnode(h, j));
      if (ttisnil(v)) continue;
      any |= markrow(g, v, mark) | markrow(g, key, mark);
    }
  }
  return any;
}

/* a block that isn't packed after all */
static void unchoose (global_State *g, RowsBlock *b, luaR_Mark mark) {
  int i;
  b->chosen = 0;
  b->marked = g->rowscycle;
  for (i = 0; i < ROWS; i++) {
    if (ttistable(&b->raw[i])) resetbit(gcvalue(&b->raw[i])->marked, ROWBIT);
  }
  markelements(g, b, mark);
}

/* All that's strongly accessible is marked, but for what's in the blocks that
   were chosen. They're packed, with their elements there yet. What can't be is
   marked: it may lead to some of the others', or to more such lists. */
int luaR_pack (global_State *g, luaR_Mark mark) {
  int i, j;
  if (g->rows == NULL)
    return markweak(g, g->weak, mark) | markweak(g, g->allweak, mark) |
           markweak(g, g->ephemeron, mark);
  while (g->rows != NULL) {
    Table *h = gco2t(g->rows);
    Rows *r = rowsof(h);
    g->rows = h->gclist;
    link(h, g->rowspacked);
    for (i = 0; i < r->blocks; i++) {
      RowsBlock *b = &r->block[i];
      if (!b->chosen) continue;
      if (!pack(g, r, b, r->count[i])) unchoose(g, b, mark);
      for (j = 0; b->chosen && b->shape != NULL && j < r->count[i]; j++) {
        GCObject *o = gcvalue(&b->raw[j]);
        if (!testbit(o->marked, ROWBIT)) l_setbit(o->marked, ROWBIT);
        else if (iswhite(o)) (*mark)(g, o);  /* (in them twice, and one table) */
      }
    }
  }
  return 1;
}

/* And then, all marked that's going to be: a block with none of its tables is
   without them from now on, and they're garbage. */
void luaR_packed (global_State *g, luaR_Mark mark) {
  int i, j;
  while (g->rowspacked != NULL) {
    Table *h = gco2t(g->rowspacked);
    Rows *r = rowsof(h);
    g->rowspacked = h->gclist;
    for (i = 0; i < r->blocks; i++) {
      RowsBlock *b = &r->block[i];
      int alone = 1;
      if (!b->chosen) continue;
      for (j = 0; b->shape != NULL && j < r->count[i]; j++) {
        if (!iswhite(gcvalue(&b->raw[j]))) alone = 0;
      }
      if (alone) {
        letgo(g, b);
        b->chosen = 0;
        b->marked = g->rowscycle;
        if (b->strings) markstrings(g, b, r->count[i], mark);
      }
      else {
        keep(g, b);
        unchoose(g, b, mark);
      }
    }
    marknames(g, r, mark);  /* (new ones: only the tables may have had them) */
  }
}

/* }====================================================== */


/*
** {======================================================
** A script's
** =======================================================
*/

typedef struct Unpack {
  RowsBlock *b;
  int rows;
} Unpack;

static void unpackblock (lua_State *L, void *ud) {
  RowsBlock *b = ((Unpack *)ud)->b;
  int rows = ((Unpack *)ud)->rows;
  const RowsShape *s = b->shape;
  Column c[COLUMNS];
  int i, j;
  TValue *raw = luaM_newvector(L, ROWS, TValue);
  for (i = 0; i < ROWS; i++) setnilvalue(&raw[i]);
  b->raw = raw;  /* (what's made is in it at once, for the collector) */
  columnsof(b, rows, c);
  for (i = 0; i < rows; i++) {
    if (s == NULL) unpackvalue(&c[0], i, &raw[i]);
    else {
      int n = cast_int(s->sizearray);
      Table *t = luaH_new(L);
      sethvalue(L, &raw[i], t);
      if (n > 0) {
        TValue *array = luaM_newvector(L, n, TValue);
        for (j = 0; j < n; j++) unpackvalue(&c[j], i, &array[j]);
        t->array = array;
        t->sizearray = s->sizearray;
      }
      if (s->nodes > 0) {
        Node *node = luaM_newvector(L, s->nodes, Node);
        for (j = 0; j < s->nodes; j++) {
          unpackvalue(&c[n + j], i, gval(&node[j]));
          node[j].u.key_val = s->key[j].val;
          node[j].u.key_tt = s->key[j].tt;
          gnext(&node[j]) = s->key[j].next;
        }
        t->node = node;
        t->lsizenode = cast_byte(luaO_ceillog2(cast(unsigned int, s->nodes)));
        t->lastfree = &node[s->lastfree];
        invalidateTMcache(t);
      }
    }
  }
}

static void __attribute__((noinline)) unpack (Table *t, int at) {
  lua_State *L = state;
  RowsBlock *b = &rowsof(t)->block[at];
  Unpack u = { b, rowsof(t)->count[at] };
  int status;
  if (isblack(obj2gco(t))) luaC_barrierback_(L, t);
  status = luaD_rawrunprotected(L, unpackblock, &u);
  if (status != LUA_OK) {  /* it's as it was */
    if (b->raw != NULL) luaM_freearray(L, b->raw, ROWS);
    b->raw = NULL;
    luaD_throw(L, status);
  }
  luaM_freearray(L, b->packed, b->size);
  b->packed = NULL;
  b->shape = NULL;
  b->strings = 0;
  DID(1);
}


/* all of it in 'array', of 'size', and that's the list's (but for tables that
   are packed: 'luaR_weaken') */
static void toarray (lua_State *L, Table *t, TValue *array, unsigned int size) {
  const Rows *r = rowsof(t);
  unsigned int n = 0;
  int i, j;
  for (i = 0; i < r->blocks; i++) {
    const RowsBlock *b = &r->block[i];
    int plain = (b->raw == NULL && b->packed != NULL && b->shape == NULL);
    Column c;
    if (plain) columnsof(b, r->count[i], &c);
    for (j = 0; j < r->count[i]; j++, n++) {
      if (b->raw != NULL) { setobj2t(L, &array[n], &b->raw[j]); }
      else if (plain) unpackvalue(&c, j, &array[n]);
      else setnilvalue(&array[n]);
    }
  }
  for (; n < size; n++) setnilvalue(&array[n]);
  luaR_free(L, t);
  t->array = array;
  t->sizearray = size;
}

/* one that's looked into all the time an array again, if there's the memory */
static int cool (Table *t) {
  lua_State *L = state;
  Rows *r = rowsof(t);
  unsigned int size = r->asize;
  TValue *array;
  int i;
  r->hot = 0;
  for (i = 0; i < r->blocks; i++) {
    if (r->block[i].raw == NULL || r->block[i].packed != NULL) return 0;
  }
  array = (TValue *)some(G(L), NULL, 0, size * sizeof(TValue));
  if (array == NULL) return 0;
  toarray(L, t, array, size);
  return 1;
}


int luaR_weaken (global_State *g, Table *h) {
  unsigned int size = rowsof(h)->asize;
  TValue *array = (TValue *)some(g, NULL, 0, size * sizeof(TValue));
  if (array == NULL) return 0;
  toarray(g->mainthread, h, array, size);
  return 1;
}


typedef struct Expand {
  Table *t;
  TValue *array;
  unsigned int size;
} Expand;

static void expand (lua_State *L, void *ud) {
  Expand *e = (Expand *)ud;
  Rows *r = rowsof(e->t);
  int i;
  for (i = 0; i < r->blocks; i++) {
    if (r->block[i].raw == NULL && r->block[i].packed != NULL)
      unpack(e->t, i);
    r->block[i].marked = 0;
  }
  e->array = luaM_newvector(L, e->size, TValue);
}

void luaR_expand (Table *t) {
  lua_State *L = state;
  Rows *r = rowsof(t);
  int status;
  Expand e;
  e.t = t;
  e.size = r->asize;
  r->hot = -1;  /* none of it is packed meanwhile */
  status = luaD_rawrunprotected(L, expand, &e);
  if (status != LUA_OK) {
    r->hot = 0;
    luaD_throw(L, status);
  }
  if (isblack(obj2gco(t))) luaC_barrierback_(L, t);
  toarray(L, t, e.array, e.size);
}


/* The block that element 'i' (from 0 on, one there is) is in, and 'i' its place
   there. From 'even' on they're counted, or from the last one that was found. */
static int find (Rows *r, unsigned int *i) {
  int at = cast_int(*i / ROWS);
  unsigned int from = 0;
  if (at < r->even) {
    *i %= ROWS;
    return at;
  }
  if (r->last >= r->even && *i >= r->from) {
    at = r->last;
    from = r->from;
  }
  else {
    at = r->even;
    from = cast(unsigned int, at) * ROWS;
  }
  while (*i - from >= r->count[at]) from += r->count[at++];
  r->last = at;
  r->from = from;
  *i -= from;
  return at;
}


TValue *luaR_get (Table *t, lua_Integer key) {
  Rows *r = rowsof(t);
  RowsBlock *b;
  unsigned int i = cast(unsigned int, key - 1);
  int at;
  if (l_castS2U(key) - 1 >= r->n) return NULL;
  if (r->hot >= HOT && cool(t)) return &t->array[i];
  at = find(r, &i);
  b = &r->block[at];
  b->looked = ++looks;
  b->chosen = 0;
  b->marked = 0;
  if (b->raw == NULL) {
    if (b->packed == NULL) return NULL;
    unpack(t, at);
  }
  return &b->raw[i];
}


static int isnil (Rows *r, unsigned int key) {
  const RowsBlock *b;
  unsigned int i = key - 1;
  if (key > r->n) return 1;
  b = &r->block[find(r, &i)];
  if (b->raw != NULL) return ttisnil(&b->raw[i]);
  return b->packed == NULL;
}

unsigned int luaR_getn (const Table *t) {
  Rows *r = rowsof(t);
  unsigned int i = 0, j = r->asize;
  if (!isnil(r, j)) return j;
  while (j - i > 1) {
    unsigned int m = (i+j)/2;
    if (isnil(r, m)) j = m;
    else i = m;
  }
  return i;
}


unsigned int luaR_count (const Table *t, unsigned int *nums) {
  const Rows *r = rowsof(t);
  unsigned int key = 0, all = 0, limit = 1;
  int i, j, lg = 0;  /* 'limit' is 2^lg */
  for (i = 0; i < r->blocks; i++) {
    const RowsBlock *b = &r->block[i];
    for (j = 0; j < r->count[i]; j++) {
      if (++key > limit) {
        lg++;
        limit *= 2;
      }
      if (b->raw != NULL ? ttisnil(&b->raw[j]) : b->packed == NULL) continue;
      nums[lg]++;
      all++;
    }
  }
  return all;
}


/* The next ones aren't moved: its block has one less. */
int luaR_remove (lua_State *L, lua_Integer pos, lua_Integer size) {
  Table *t;
  Rows *r;
  RowsBlock *b;
  unsigned int i = cast(unsigned int, pos - 1);
  int at, n;
  if (!ttistable(L->ci->func + 1)) return 0;
  t = hvalue(L->ci->func + 1);
  if (luaH_numbers(t) == NULL || !isrows(t) || pos < 1 || pos >= size) return 0;
  r = rowsof(t);
  if (t->metatable != NULL || size > r->n || r->n - size >= ROWS) return 0;
  for (; size < r->n; r->n--) {  /* (nils after the last) */
    if (!isnil(r, r->n) || r->count[r->blocks - 1] < 2) return 0;
    r->count[r->blocks - 1]--;
  }
  if (luaR_get(t, pos) == NULL || !isrows(t)) return 0;
  at = find(r, &i);
  b = &r->block[at];
  n = --r->count[at];
  r->n--;
  memmove(&b->raw[i], &b->raw[i + 1], (n - i) * sizeof(TValue));
  setnilvalue(&b->raw[n]);
  if (at < r->even && at < r->blocks - 1) r->even = at;
  r->last = 0;  /* (it's found anew) */
  r->from = 0;
  if (n == 0) {
    luaM_freearray(state, b->raw, ROWS);
    r->blocks--;
    memmove(b, b + 1, (r->blocks - at) * sizeof(RowsBlock));
    memmove(&r->count[at], &r->count[at + 1], r->blocks - at);
    memset(&r->block[r->blocks], 0, sizeof(RowsBlock));
    r->count[r->blocks] = 0;
  }
  return 1;
}


int luaR_next (lua_State *L, Table *t, StkId key) {
  unsigned int i = 0, n = rowsof(t)->n;
  if (!ttisnil(key)) {  /* (it may have had it, and that been taken out) */
    if (!ttisinteger(key) ||
        l_castS2U(ivalue(key)) - 1 >= rowsof(t)->asize) return 0;
    i = cast(unsigned int, ivalue(key));
  }
  for (; i < n; i++) {
    const TValue *v = luaR_get(t, i + 1);
    if (v != NULL && !ttisnil(v)) {
      setivalue(key, i + 1);
      setobj2s(L, key+1, v);
      return 1;
    }
    if (!isrows(t)) break;  /* (it's an array again, and 'i' its next) */
  }
  if (isrows(t)) { setnilvalue(key); }
  else setivalue(key, i + 1);
  return 0;
}


/* more blocks */
static void grow (lua_State *L, Rows *r) {
  int size = 2 * r->size;
  luaM_reallocvector(L, r->count, r->room, size, lu_byte);
  r->room = size;
  luaM_reallocvector(L, r->block, r->size, size, RowsBlock);
  memset(&r->count[r->size], 0, r->size);
  memset(&r->block[r->size], 0, r->size * sizeof(RowsBlock));
  r->size = size;
}

/* the block that 'key' is to be in, past the last element there is: the last
   one, while it has 'room' */
static int blockfor (lua_State *L, Rows *r, unsigned int key, int *room) {
  int at = r->blocks - 1, more = cast_int(key - r->n);
  *room = 0;
  if (at >= 0 && (r->block[at].raw != NULL || r->block[at].packed == NULL))
    *room = ROWS - r->count[at];
  if (more > *room) at += (more - *room + ROWS - 1) / ROWS;
  while (at >= r->size) grow(L, r);
  return at;
}

/* memory for the elements of a block that has only nils, or none yet */
static void fillblock (lua_State *L, RowsBlock *b) {
  TValue *raw;
  int i;
  if (b->raw != NULL) return;
  raw = luaM_newvector(L, ROWS, TValue);
  for (i = 0; i < ROWS; i++) setnilvalue(&raw[i]);
  b->raw = raw;
  b->rest = 0;
}

/* (Up to it, nils after the last. All the memory for it first: without, the list
   is as it was.) */
TValue *luaR_new (lua_State *L, Table *t, unsigned int key) {
  Rows *r = rowsof(t);
  RowsBlock *b;
  unsigned int i = key - 1;
  int more = key > r->n ? cast_int(key - r->n) : 0;
  int room = 0, at = more > 0 ? blockfor(L, r, key, &room) : find(r, &i);
  fillblock(L, &r->block[at]);
  if (more > 0) {
    int last = r->blocks - 1;
    if (room > more) room = more;
    if (last >= 0) {
      r->count[last] += room;
      if (last < at && r->count[last] < ROWS && last < r->even) r->even = last;
    }
    for (more -= room; more > 0; more -= ROWS)
      r->count[++last] = cast_byte(more < ROWS ? more : ROWS);
    r->blocks = at + 1;
    r->n = key;
    i = r->count[at] - 1;
  }
  b = &r->block[at];
  b->chosen = 0;
  b->marked = 0;
  return &b->raw[i];
}


void luaR_free (lua_State *L, Table *t) {
  Rows *r = rowsof(t);
  int i;
  for (i = 0; i < r->size; i++) {
    RowsBlock *b = &r->block[i];
    if (b->raw != NULL) luaM_freearray(L, b->raw, ROWS);
    if (b->packed != NULL) luaM_freearray(L, b->packed, b->size);
  }
  while (r->shapes != NULL) {
    RowsShape *s = r->shapes;
    r->shapes = s->next;
    luaM_freemem(L, s, shapesize(s->nodes));
  }
  if (r->block != NULL) luaM_freearray(L, r->block, r->size);
  if (r->count != NULL) luaM_freearray(L, r->count, r->room);
  luaM_free(L, r);
  t->array = NULL;
  t->strs = NULL;
}


typedef struct Make {
  Rows *r;
  unsigned int n;
} Make;

static void makerows (lua_State *L, void *ud) {
  Make *m = (Make *)ud;
  int i, blocks = cast_int((m->n + ROWS - 1) / ROWS);
  if (scratch == NULL) scratch = luaM_newvector(L, MOST, lu_byte);
  m->r = luaM_new(L, Rows);
  memset(m->r, 0, sizeof(Rows));
  m->r->count = luaM_newvector(L, 2 * blocks, lu_byte);
  m->r->room = 2 * blocks;
  memset(m->r->count, 0, 2 * blocks);
  m->r->block = luaM_newvector(L, 2 * blocks, RowsBlock);
  m->r->size = 2 * blocks;
  memset(m->r->block, 0, 2 * blocks * sizeof(RowsBlock));
  for (i = 0; i < blocks; i++)
    m->r->block[i].raw = luaM_newvector(L, ROWS, TValue);
}

/* a full array of such tables, or values */
static int make (lua_State *L, Table *t) {
  const TValue *mode = gfasttm(G(L), t->metatable, TM_MODE);
  unsigned int i, n = t->sizearray;
  Make m = { NULL, n };
  if (mode != NULL || aotkept(t) || testbit(t->marked, NEVERBIT)) return 0;
  if (ttistable(t->array)) {
    for (i = 0; i < n; i++) {
      if (!istable(&t->array[i])) return 0;
    }
    if (!isflat(&t->array[0]) || !isflat(&t->array[n / 2]) ||
        !isflat(&t->array[n - 1])) return 0;
  }
  else {
    for (i = 0; i < n; i++) {
      if (!isplain(&t->array[i])) return 0;
    }
  }
  state = G(L)->mainthread;
  if (luaD_rawrunprotected(state, makerows, &m) != LUA_OK) {
    if (m.r != NULL) {
      Table made;
      made.array = (TValue *)m.r;
      luaR_free(L, &made);
    }
    return 0;  /* (it grows as any) */
  }
  for (i = 0; i < m.r->size * ROWS; i++) {
    TValue *raw = m.r->block[i / ROWS].raw;
    if (i < n) { setobj2t(L, &raw[i % ROWS], &t->array[i]); }
    else if (raw != NULL) setnilvalue(&raw[i % ROWS]);
  }
  for (i = 0; i < n; i++) m.r->count[i / ROWS]++;
  m.r->n = n;
  m.r->asize = m.r->later = n;
  m.r->blocks = cast_int((n + ROWS - 1) / ROWS);
  m.r->even = INT_MAX;
  luaM_freearray(L, t->array, n);
  t->array = (TValue *)m.r;
  t->sizearray = 0;
  t->strs = (TString **)luaR_is;
  return 1;
}

int luaR_resize (lua_State *L, Table *t, unsigned int asize) {
  Rows *r;
  int i;
  if (luaH_numbers(t) == NULL || !isrows(t)) {
    if (t->sizearray < ROWS_LEAST || asize <= t->sizearray ||
        !make(L, t)) return 0;
  }
  else if (asize < rowsof(t)->n) {  /* (its nodes are to have the others) */
    luaR_expand(t);
    return 0;
  }
  r = rowsof(t);
  for (i = 0; i < allocsizenode(t); i++) {  /* those that come from its nodes */
    const Node *n = gnode(t, i);
    if (n->u.key_tt == LUA_TNUMINT && !ttisnil(gval(n)) &&
        l_castS2U(n->u.key_val.i) - 1 < asize) {
      int room;
      int at = blockfor(L, r, cast(unsigned int, n->u.key_val.i), &room);
      fillblock(L, &r->block[at]);
    }
  }
  r->later = asize;
  return 1;
}


void luaR_close (lua_State *L) {
  if (scratch != NULL) luaM_freearray(L, scratch, MOST);
  scratch = NULL;
}

/* }====================================================== */

#endif
