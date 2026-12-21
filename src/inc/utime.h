#ifndef CSOS_UTIME_H
#define CSOS_UTIME_H

#ifdef __cplusplus
extern "C" {
#endif

#include <sys/types.h>
#include <sys/time.h>

struct utimbuf
{
    time_t actime;
    time_t modtime;
};

int utime(const char *path, const struct utimbuf *times);
int utimes(const char *path, const struct timeval times[2]);

#ifdef __cplusplus
}
#endif

#endif