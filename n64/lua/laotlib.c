/*
** The C library's functions Lua uses, its own (laotlib.h).
** The maths are FreeBSD's msun's, but the reduction of big angles
** (rempio2big) and the hyperbolic functions:
**
** ====================================================
** Copyright (C) 1993, 2004 by Sun Microsystems, Inc. All rights reserved.
**
** Developed at SunSoft and SunPro, Sun Microsystems, Inc. businesses.
** Permission to use, copy, modify, and distribute this
** software is freely granted, provided that this notice
** is preserved.
** ====================================================
*/

#include <stdarg.h>
#include <stddef.h>
#include <string.h>
#include <math.h>  /* fabs, sqrt: the FPU's own */

#include "laotlib.h"


typedef unsigned int u32;
typedef unsigned long long u64;

typedef union Double {
  double d;
  u64 u;
} Double;

static u32 highword (double x) {
  Double v;
  v.d = x;
  return (u32)(v.u >> 32);
}

static u32 lowword (double x) {
  Double v;
  v.d = x;
  return (u32)v.u;
}

static double fromwords (u32 high, u32 low) {
  Double v;
  v.u = (u64)high << 32 | low;
  return v.d;
}

/* 'x' with its low word's bits 0 */
static double headof (double x) {
  return fromwords(highword(x), 0);
}


/*
** {==================================================================
** Whole numbers and exponents
** ===================================================================
*/

double laot_floor (double x) {
  double whole;
  if (x > -2147483648.0 && x < 2147483648.0)
    whole = (double)(int)x;  /* toward zero */
  else if (x > -4503599627370496.0 && x < 4503599627370496.0) {
    /* to the nearest, as 2^52 more has no fraction */
    whole = x < 0 ? (x - 4503599627370496.0) + 4503599627370496.0
                  : (x + 4503599627370496.0) - 4503599627370496.0;
  }
  else
    return x;  /* whole, infinite or NaN */
  if (whole == x) return x;  /* (-0.0 too) */
  return whole > x ? whole - 1.0 : whole;
}


double laot_ceil (double x) {
  return -laot_floor(-x);
}


/* 'x' = the result (0.5 <= |result| < 1) * 2^'*e' */
double laot_frexp (double x, int *e) {
  u32 high = highword(x);
  int exponent = (int)(high >> 20 & 0x7FF);
  *e = 0;
  if (exponent == 0) {
    if (x == 0) return x;
    x = laot_frexp(x * 18014398509481984.0, e);  /* denormal: by 2^54 */
    *e -= 54;
    return x;
  }
  if (exponent == 0x7FF) return x;
  *e = exponent - 0x3FE;
  return fromwords((high & 0x800FFFFF) | 0x3FE00000, lowword(x));
}


double laot_ldexp (double x, int e) {
  if (e > 1023) {
    x *= fromwords(0x7FE00000, 0);  /* 2^1023 */
    e -= 1023;
    if (e > 1023) {
      x *= fromwords(0x7FE00000, 0);
      e -= 1023;
      if (e > 1023) e = 1023;
    }
  }
  else if (e < -1022) {  /* (2^-969: rounded only once) */
    x *= fromwords(0x03600000, 0);
    e += 969;
    if (e < -1022) {
      x *= fromwords(0x03600000, 0);
      e += 969;
      if (e < -1022) e = -1022;
    }
  }
  return x * fromwords((u32)(0x3FF + e) << 20, 0);
}


/* exactly: long division, a bit of the quotient at a time */
double laot_fmod (double x, double y) {
  const u64 one = 0x10000000000000ULL;  /* 1.0's place in a mantissa */
  Double a, b;
  u64 sign;
  int ea, eb;
  a.d = x;
  b.d = y;
  sign = a.u & 0x8000000000000000ULL;
  a.u ^= sign;
  b.u &= 0x7FFFFFFFFFFFFFFFULL;
  ea = (int)(a.u >> 52);
  eb = (int)(b.u >> 52);
  if (y == 0 || y != y || ea == 0x7FF)
    return (x * y) / (x * y);
  if (a.u < b.u) return x;
  if (ea == 0) for (ea = 1; a.u < one; ea--) a.u <<= 1;  /* denormal */
  else a.u = (a.u & (one - 1)) | one;
  if (eb == 0) for (eb = 1; b.u < one; eb--) b.u <<= 1;
  else b.u = (b.u & (one - 1)) | one;
  for (; ea > eb; ea--) {
    if (a.u >= b.u) a.u -= b.u;
    a.u <<= 1;
  }
  if (a.u >= b.u) a.u -= b.u;
  if (a.u != 0) {
    for (; a.u < one; ea--) a.u <<= 1;
    if (ea > 0) a.u = (a.u - one) | (u64)ea << 52;
    else a.u >>= 1 - ea;
  }
  a.u |= sign;
  return a.d;
}

/* }================================================================== */


/*
** {==================================================================
** Angles
** ===================================================================
*/

static const double pio2hi = 1.57079632679489655800e+00;
static const double pio2lo = 6.12323399573676603587e-17;

/* 2/pi's bits after the point */
static const u32 twoopi[38] = {
  0xA2F9836E, 0x4E441529, 0xFC2757D1, 0xF534DDC0, 0xDB629599, 0x3C439041,
  0xFE5163AB, 0xDEBBC561, 0xB7246E3A, 0x424DD2E0, 0x06492EEA, 0x09D1921C,
  0xFE1DEB1C, 0xB129A73E, 0xE88235F5, 0x2EBB4484, 0xE99C7026, 0xB45F7E41,
  0x3991D639, 0x835339F4, 0x9C845F8B, 0xBDF9283B, 0x1FF897FF, 0xDE05980F,
  0xEF2F118B, 0x5A0A6D1F, 0x6D367ECF, 0x27CB09B7, 0x4F463F66, 0x9E5FEA2D,
  0x7527BAC7, 0xEBE5F17B, 0x3D0739F7, 0x8A5292EA, 0x6BFB5FB1, 0x1F8D5D08,
  0x56033046, 0xFC7B6BAB
};


