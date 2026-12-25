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
    if (x == 0.0)
        return y > 0.0 ? 0.0 : HUGE_VAL;
    if (x == 1.0)
        return 1.0;
    n = (long long)y;
    if ((double)n == y)
    {
        if (n < 0)
        {
            neg = 1;
            n = -n;
        }
        if (n > 0x7fffffffLL)
            n = 0x7fffffffLL;
        while (n > 0)
        {
            if (n & 1)
                r *= x;
            x *= x;
            n >>= 1;
        }
        return neg ? 1.0 / r : r;
    }
    if (x < 0.0)
        return NAN;
    return exp(y * log(x));
}

double exp(double x)
{
    double kd;
    long long k;
    double r;
    double term;
    double sum;
    int i;

    if (x != x)
        return x;
    if (x > 709.782712893384)
        return HUGE_VAL;
    if (x < -745.1332191019411)
        return 0.0;
    kd = x / M_LN2;
    k = (long long)(kd >= 0.0 ? kd + 0.5 : kd - 0.5);
    r = x - (double)k * M_LN2;
    term = 1.0;
    sum = 1.0;
    for (i = 1; i <= 20; i++)
    {
        term *= r / (double)i;
        sum += term;
    }
    return ldexp(sum, (int)k);
}

double log(double x)
{
    int e;
    double m;
    double y;
    double y2;
    double term;
    double sum;
    int i;

    if (x != x || x < 0.0)
        return NAN;
    if (x == 0.0)
        return -HUGE_VAL;
    if (isinf(x))
        return x;
    m = frexp(x, &e);
    if (m < 0.70710678118654752440)
    {
        m *= 2.0;
        e--;
    }
    y = (m - 1.0) / (m + 1.0);
    y2 = y * y;
    term = y;
    sum = 0.0;
    for (i = 1; i <= 31; i += 2)
    {
        sum += term / (double)i;
        term *= y2;
    }
    return 2.0 * sum + (double)e * M_LN2;
}

double log10(double x)
{
    return log(x) / M_LN10;
}

static double sin_cos_reduce(double x, int *quadrant)
{
    double t;
    long long q;

    t = x / M_PI_2;
    q = (long long)(t >= 0.0 ? t + 0.5 : t - 0.5);
    *quadrant = (int)(q & 3);
    return x - (double)q * M_PI_2;
}

double sin(double x)
{
    int q;
    double r = sin_cos_reduce(x, &q);
    double r2 = r * r;
    double term = r;
    double sum = r;
    int i;

    for (i = 1; i <= 9; i++)
    {
        term *= -r2 / ((double)(2 * i) * (double)(2 * i + 1));
        sum += term;
    }
    switch (q)
    {
    case 0:
        return sum;
    case 1:
        return cos(r);
    case 2:
        return -sum;
    default:
        return -cos(r);
    }
}

double cos(double x)
{
    int q;
    double r = sin_cos_reduce(x, &q);
    double r2 = r * r;
    double term = 1.0;
    double sum = 1.0;
    int i;

    for (i = 1; i <= 9; i++)
    {
        term *= -r2 / ((double)(2 * i - 1) * (double)(2 * i));
        sum += term;
    }
    switch (q)
    {
    case 0:
        return sum;
    case 1:
        return -sin(r);
    case 2:
        return -sum;
    default:
        return sin(r);
    }
}

double tan(double x)
{
    double c = cos(x);

    if (c == 0.0)
        return NAN;
    return sin(x) / c;
}

double atan(double x)
{
    int neg = 0;
    int inv = 0;
    double r;
    double r2;
    double term;
    double sum;
    int i;

    if (x != x)
        return x;
    if (x < 0.0)
    {
        neg = 1;
        x = -x;
    }
    if (x > 1.0)
    {
        inv = 1;
        x = 1.0 / x;
    }
    if (x > 0.41421356237309504880)
        r = M_PI_4 + atan((x - 1.0) / (x + 1.0));
    else
    {
        r2 = x * x;
        term = x;
        sum = 0.0;
        for (i = 1; i <= 41; i += 2)
        {
            sum += term / (double)i;
            term *= -r2;
        }
        r = sum;
    }
    if (inv)
        r = M_PI_2 - r;
    return neg ? -r : r;
}

double atan2(double y, double x)
{
    if (x > 0.0)
        return atan(y / x);
    if (x < 0.0)
        return y >= 0.0 ? atan(y / x) + M_PI : atan(y / x) - M_PI;
    if (y > 0.0)
        return M_PI_2;
    if (y < 0.0)
        return -M_PI_2;
    return 0.0;
}

double asin(double x)
{
    if (x > 1.0 || x < -1.0)
        return NAN;
    return atan2(x, sqrt(1.0 - x * x));
}

double acos(double x)
{
    if (x > 1.0 || x < -1.0)
        return NAN;
    return M_PI_2 - asin(x);
}

double sinh(double x)
{
    return (exp(x) - exp(-x)) * 0.5;
}

double cosh(double x)
{
    return (exp(x) + exp(-x)) * 0.5;
}

double tanh(double x)
{
    double e = exp(2.0 * x);

    return (e - 1.0) / (e + 1.0);
}

double round(double x)
{
    if (x != x || isinf(x) || x == 0.0)
        return x;
    if (x > 0.0)
        return floor(x + 0.5);
    return ceil(x - 0.5);
}

long long llrint(double x)
{
    return (long long)round(x);
}

long long llround(double x)
{
    return (long long)round(x);
}

long long llroundl(long double x)
{
    return (long long)(x >= 0.0L ? x + 0.5L : x - 0.5L);
}

long double ceill(long double x)
{
    return (long double)ceil((double)x);
}

long lround(double x)
{
    return (long)round(x);
}
