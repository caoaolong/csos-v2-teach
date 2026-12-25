#ifndef CSOS_SYS_TIME_H
#define CSOS_SYS_TIME_H

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/types.h>

struct timeval
{
    time_t tv_sec;
    suseconds_t tv_usec;
};

#include <sys/select.h>

struct timezone
{
    int tz_minuteswest;
    int tz_dsttime;
};

struct itimerval
{
    struct timeval it_interval;
    struct timeval it_value;
};

#define ITIMER_REAL 0
#define ITIMER_VIRTUAL 1
#define ITIMER_PROF 2

int getitimer(int which, struct itimerval *curr_value);
int setitimer(int which, const struct itimerval *new_value,
              struct itimerval *old_value);

int gettimeofday(struct timeval *tv, struct timezone *tz);
int settimeofday(const struct timeval *tv, const struct timezone *tz);
int utimes(const char *path, const struct timeval times[2]);

#ifndef timerisset
#define timerisset(tvp) ((tvp)->tv_sec || (tvp)->tv_usec)
#endif
#ifndef timerclear
#define timerclear(tvp) ((tvp)->tv_sec = (tvp)->tv_usec = 0)
#endif
#ifndef timercmp
#define timercmp(a, b, CMP) \
    (((a)->tv_sec == (b)->tv_sec) ? ((a)->tv_usec CMP (b)->tv_usec) : \
     ((a)->tv_sec CMP (b)->tv_sec))
#endif
#ifndef timeradd
#define timeradd(a, b, result) \
    do { (result)->tv_sec = (a)->tv_sec + (b)->tv_sec; \
         (result)->tv_usec = (a)->tv_usec + (b)->tv_usec; \
         if ((result)->tv_usec >= 1000000) { (result)->tv_sec++; \
             (result)->tv_usec -= 1000000; } } while (0)
#endif
#ifndef timersub
#define timersub(a, b, result) \
    do { (result)->tv_sec = (a)->tv_sec - (b)->tv_sec; \
         (result)->tv_usec = (a)->tv_usec - (b)->tv_usec; \
         if ((result)->tv_usec < 0) { (result)->tv_sec--; \
             (result)->tv_usec += 1000000; } } while (0)
#endif

#ifdef __cplusplus
}
#endif

#endif