/*
** 'rempio2' of an 'x' of more than 2^20 quarter turns: x * 2/pi modulo 4,
** in integers. Of 2/pi's bits, those that times x's last bit are 4 or more
** are left out (they add whole turns), and 192 from there on used.
*/
static int rempio2big (double x, double y[2]) {
  u32 high = highword(x) & 0x7FFFFFFF;
  u32 m[2], product[6] = {0, 0, 0, 0, 0, 0};  /* lowest first */
  /* the first bit used: its weight times x's last bit's is 2 */
  int first = (int)(high >> 20) - 0x3FF - 52 - 2;
  int i, j, n, negative;
  double hi, lo, sum, a, ah, al, bh, bl;
  m[0] = lowword(x);
  m[1] = (high & 0xFFFFF) | 0x100000;
  for (j = 0; j < 6; j++) {
    int bit = first + 32 * (5 - j);  /* this word's of 2/pi */
    int word = bit >> 5, shift = bit & 31;
    u32 w = word >= 0 ? twoopi[word] << shift : 0;
    u32 carry = 0;
    if (shift != 0 && word + 1 >= 0) w |= twoopi[word + 1] >> (32 - shift);
    for (i = 0; i < 2 && i + j < 6; i++) {
      u64 t = (u64)m[i] * w + product[i + j] + carry;
      product[i + j] = (u32)t;
      carry = (u32)(t >> 32);
    }
    if (i + j < 6) product[i + j] = carry;
  }
  n = (int)(product[5] >> 30);
  product[5] &= 0x3FFFFFFF;
  negative = product[5] >= 0x20000000;  /* past the half: from the next */
  if (negative) {
    u32 carry = 1;
    n++;
    for (i = 0; i < 6; i++) {
      product[i] = ~product[i] + carry;
      carry = carry && product[i] == 0;
    }
    product[5] &= 0x3FFFFFFF;
  }
  /* the fraction, in two doubles */
  a = product[5] * fromwords(0x3E100000, 0);  /* 2^-30 */
  ah = product[4] * fromwords(0x3C100000, 0);  /* 2^-62 */
  hi = a + ah;
  lo = (ah - (hi - a)) + (product[3] * fromwords(0x3A100000, 0) +
                          product[2] * fromwords(0x38100000, 0));
  sum = hi + lo;
  lo -= sum - hi;
  hi = sum;
  /* times pi/2, 'hi's product exactly (its halves') */
  a = hi * 134217729.0;
  ah = a - (a - hi);
  al = hi - ah;
  a = pio2hi * 134217729.0;
  bh = a - (a - pio2hi);
  bl = pio2hi - bh;
  a = hi * pio2hi;
  lo = (((ah * bh - a) + ah * bl + al * bh) + al * bl) +
       (hi * pio2lo + lo * pio2hi);
  y[0] = a + lo;
  y[1] = lo - (y[0] - a);
  if (negative) {
    y[0] = -y[0];
    y[1] = -y[1];
  }
  if (highword(x) >> 31) {
    y[0] = -y[0];
    y[1] = -y[1];
    n = -n;
  }
  return n;
}


/*
** 'x' less the quarter turns nearest it (what's left in y[0] + y[1]), and
** how many they are
*/
static int rempio2 (double x, double y[2]) {
  u32 ix = highword(x) & 0x7FFFFFFF;
  double turns, r, w, t;
  int n, ex;
  if (ix <= 0x3FE921FB) {  /* pi/4 at most */
    y[0] = x;
    y[1] = 0;
    return 0;
  }
  if (ix >= 0x413921FB) {
    if (ix >= 0x7FF00000) {  /* infinite or NaN */
      y[0] = y[1] = x - x;
      return 0;
    }
    return rempio2big(x, y);
  }
  turns = x * 6.36619772367581382433e-01 + 6755399441055744.0;
  turns -= 6755399441055744.0;  /* to the nearest */
  n = (int)turns;
  ex = (int)(ix >> 20);
  r = x - turns * 1.57079632673412561417e+00;  /* pi/2's first 33 bits */
  w = turns * 6.07710050650619224932e-11;  /* the rest */
  y[0] = r - w;
  if (ex - (int)(highword(y[0]) >> 20 & 0x7FF) > 16) {  /* too few left? */
    t = r;
    w = turns * 6.07710050630396597660e-11;  /* its next 33 */
    r = t - w;
    w = turns * 2.02226624879595063154e-21 - ((t - r) - w);
    y[0] = r - w;
    if (ex - (int)(highword(y[0]) >> 20 & 0x7FF) > 49) {
      t = r;
      w = turns * 2.02226624871116645580e-21;  /* and its next */
      r = t - w;
      w = turns * 8.47842766036889956997e-32 - ((t - r) - w);
      y[0] = r - w;
    }
  }
  y[1] = (r - y[0]) - w;
  return n;
}


/* of an angle of pi/4 at most, 'y' its tail */
static double sinpart (double x, double y) {
  double z = x * x;
  double w = z * z;
  double r = 8.33333333332248946124e-03 +
             z * (-1.98412698298579493134e-04 + z * 2.75573137070700676789e-06) +
             z * w * (-2.50507602534068634195e-08 + z * 1.58969099521155010221e-10);
  double v = z * x;
  return x - ((z * (0.5 * y - v * r) - y) - v * -1.66666666666666324348e-01);
}


static double cospart (double x, double y) {
  double z = x * x;
  double w = z * z;
  double r = z * (4.16666666666666019037e-02 +
                  z * (-1.38888888888741095749e-03 + z * 2.48015872894767294178e-05)) +
             w * w * (-2.75573143513906633035e-07 +
                      z * (2.08757232129817482790e-09 + z * -1.13596475577881948265e-11));
  double hz = 0.5 * z;
  w = 1.0 - hz;
  return w + (((1.0 - w) - hz) + (z * r - x * y));
}


