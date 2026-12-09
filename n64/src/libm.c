/* The console's math functions (n64/override/math.h), in single precision: enough for the game. */
#include <math.h>

float floorf(float x) {
    if (!(fabsf(x) < 8388608.0f)) { return x; } /* already whole (or NaN) */
    float t = (float) (int) x;                   /* toward zero */
    return t > x ? t - 1.0f : t;
}
double floor(double x) { return fabs(x) < 2147483648.0 ? floorf(x) : x; }

float ceilf(float x) { return -floorf(-x); }
double ceil(double x) { return -floor(-x); }

float roundf(float x) { return x < 0.0f ? -floorf(0.5f - x) : floorf(x + 0.5f); }
double round(double x) { return roundf(x); }

double sin(double x) { return sinf(x); }
double cos(double x) { return cosf(x); }

/* x less the whole multiples of y in it, its sign x's (exact while x / y fits an int, as DJUI's angles do). */
float fmodf(float x, float y) {
    if (y == 0.0f || isnan(x) || isinf(x)) { return NAN; }
    float q = x / y;
    if (!(fabsf(q) < 2147483648.0f)) { return 0.0f; }
    return x - (float) (int) q * y;
}

float tanf(float x) { return sinf(x) / cosf(x); }

float fminf(float a, float b) { return isnan(a) ? b : isnan(b) ? a : a < b ? a : b; }
double fmin(double a, double b) { return isnan(a) ? b : isnan(b) ? a : a < b ? a : b; }
float fmaxf(float a, float b) { return isnan(a) ? b : isnan(b) ? a : a > b ? a : b; }
double fmax(double a, double b) { return isnan(a) ? b : isnan(b) ? a : a > b ? a : b; }

/* Cephes' atanf: atan(z) for z >= 0, from a polynomial on [0, tan(pi/8)]. */
static float atan_positive(float z) {
    float base = 0.0f;
    if (z > 2.414213562f) {        /* tan(3pi/8) */
        base = (float) (M_PI / 2);
        z = -1.0f / z;
    } else if (z > 0.414213562f) { /* tan(pi/8) */
        base = (float) (M_PI / 4);
        z = (z - 1.0f) / (z + 1.0f);
    }
    float zz = z * z;
    return base + (((8.05374449538e-2f * zz - 1.38776856032e-1f) * zz + 1.99777106478e-1f) * zz
                   - 3.33329491539e-1f) * zz * z + z;
}

/* The C library's atan2. (coopdx has its own atan2f, src/engine/math_util.c: SM64's, a yaw.) */
double atan2(double yd, double xd) {
    float y = yd, x = xd;
    if (x == 0.0f) {
        return y > 0.0f ? M_PI / 2 : y < 0.0f ? -M_PI / 2 : 0.0;
    }
    float a = atan_positive(fabsf(y / x));
    if (x < 0.0f) { a = (float) M_PI - a; }
    return y < 0.0f ? -a : a;
}
