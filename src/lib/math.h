#ifndef CSOS_MATH_H
#define CSOS_MATH_H

#ifdef __cplusplus
extern "C" {
#endif

#define HUGE_VAL (__builtin_huge_val())
#define HUGE_VALF (__builtin_huge_valf())
#define HUGE_VALL (__builtin_huge_vall())
#define INFINITY (__builtin_inff())
#define NAN (__builtin_nanf(""))
#define M_E 2.7182818284590452354
#define M_LOG2E 1.4426950408889634074
#define M_LOG10E 0.43429448190325182765
#define M_LN2 0.69314718055994530942
#define M_LN10 2.30258509299404568402
#define M_PI 3.14159265358979323846
#define M_PI_2 1.57079632679489661923
#define M_PI_4 0.78539816339744830962
#define M_1_PI 0.31830988618379067154
#define M_2_PI 0.63661977236758134308
#define M_2_SQRTPI 1.12837916709551257390
#define M_SQRT2 1.41421356237309504880
#define M_SQRT1_2 0.70710678118654752440

#define isnan(x) ((x) != (x))
#define isinf(x) (((x) == HUGE_VAL) || ((x) == -HUGE_VAL) || \
                  ((x) == HUGE_VALF) || ((x) == -HUGE_VALF) || \
                  ((x) == HUGE_VALL) || ((x) == -HUGE_VALL))
#define isfinite(x) (!isnan(x) && !isinf(x))
#define signbit(x) ((x) < 0)

double fabs(double x);
float fabsf(float x);
long double fabsl(long double x);
double floor(double x);
double ceil(double x);
double ldexp(double x, int exp);
float ldexpf(float x, int exp);
long double ldexpl(long double x, int exp);
double frexp(double x, int *exp);
float frexpf(float x, int *exp);
long double frexpl(long double x, int *exp);
double sqrt(double x);
float sqrtf(float x);
double pow(double x, double y);
double modf(double x, double *iptr);
double fmod(double x, double y);
double round(double x);
long long llrint(double x);
long long llround(double x);
long lround(double x);
long long llroundl(long double x);
long double ceill(long double x);
double exp(double x);
double log(double x);
double log10(double x);
double sin(double x);
double cos(double x);
double tan(double x);
double asin(double x);
double acos(double x);
double atan(double x);
double atan2(double y, double x);
double sinh(double x);
double cosh(double x);
double tanh(double x);

#ifdef __cplusplus
}
#endif

#endif