/* the tangent, or -1/it ('odd') */
static double tanpart (double x, double y, int odd) {
  static const double T[13] = {
    3.33333333333334091986e-01, 1.33333333333201242699e-01,
    5.39682539762260521377e-02, 2.18694882948595424599e-02,
    8.86323982359930005737e-03, 3.59207910759131235356e-03,
    1.45620945432529025516e-03, 5.88041240820264096874e-04,
    2.46463134818469906812e-04, 7.81794442939557092300e-05,
    7.14072491382608190305e-05, -1.85586374855275456654e-05,
    2.59073051863633712884e-05
  };
  u32 hx = highword(x);
  int big = (hx & 0x7FFFFFFF) >= 0x3FE59428;  /* 0.6744 or more */
  double z, w, r, v, s;
  if (big) {
    if (hx >> 31) {
      x = -x;
      y = -y;
    }
    x = (7.85398163397448278999e-01 - x) + (3.06161699786838301793e-17 - y);
    y = 0;
  }
  z = x * x;
  w = z * z;
  r = T[1] + w * (T[3] + w * (T[5] + w * (T[7] + w * (T[9] + w * T[11]))));
  v = z * (T[2] + w * (T[4] + w * (T[6] + w * (T[8] + w * (T[10] + w * T[12])))));
  s = z * x;
  r = y + z * (s * (r + v) + y) + s * T[0];
  w = x + r;
  if (big) {
    s = odd ? -1.0 : 1.0;
    v = s - 2.0 * (x + (r - w * w / (w + s)));
    return (hx >> 31) ? -v : v;
  }
  if (!odd) return w;
  else {
    double w0 = headof(w);
    double a = -1.0 / w;
    double a0 = headof(a);
    v = r - (w0 - x);
    return a0 + a * (1.0 + a0 * w0 + a0 * v);
  }
}


/* an angle too small for its square to matter (-0.0 too) */
#define tiny(x)		((highword(x) & 0x7FFFFFFF) < 0x3E400000)

double laot_sin (double x) {
  double y[2];
  if (tiny(x)) return x;
  switch (rempio2(x, y) & 3) {
    case 0: return sinpart(y[0], y[1]);
    case 1: return cospart(y[0], y[1]);
    case 2: return -sinpart(y[0], y[1]);
    default: return -cospart(y[0], y[1]);
  }
}


double laot_cos (double x) {
  double y[2];
  switch (rempio2(x, y) & 3) {
    case 0: return cospart(y[0], y[1]);
    case 1: return -sinpart(y[0], y[1]);
    case 2: return -cospart(y[0], y[1]);
    default: return sinpart(y[0], y[1]);
  }
}


double laot_tan (double x) {
  double y[2];
  int n;
  if (tiny(x)) return x;
  n = rempio2(x, y);
  return tanpart(y[0], y[1], n & 1);
}


static double atan1 (double x) {
  static const double hi[4] = {
    4.63647609000806093515e-01, 7.85398163397448278999e-01,
    9.82793723247329054082e-01, 1.57079632679489655800e+00
  };
  static const double lo[4] = {
    2.26987774529616870924e-17, 3.06161699786838301793e-17,
    1.39033110312309984516e-17, 6.12323399573676603587e-17
  };
  static const double A[11] = {
    3.33333333333329318027e-01, -1.99999999998764832476e-01,
    1.42857142725034663711e-01, -1.11111104054623557880e-01,
    9.09088713343650656196e-02, -7.69187620504482999495e-02,
    6.66107313738753120669e-02, -5.83357013379057348645e-02,
    4.97687799461593236017e-02, -3.65315727442169155270e-02,
    1.62858201153657823623e-02
  };
  u32 ix = highword(x);
  int negative = (int)(ix >> 31), id;
  double z, w, s1, s2;
  ix &= 0x7FFFFFFF;
  if (ix >= 0x44100000) {  /* 2^66 or more, or NaN */
    if (x != x) return x;
    return negative ? -hi[3] : hi[3];
  }
  if (ix < 0x3FDC0000) {  /* less than 7/16 */
    if (ix < 0x3E400000) return x;
    id = -1;
  }
  else {
    x = fabs(x);
    if (ix < 0x3FE60000) {
      id = 0;
      x = (2.0 * x - 1.0) / (2.0 + x);
    }
    else if (ix < 0x3FF30000) {
      id = 1;
      x = (x - 1.0) / (x + 1.0);
    }
    else if (ix < 0x40038000) {
      id = 2;
      x = (x - 1.5) / (1.0 + 1.5 * x);
    }
    else {
      id = 3;
      x = -1.0 / x;
    }
  }
  z = x * x;
  w = z * z;
  s1 = z * (A[0] + w * (A[2] + w * (A[4] + w * (A[6] + w * (A[8] + w * A[10])))));
  s2 = w * (A[1] + w * (A[3] + w * (A[5] + w * (A[7] + w * A[9]))));
  if (id < 0) return x - x * (s1 + s2);
  z = hi[id] - ((x * (s1 + s2) - lo[id]) - x);
  return negative ? -z : z;
}


double laot_atan2 (double y, double x) {
  const double pi = 3.1415926535897931160e+00;
  const double pilo = 1.2246467991473531772e-16;
  u32 hx = highword(x), hy = highword(y);
  int xnegative = (int)(hx >> 31), ynegative = (int)(hy >> 31);
  double z;
  if (x != x || y != y) return x + y;
  hx &= 0x7FFFFFFF;
  hy &= 0x7FFFFFFF;
  if (y == 0) {
    if (!xnegative) return y;
    return ynegative ? -pi : pi;
  }
  if (hx == 0x7FF00000) {
    if (hy == 0x7FF00000) z = xnegative ? 3.0 * pi / 4.0 : pi / 4.0;
    else z = xnegative ? pi : 0;
    return ynegative ? -z : z;
  }
  if (x == 0 || hy == 0x7FF00000 || hx + (64 << 20) < hy)
    return ynegative ? -pio2hi : pio2hi;
  if (xnegative && hy + (64 << 20) < hx) z = 0;
  else z = atan1(fabs(y / x));
  if (xnegative) z = pi - (z - pilo);
  return ynegative ? -z : z;
}


