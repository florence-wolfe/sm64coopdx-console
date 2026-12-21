/* The console's <math.h>: coopdx's (include/libc/math.h) declares only a few of the functions its code
 * calls, and an undeclared one returning a float reads the wrong register. libultra has sinf, cosf and
 * sqrtf; the rest are n64/src/libm.c's, in single precision, or the FPU's own. */
#ifndef MATH_H
#define MATH_H

#define M_PI 3.14159265358979323846
#define INFINITY __builtin_inff()
#define NAN __builtin_nanf("")
#define HUGE_VAL __builtin_huge_val()
#define HUGE_VALF __builtin_huge_valf()

float sinf(float);
float cosf(float);
float sqrtf(float);
double sin(double);
double cos(double);
float floorf(float);
double floor(double);
float ceilf(float);
double ceil(double);
float roundf(float);
double round(double);
float atan2f(float, float); /* coopdx's (src/engine/math_util.c): SM64's, a yaw */
double atan2(double, double);
float fminf(float, float);
double fmin(double, double);
float fmaxf(float, float);
double fmax(double, double);
float fmodf(float, float);
float tanf(float);

#define fabsf(x) __builtin_fabsf(x)
#define fabs(x) __builtin_fabs(x)
#define sqrtf(x) __builtin_sqrtf(x) /* the FPU's instruction, not a call to libultra's function of it */
#define sqrt(x) __builtin_sqrt(x)
#define isnan(x) __builtin_isnan(x)
#define isinf(x) __builtin_isinf(x)

#endif
