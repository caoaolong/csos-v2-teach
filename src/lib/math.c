#include "math.h"
#include <stddef.h>

double fabs(double x)
{
    return x < 0.0 ? -x : x;
}

float fabsf(float x)
{
    return x < 0.0f ? -x : x;
}

long double fabsl(long double x)
{
    return x < 0.0L ? -x : x;
}

double floor(double x)
{
    long long i;

    if (x != x || x >= 9223372036854775807.0 ||
        x <= -9223372036854775807.0)
        return x;
    i = (long long)x;
    if ((double)i > x)
        i--;
    return (double)i;
}

double ceil(double x)
{
    long long i;

    if (x != x || x >= 9223372036854775807.0 ||
        x <= -9223372036854775807.0)
        return x;
    i = (long long)x;
    if ((double)i < x)
        i++;
    return (double)i;
}

double ldexp(double x, int exp)
{
    while (exp > 0)
    {
        x *= 2.0;
        exp--;
    }
    while (exp < 0)
    {
        x *= 0.5;
        exp++;
    }
    return x;
}

float ldexpf(float x, int exp)
{
    while (exp > 0)
    {
        x *= 2.0f;
        exp--;
    }
    while (exp < 0)
    {
        x *= 0.5f;
        exp++;
    }
    return x;
}

long double ldexpl(long double x, int exp)
{
    while (exp > 0)
    {
        x *= 2.0L;
        exp--;
    }
    while (exp < 0)
    {
        x *= 0.5L;
        exp++;
    }
    return x;
}

double frexp(double x, int *exp)
{
    int e = 0;

    if (x == 0.0)
    {
        if (exp != NULL)
            *exp = 0;
        return 0.0;
    }
    while (x >= 1.0)
    {
        x *= 0.5;
        e++;
    }
    while (x < 0.5)
    {
        x *= 2.0;
        e--;
    }
    if (exp != NULL)
        *exp = e;
    return x;
}

float frexpf(float x, int *exp)
{
    double d = frexp((double)x, exp);

    return (float)d;
}

long double frexpl(long double x, int *exp)
{
    double d = frexp((double)x, exp);

    return (long double)d;
}

double sqrt(double x)
{
    double g;
    int i;

    if (x <= 0.0)
        return 0.0;
    g = x > 1.0 ? x : 1.0;
    for (i = 0; i < 64; i++)
        g = 0.5 * (g + x / g);
    return g;
}

float sqrtf(float x)
{
    return (float)sqrt((double)x);
}

double modf(double x, double *iptr)
{
    double i;

    if (x != x)
    {
        if (iptr != NULL)
            *iptr = x;
        return x;
    }
    if (x >= 9223372036854775807.0 || x <= -9223372036854775807.0)
    {
        if (iptr != NULL)
            *iptr = x;
        return x < 0.0 ? -0.0 : 0.0;
    }
    i = (double)(long long)x;
    if (iptr != NULL)
        *iptr = i;
    return x - i;
}

double fmod(double x, double y)
{
    long long q;

    if (y == 0.0)
        return x;
    q = (long long)(x / y);
    return x - (double)q * y;
}

double pow(double x, double y)
{
    long long n;
    double r = 1.0;
    int neg = 0;

    if (y == 0.0)
        return 1.0;
    n = (long long)y;
    if ((double)n != y)
    {
        /* integer exponents are the common compiler/runtime case */
        return (x == 1.0) ? 1.0 : x;
    }
    if (n < 0)
    {
        neg = 1;
        n = -n;
    }
    while (n > 0)
    {
        if (n & 1)
            r *= x;
        x *= x;
        n >>= 1;
    }
    return neg ? 1.0 / r : r;
}