/* asin's and acos's (asin(x) - x) / x^3, 'z' x^2 */
static double asinpart (double z) {
  double p = z * (1.66666666666666657415e-01 + z * (-3.25565818622400915405e-01 +
             z * (2.01212532134862925881e-01 + z * (-4.00555345006794114027e-02 +
             z * (7.91534994289814532176e-04 + z * 3.47933107596021167570e-05)))));
  double q = 1.0 + z * (-2.40339491173441421878e+00 + z * (2.02094576023350569471e+00 +
             z * (-6.88283971605453293030e-01 + z * 7.70381505559019352791e-02)));
  return p / q;
}


double laot_asin (double x) {
  u32 hx = highword(x), ix = hx & 0x7FFFFFFF;
  double z, s, r, f, c;
  if (ix >= 0x3FF00000) {
    if (x == 1.0 || x == -1.0) return x * pio2hi;
    return (x - x) / (x - x);
  }
  if (ix < 0x3FE00000) {  /* less than 0.5 */
    if (ix < 0x3E500000) return x;
    return x + x * asinpart(x * x);
  }
  z = (1.0 - fabs(x)) * 0.5;
  s = sqrt(z);
  r = asinpart(z);
  if (ix >= 0x3FEF3333)  /* more than 0.975 */
    x = pio2hi - (2.0 * (s + s * r) - pio2lo);
  else {
    f = headof(s);
    c = (z - f * f) / (s + f);
    x = 0.5 * pio2hi - (2.0 * s * r - (pio2lo - 2.0 * c) - (0.5 * pio2hi - 2.0 * f));
  }
  return (hx >> 31) ? -x : x;
}


double laot_acos (double x) {
  u32 hx = highword(x), ix = hx & 0x7FFFFFFF;
  double z, s, f;
  if (ix >= 0x3FF00000) {
    if (x == 1.0) return 0;
    if (x == -1.0) return 2.0 * pio2hi;
    return (x - x) / (x - x);
  }
  if (ix < 0x3FE00000) {
    if (ix <= 0x3C600000) return pio2hi;
    return pio2hi - (x - (pio2lo - x * asinpart(x * x)));
  }
  if (hx >> 31) {
    z = (1.0 + x) * 0.5;
    s = sqrt(z);
    return 2.0 * (pio2hi - (s + (asinpart(z) * s - pio2lo)));
  }
  z = (1.0 - x) * 0.5;
  s = sqrt(z);
  f = headof(s);
  return 2.0 * (f + (asinpart(z) * s + (z - f * f) / (s + f)));
}

/* }================================================================== */


/*
** {==================================================================
** Exponentials and logarithms
** ===================================================================
*/

#define ln2hi		6.93147180369123816490e-01
#define ln2lo		1.90821492927058770002e-10

/* z - z*(e^z + 1)/(e^z - 1) + 2, about, of 't' z^2 */
#define exppart(t) \
  ((t) * (1.66666666666666019037e-01 + (t) * (-2.77777777770155933842e-03 + \
   (t) * (6.61375632143793436117e-05 + (t) * (-1.65339022054652515390e-06 + \
   (t) * 4.13813679705723846039e-08)))))

double laot_exp (double x) {
  u32 hx = highword(x);
  int negative = (int)(hx >> 31), k = 0;
  double hi = x, lo = 0, xx, c, y;
  hx &= 0x7FFFFFFF;
  if (hx >= 0x4086232B) {
    if (x != x) return x;
    if (x > 709.782712893383973096) return HUGE_VAL;
    if (x < -745.13321910194110842) return 0;
  }
  if (hx > 0x3FD62E42) {  /* more than half ln 2 */
    if (hx >= 0x3FF0A2B2)  /* 1.5 ln 2 */
      k = (int)(1.44269504088896338700e+00 * x + (negative ? -0.5 : 0.5));
    else k = negative ? -1 : 1;
    hi = x - k * ln2hi;
    lo = k * ln2lo;
    x = hi - lo;
  }
  else if (hx <= 0x3E300000) return 1.0 + x;
  xx = x * x;
  c = x - exppart(xx);
  y = 1.0 + (x * c / (2.0 - c) - lo + hi);
  return k == 0 ? y : laot_ldexp(y, k);
}


/*
** The start of a logarithm: x = 2^k * (1 + f), sqrt(2)/2 < 1 + f < sqrt(2).
** '*r' is log(1 + f) - f + f*f/2, over s = f/(2 + f), less f*f/2. False if
** the logarithm is '*r' itself.
*/
static int logparts (double x, int *k, double *f, double *r) {
  u32 hx = highword(x);
  double s, z, w;
  *k = 0;
  if (hx < 0x00100000 || (hx >> 31)) {
    if (x == 0 || x != x || (hx >> 31)) {
      *r = x == 0 ? -HUGE_VAL : (x - x) / 0.0;
      return 0;
    }
    *k = -54;
    x *= 18014398509481984.0;  /* denormal: by 2^54 */
    hx = highword(x);
  }
  else if (hx >= 0x7FF00000) {
    *r = x;
    return 0;
  }
  hx += 0x3FF00000 - 0x3FE6A09E;
  *k += (int)(hx >> 20) - 0x3FF;
  hx = (hx & 0x000FFFFF) + 0x3FE6A09E;
  *f = fromwords(hx, lowword(x)) - 1.0;
  s = *f / (2.0 + *f);
  z = s * s;
  w = z * z;
  *r = z * (6.666666666666735130e-01 + w * (2.857142874366239149e-01 +
       w * (1.818357216161805012e-01 + w * 1.479819860511658591e-01))) +
       w * (3.999999999940941908e-01 + w * (2.222219843214978396e-01 +
       w * 1.531383769920937332e-01));
  *r = s * (0.5 * *f * *f + *r);
  return 1;
}


double laot_log (double x) {
  int k;
  double f, r;
  if (!logparts(x, &k, &f, &r)) return r;
  return r + k * ln2lo - 0.5 * f * f + f + k * ln2hi;
}


