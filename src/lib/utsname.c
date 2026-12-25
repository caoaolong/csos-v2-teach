#include <sys/utsname.h>
#include <string.h>

int uname(struct utsname *buf)
{
    if (buf == NULL)
        return -1;
    memset(buf, 0, sizeof(*buf));
    strcpy(buf->sysname, "CSOS");
    strcpy(buf->nodename, "csos");
    strcpy(buf->release, "2.0");
    strcpy(buf->version, "CSOS");
    strcpy(buf->machine, "x86_64");
    return 0;
}
