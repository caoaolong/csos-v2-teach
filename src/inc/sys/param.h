#ifndef CSOS_SYS_PARAM_H
#define CSOS_SYS_PARAM_H

#ifdef __cplusplus
extern "C" {
#endif

#include <limits.h>
#include <sys/types.h>

#ifndef MAXPATHLEN
#define MAXPATHLEN PATH_MAX
#endif
#ifndef MAXNAMLEN
#define MAXNAMLEN NAME_MAX
#endif

#ifndef MIN
#define MIN(a, b) ((a) < (b) ? (a) : (b))
#endif
#ifndef MAX
#define MAX(a, b) ((a) > (b) ? (a) : (b))
#endif

#ifndef howmany
#define howmany(x, y) (((x) + ((y) - 1)) / (y))
#endif
#ifndef roundup
#define roundup(x, y) ((((x) + ((y) - 1)) / (y)) * (y))
#endif

#ifdef __cplusplus
}
#endif

#endif