/*
** in another base: 1/ln(base) in two parts, and log(2) in it
*/
static double logbase (double x, double ihi, double ilo, double l2hi, double l2lo) {
  int k;
  double f, r, hfsq, hi, lo, y, w, vhi, vlo;
  if (!logparts(x, &k, &f, &r)) return r;
  hfsq = 0.5 * f * f;
  hi = headof(f - hfsq);
  lo = (f - hi) - hfsq + r;
  vhi = hi * ihi;
  y = k * l2hi;
  vlo = k * l2lo + (lo + hi) * ilo + lo * ihi;
  w = y + vhi;
  vlo += (y - w) + vhi;
  return vlo + w;
}


double laot_log2 (double x) {
  return logbase(x, 1.44269504072144627571e+00, 1.67517131648865118353e-10, 1.0, 0.0);
}


double laot_log10 (double x) {
  return logbase(x, 4.34294481878168880939e-01, 2.50829467116452752298e-11,
                    3.01029995663611771306e-01, 3.69423907715893078616e-13);
}


double laot_pow (double x, double y) {
  static const double bp[2] = {1.0, 1.5};
  static const double dph[2] = {0.0, 5.84962487220764160156e-01};
  static const double dpl[2] = {0.0, 1.35003920212974897128e-08};
  int hx = (int)highword(x), hy = (int)highword(y);
  u32 lx = lowword(x), ly = lowword(y);
  int ix = hx & 0x7FFFFFFF, iy = hy & 0x7FFFFFFF;
  int yisint = 0;  /* 1 odd, 2 even */
  int i, j, k, n;
  double ax, sign, t1, t2, t, u, v, w, z, r, yh, pl, ph;
  if (y == 0 || x == 1.0) return 1.0;
  if (x != x || y != y) return x + y;
  if (hx < 0) {
    if (iy >= 0x43400000) yisint = 2;
    else if (iy >= 0x3FF00000) {
      k = (iy >> 20) - 0x3FF;
      if (k > 20) {
        u32 whole = ly >> (52 - k);
        if (whole << (52 - k) == ly) yisint = 2 - (int)(whole & 1);
      }
      else if (ly == 0) {
        j = iy >> (20 - k);
        if (j << (20 - k) == iy) yisint = 2 - (j & 1);
      }
    }
  }
  if (ly == 0) {
    if (iy == 0x7FF00000) {  /* infinite */
      if (x == -1.0) return 1.0;
      if (ix >= 0x3FF00000) return hy >= 0 ? y : 0;
      return hy >= 0 ? 0 : -y;
    }
    if (iy == 0x3FF00000) return hy >= 0 ? x : 1.0 / x;
    if (hy == 0x40000000) return x * x;
    if (hy == 0x3FE00000 && hx >= 0) return sqrt(x);
  }
  ax = fabs(x);
  if (lx == 0 && (ix == 0x7FF00000 || ix == 0 || ix == 0x3FF00000)) {
    z = hy < 0 ? 1.0 / ax : ax;  /* infinite, 0 or -1 */
    if (hx < 0) {
      if (ix == 0x3FF00000 && yisint == 0) z = (z - z) / (z - z);
      else if (yisint == 1) z = -z;
    }
    return z;
  }
  if (hx < 0 && yisint == 0) return (x - x) / (x - x);
  sign = (hx < 0 && yisint == 1) ? -1.0 : 1.0;
#define TOOBIG	(sign * HUGE_VAL)
#define TOOSMALL	(sign * 0.0)
  if (iy > 0x41E00000) {  /* more than 2^31: x near 1, or nothing's left */
    if (iy > 0x43F00000) {
      if (ix <= 0x3FEFFFFF) return hy < 0 ? HUGE_VAL : 0;
      return hy > 0 ? HUGE_VAL : 0;
    }
    if (ix < 0x3FEFFFFF) return hy < 0 ? TOOBIG : TOOSMALL;
    if (ix > 0x3FF00000) return hy > 0 ? TOOBIG : TOOSMALL;
    t = ax - 1.0;
    w = (t * t) * (0.5 - t * (0.3333333333333333333333 - t * 0.25));
    u = 1.44269502162933349609e+00 * t;
    v = t * 1.92596299112661746887e-08 - w * 1.44269504088896338700e+00;
    t1 = headof(u + v);
    t2 = v - (t1 - u);
  }
  else {  /* log2(ax) = t1 + t2 */
    double ss, s2, sh, sl, th, tl;
    n = 0;
    if (ix < 0x00100000) {
      ax *= 9007199254740992.0;
      n -= 53;
      ix = (int)highword(ax);
    }
    n += (ix >> 20) - 0x3FF;
    j = ix & 0x000FFFFF;
    ix = j | 0x3FF00000;
    if (j <= 0x3988E) k = 0;
    else if (j < 0xBB67A) k = 1;
    else {
      k = 0;
      n++;
      ix -= 0x00100000;
    }
    ax = fromwords((u32)ix, lowword(ax));
    u = ax - bp[k];
    v = 1.0 / (ax + bp[k]);
    ss = u * v;
    sh = headof(ss);
    th = fromwords(((u32)ix >> 1 | 0x20000000) + 0x00080000 + ((u32)k << 18), 0);
    tl = ax - (th - bp[k]);
    sl = v * ((u - sh * th) - sh * tl);
    s2 = ss * ss;
    r = s2 * s2 * (5.99999999999994648725e-01 + s2 * (4.28571428578550184252e-01 +
        s2 * (3.33333329818377432918e-01 + s2 * (2.72728123808534006489e-01 +
        s2 * (2.30660745775561754067e-01 + s2 * 2.06975017800338417784e-01)))));
    r += sl * (sh + ss);
    s2 = sh * sh;
    th = headof(3.0 + s2 + r);
    tl = r - ((th - 3.0) - s2);
    u = sh * th;
    v = sl * th + tl * ss;
    ph = headof(u + v);
    pl = v - (ph - u);
    z = 9.61796700954437255859e-01 * ph;
    v = -7.02846165095275826516e-09 * ph + pl * 9.61796693925975554329e-01 + dpl[k];
    t = n;
    t1 = headof(((z + v) + dph[k]) + t);
    t2 = v - (((t1 - t) - dph[k]) - z);
  }
  /* y * log2(ax) = ph + pl */
  yh = headof(y);
  pl = (y - yh) * t1 + y * t2;
  ph = yh * t1;
  z = pl + ph;
  j = (int)highword(z);
  i = (int)lowword(z);
  if (j >= 0x40900000) {  /* 1024 or more */
    if (((j - 0x40900000) | i) != 0) return TOOBIG;
    if (pl + 8.0085662595372944372e-017 > z - ph) return TOOBIG;
  }
  else if ((j & 0x7FFFFFFF) >= 0x4090CC00) {  /* -1075 or less */
    if ((((u32)j - 0xC090CC00) | (u32)i) != 0) return TOOSMALL;
    if (pl <= z - ph) return TOOSMALL;
  }
  /* 2^(ph + pl) */
  i = j & 0x7FFFFFFF;
  k = (i >> 20) - 0x3FF;
  n = 0;
  if (i > 0x3FE00000) {  /* more than 0.5: its nearest whole number out */
    n = j + (0x00100000 >> (k + 1));
    k = ((n & 0x7FFFFFFF) >> 20) - 0x3FF;
    t = fromwords((u32)(n & ~(0x000FFFFF >> k)), 0);
    n = ((n & 0x000FFFFF) | 0x00100000) >> (20 - k);
    if (j < 0) n = -n;
    ph -= t;
  }
  t = headof(pl + ph);
  u = t * 6.93147182464599609375e-01;
  v = (pl - (t - ph)) * 6.93147180559945286227e-01 + t * -1.90465429995776804525e-09;
  z = u + v;
  w = v - (z - u);
  t = z * z;
  t1 = z - exppart(t);
  r = (z * t1) / (t1 - 2.0) - (w + z * w);
  z = 1.0 - (r - z);
  j = (int)highword(z) + (int)((u32)n << 20);
  if ((j >> 20) <= 0) z = laot_ldexp(z, n);
  else z = fromwords((u32)j, lowword(z));
  return sign * z;
}


