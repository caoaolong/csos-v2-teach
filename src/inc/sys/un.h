#ifndef CSOS_SYS_UN_H
#define CSOS_SYS_UN_H

/* sockaddr_un 定义在 <sys/socket.h> 中，同时保留标准 <sys/un.h> 入口。 */
#include <stddef.h>
#include <string.h>
#include <sys/socket.h>

#ifndef SUN_LEN
#define SUN_LEN(su) \
    (offsetof(struct sockaddr_un, sun_path) + strlen((su)->sun_path))
#endif

#endif