double laot_sinh (double x) {
  double e;
  if (fabs(x) < 0.5) {  /* its series, as the difference would lose bits */
    double z = x * x, term = x, sum = x;
    int n;
    for (n = 2; n <= 16; n += 2) {
      term *= z / (n * (n + 1));
      sum += term;
    }
    return sum;
  }
  if (fabs(x) > 700.0) {  /* e^x too big before it's halved */
    e = laot_exp(fabs(x) * 0.5);
    return x < 0 ? -(0.5 * e) * e : (0.5 * e) * e;
  }
  e = laot_exp(x);
  return 0.5 * (e - 1.0 / e);
}


double laot_cosh (double x) {
  double e = laot_exp(fabs(x) > 700.0 ? fabs(x) * 0.5 : x);
  return fabs(x) > 700.0 ? (0.5 * e) * e : 0.5 * (e + 1.0 / e);
}


double laot_tanh (double x) {
  if (fabs(x) > 22.0) return x < 0 ? -1.0 : 1.0;
  return laot_sinh(x) / laot_cosh(x);
}

/* }================================================================== */


/*
** {==================================================================
** Numbers as text
** ===================================================================
*/

/*
** A float's digits, all of them: exactly its value, in words of 9 digits.
** Those of whole numbers go down from WHOLE, those of fractions up from it
** (2^1024 has 35 words, 2^-1074 1074 digits).
*/
#define BILLION		1000000000u
#define WHOLE		36
#define WORDS		(WHOLE + 122)

/* what 'digits' makes: at most 309 before the point and 99 after */
#define MAXDIGITS	410

/*
** 'x' (more than 0, finite) to 'count' digits ('fixed': to that many after
** the point), rounded to the nearest, a tie to the even one: into 'out',
** how many returned (0: it rounds to 0). '*e' is the first's power of ten.
*/
static int digits (double x, int count, int fixed, char *out, int *e) {
  u32 words[WORDS];
  int first = WHOLE, end = WHOLE, rest = 0, shift, n, i, power;
  u64 m;
  u32 p;
  if (fixed && count <= 3 && x < 2147483648.0 && x >= 1.0 / 2048) {
    /* as most are (a time's "%.2f"): x * 10^count, whole, in 64 bits */
    static const u32 tens[4] = { 1, 10, 100, 1000 };
    union { double d; u64 u; } bits;
    char all[20];
    u64 whole, part, half;
    bits.d = x;
    shift = 1075 - (int)(bits.u >> 52);  /* (22 to 63) */
    m = ((bits.u & (((u64)1 << 52) - 1)) | ((u64)1 << 52)) * tens[count];
    whole = m >> shift;
    part = m & (((u64)1 << shift) - 1);
    half = (u64)1 << (shift - 1);
    if (part > half || (part == half && (whole & 1))) whole++;
    for (n = 0; whole >> 32 != 0; whole /= 10) all[n++] = (char)('0' + whole % 10);
    for (p = (u32)whole; p != 0; p /= 10) all[n++] = (char)('0' + p % 10);
    for (i = 0; i < n; i++) out[i] = all[n - 1 - i];
    *e = n - 1 - count;
    return n;
  }
  x = laot_frexp(x, &shift);
  shift -= 53;  /* x = m * 2^shift */
  m = (u64)(x * 9007199254740992.0);
  while (shift < 0 && (m & 1) == 0) {
    m >>= 1;
    shift++;
  }
  for (; m != 0; m /= BILLION) words[--first] = (u32)(m % BILLION);
  while (shift > 0) {
    int by = shift < 29 ? shift : 29;
    u32 carry = 0;
    for (i = end - 1; i >= first; i--) {
      u64 t = ((u64)words[i] << by) + carry;
      words[i] = (u32)(t % BILLION);
      carry = (u32)(t / BILLION);
    }
    if (carry != 0) words[--first] = carry;
    shift -= by;
  }
  while (shift < 0) {
    int by = -shift < 9 ? -shift : 9;
    u32 carry = 0;
    for (i = first; i < end; i++) {
      u32 rest = words[i] & ((1u << by) - 1);
      words[i] = (words[i] >> by) + carry;
      carry = (BILLION >> by) * rest;
    }
    if (carry != 0) words[end++] = carry;
    if (words[first] == 0) first++;
    shift += by;
  }
  /* the first word's digits */
  power = 9 * (WHOLE - first) - 9;
  for (p = 10; words[first] >= p; p *= 10) {
    power++;
    if (p == BILLION) break;
  }
  *e = power;
  if (fixed) count += power + 1;
  if (count < 0) return 0;
  /* one more than wanted, then whether anything but zeros follows */
  n = 0;
  for (i = first; i < end && !rest; i++) {
    char nine[9];
    int d;
    p = words[i];
    for (d = 8; d >= 0; d--) {
      nine[d] = (char)('0' + p % 10);
      p /= 10;
    }
    /* (the first word without its leading zeros) */
    for (d = i == first ? 8 - (power - 9 * (WHOLE - first - 1)) : 0; d < 9; d++) {
      if (n <= count) out[n++] = nine[d];
      else if (nine[d] != '0') rest = 1;
    }
  }
  if (n <= count) return n;  /* all there are */
  n = count;
  if (out[n] > '5' || (out[n] == '5' && (rest || (n > 0 && (out[n - 1] & 1))))) {
    while (n > 0 && out[n - 1] == '9') n--;
    if (n > 0) out[n - 1]++;
    else {
      out[n++] = '1';
      ++*e;
    }
  }
  return n;
}


typedef struct Out {
  char *s;
  size_t size;  /* what's left, the ending '\0''s too */
  int n;
} Out;

static void put (Out *o, char c) {
  if (o->size > 1) {
    *o->s++ = c;
    o->size--;
  }
  o->n++;
}

static void putall (Out *o, const char *s, int n) {
  for (; n > 0; n--) put(o, *s++);
}

static void putmany (Out *o, char c, int n) {
  for (; n > 0; n--) put(o, c);
}


#define LEFT	1
#define PLUS	2
#define SPACE	4
#define ALT	8
#define ZERO	16

/*
** 'n' characters, of which 'prefix' (the sign, "0x") come before the zeros,
** padded to 'width'
*/
static void putpadded (Out *o, int flags, int width, const char *prefix,
                       int nprefix, const char *s, int n) {
  int pad = width - nprefix - n;
  if (!(flags & (LEFT | ZERO))) putmany(o, ' ', pad);
  putall(o, prefix, nprefix);
  if ((flags & (LEFT | ZERO)) == ZERO) putmany(o, '0', pad);
  putall(o, s, n);
  if (flags & LEFT) putmany(o, ' ', pad);
}


static void putfloat (Out *o, int flags, int width, int precision, char type,
                      double x) {
  char all[MAXDIGITS], body[MAXDIGITS + 16];
  char sign[1];
  int nsign = 0, n = 0, count = 0, e = 0, i;
  char kind = (char)(type | 0x20);
  int upper = kind != type;
  if (highword(x) >> 31 && x == x) {
    sign[nsign++] = '-';
    x = -x;
  }
  else if (flags & PLUS) sign[nsign++] = '+';
  else if (flags & SPACE) sign[nsign++] = ' ';
  if (x != x || x == HUGE_VAL) {
    putpadded(o, flags & ~ZERO, width, sign, nsign,
              x != x ? (upper ? "NAN" : "nan") : (upper ? "INF" : "inf"), 3);
    return;
  }
  if (precision < 0) precision = 6;
  if (kind == 'g') {  /* of the other two, the one it's in */
    if (precision == 0) precision = 1;
    if (x != 0) count = digits(x, precision, 0, all, &e);
    if (e < -4 || e >= precision) {
      kind = 'e';
      precision--;
    }
    else {
      kind = 'f';
      precision -= e + 1;
    }
    if (!(flags & ALT)) {  /* without the zeros it'd end in */
      int last = count;
      while (last > 0 && all[last - 1] == '0') last--;
      i = kind == 'e' ? last - 1 : last - e - 1;
      if (precision > i) precision = i > 0 ? i : 0;
    }
  }
  else if (x != 0)
    count = digits(x, kind == 'e' ? precision + 1 : precision, kind == 'f', all, &e);
  if (kind == 'f') {
    if (count == 0) e = 0;
    for (i = e; i >= 0; i--)
      body[n++] = (char)(e - i < count ? all[e - i] : '0');
    if (e < 0) body[n++] = '0';
    if (precision > 0 || (flags & ALT)) body[n++] = '.';
    for (i = -1; i >= -precision; i--)
      body[n++] = (char)(count > 0 && e >= i && e - i < count ? all[e - i] : '0');
  }
  else {
    body[n++] = (char)(count > 0 ? all[0] : '0');
    if (precision > 0 || (flags & ALT)) body[n++] = '.';
    for (i = 1; i <= precision; i++) body[n++] = (char)(i < count ? all[i] : '0');
    body[n++] = upper ? 'E' : 'e';
    body[n++] = e < 0 ? '-' : '+';
    if (e < 0) e = -e;
    if (e >= 100) body[n++] = (char)('0' + e / 100);
    body[n++] = (char)('0' + e / 10 % 10);
    body[n++] = (char)('0' + e % 10);
  }
  putpadded(o, flags, width, sign, nsign, body, n);
}


static void putinteger (Out *o, int flags, int width, int precision, char type,
                        u64 u) {
  char all[108];  /* (Lua's precisions have two digits) */
  char prefix[2];
  int nprefix = 0, at = (int)sizeof(all), zero = u == 0;
  if (precision >= 0) flags &= ~ZERO;
  else precision = 1;
  if (type == 'd') {
    if ((long long)u < 0) {
      prefix[nprefix++] = '-';
      u = 0 - u;
    }
    else if (flags & PLUS) prefix[nprefix++] = '+';
    else if (flags & SPACE) prefix[nprefix++] = ' ';
  }
  if (type == 'd' || type == 'u') {
    while (u >> 32 != 0) {  /* 9 digits at a time: the rest in 32 bits */
      u32 nine = (u32)(u % BILLION);
      int i;
      u /= BILLION;
      for (i = 0; i < 9; i++) {
        all[--at] = (char)('0' + nine % 10);
        nine /= 10;
      }
    }
    {
      u32 rest = (u32)u;
      for (; rest != 0; rest /= 10) all[--at] = (char)('0' + rest % 10);
    }
  }
  else {
    int bits = type == 'o' ? 3 : 4;
    const char *names = type == 'X' ? "0123456789ABCDEF" : "0123456789abcdef";
    for (; u != 0; u >>= bits) all[--at] = names[(int)u & ((1 << bits) - 1)];
    if (flags & ALT) {
      if (type == 'o') {
        if (precision <= (int)sizeof(all) - at) precision = (int)sizeof(all) - at + 1;
      }
      else if (!zero) {
        prefix[nprefix++] = '0';
        prefix[nprefix++] = type;
      }
    }
  }
  while ((int)sizeof(all) - at < precision && at > 0) all[--at] = '0';
  putpadded(o, flags, width, prefix, nprefix, all + at, (int)sizeof(all) - at);
}


int laot_sprintf (char *s, size_t size, const char *format, ...) {
  va_list args;
  Out o;
  o.s = s;
  o.size = size;
  o.n = 0;
  va_start(args, format);
  for (; *format != '\0'; format++) {
    int flags = 0, width = 0, precision = -1, longs = 0;
    if (*format != '%' || *++format == '%') {
      put(&o, *format);
      continue;
    }
    for (;; format++) {
      if (*format == '-') flags |= LEFT;
      else if (*format == '+') flags |= PLUS;
      else if (*format == ' ') flags |= SPACE;
      else if (*format == '#') flags |= ALT;
      else if (*format == '0') flags |= ZERO;
      else break;
    }
    for (; *format >= '0' && *format <= '9'; format++) width = width * 10 + (*format - '0');
    if (*format == '.') {
      precision = 0;
      for (format++; *format >= '0' && *format <= '9'; format++)
        precision = precision * 10 + (*format - '0');
    }
    for (; *format == 'l'; format++) longs++;
    switch (*format) {
      case 'c': {
        char c = (char)va_arg(args, int);
        putpadded(&o, flags & ~ZERO, width, NULL, 0, &c, 1);
        break;
      }
      case 's': {
        const char *text = va_arg(args, const char *);
        int n = 0;
        while ((precision < 0 || n < precision) && text[n] != '\0') n++;
        putpadded(&o, flags & ~ZERO, width, NULL, 0, text, n);
        break;
      }
      case 'd': case 'i':
        putinteger(&o, flags, width, precision, 'd',
                   longs == 2 ? va_arg(args, u64) : (u64)(long long)va_arg(args, int));
        break;
      case 'u': case 'o': case 'x': case 'X':
        putinteger(&o, flags, width, precision, *format,
                   longs == 2 ? va_arg(args, u64) : (u64)va_arg(args, u32));
        break;
      case 'p':
        putinteger(&o, flags | ALT, width, precision, 'x', (u64)(size_t)va_arg(args, void *));
        break;
      default:  /* e, f, g and theirs: all Lua lets through */
        putfloat(&o, flags, width, precision, *format, va_arg(args, double));
        break;
    }
  }
  va_end(args);
  if (size > 0) *o.s = '\0';
  return o.n;
}


/*
** The nearest double to a numeral of 15 digits at most, its power of ten
** within 22 (as most Lua writes are); to others, one within a few of its
** last place's.
*/
double laot_strtod (const char *s, char **end) {
  static const double tens[23] = {
    1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9, 1e10, 1e11, 1e12, 1e13,
    1e14, 1e15, 1e16, 1e17, 1e18, 1e19, 1e20, 1e21, 1e22
  };
  const char *start = s;
  u64 m = 0;
  int power = 0, any = 0, negative = 0, point = 0;
  double x;
  while (*s == ' ' || (*s >= '\t' && *s <= '\r')) s++;
  if (*s == '-' || *s == '+') negative = *s++ == '-';
  for (;; s++) {
    if (*s == '.' && !point) point = 1;
    else if (*s >= '0' && *s <= '9') {
      any = 1;
      if (m < 1000000000000000000ULL) {  /* 18 digits, at least, kept */
        m = m * 10 + (u64)(*s - '0');
        power -= point;
      }
      else power += !point;
    }
    else break;
  }
  if (!any) s = start;
  else if (*s == 'e' || *s == 'E') {
    const char *at = s + 1;
    int down = 0, e = 0;
    if (*at == '-' || *at == '+') down = *at++ == '-';
    if (*at >= '0' && *at <= '9') {
      for (; *at >= '0' && *at <= '9'; at++)
        if (e < 100000) e = e * 10 + (*at - '0');
      power += down ? -e : e;
      s = at;
    }
  }
  if (end != NULL) *end = (char *)s;
  if (m == 0) return negative ? -0.0 : 0.0;
  x = (double)(u32)(m >> 32) * 4294967296.0 + (double)(u32)m;
  if (power > 400) power = 400;
  if (power < -400) power = -400;
  for (; power > 22; power -= 22) x *= tens[22];
  for (; power < -22; power += 22) x /= tens[22];
  if (power < 0) x /= tens[-power];
  else x *= tens[power];
  return negative ? -x : x;
}

/* }================================================================== */


/* Marsaglia's xorshift32 */
static u32 seeded = 1;

int laot_rand (void) {
  seeded ^= seeded << 13;
  seeded ^= seeded >> 17;
  seeded ^= seeded << 5;
  return (int)(seeded >> 1);
}


void laot_srand (unsigned int seed) {
  seeded = seed * 2654435761u + 1;  /* (near seeds far apart) */
  if (seeded == 0) seeded = 1;  /* its one state that stays */
}
