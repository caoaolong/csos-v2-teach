#include "string.h"
#include "stdlib.h"
#include "errno.h"

unsigned long strlen(const char *s)
{
    unsigned long n = 0;

    while (s[n] != '\0')
        n++;
    return n;
}

char *strcpy(char *dst, const char *src)
{
    char *d = dst;

    while ((*d++ = *src++) != '\0')
        ;
    return dst;
}

char *strncpy(char *dst, const char *src, unsigned long n)
{
    unsigned long i = 0;

    while (i < n && src[i] != '\0')
    {
        dst[i] = src[i];
        i++;
    }
    while (i < n)
        dst[i++] = '\0';
    return dst;
}

char *strcat(char *dst, const char *src)
{
    strcpy(dst + strlen(dst), src);
    return dst;
}

int strcmp(const char *a, const char *b)
{
    while (*a != '\0' && *a == *b)
    {
        a++;
        b++;
    }
    return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

int strncmp(const char *a, const char *b, unsigned long n)
{
    while (n > 0)
    {
        if (*a != *b)
            return (int)(unsigned char)*a - (int)(unsigned char)*b;
        if (*a == '\0')
            return 0;
        a++;
        b++;
        n--;
    }
    return 0;
}

static int str_lower(int c)
{
    if (c >= 'A' && c <= 'Z')
        return c + ('a' - 'A');
    return c;
}

int strcasecmp(const char *a, const char *b)
{
    for (;;)
    {
        int ca = str_lower((unsigned char)*a);
        int cb = str_lower((unsigned char)*b);

        if (ca != cb)
            return ca - cb;
        if (ca == '\0')
            return 0;
        a++;
        b++;
    }
}

int strcoll(const char *a, const char *b)
{
    return strcmp(a, b);
}

unsigned long strxfrm(char *dst, const char *src, unsigned long n)
{
    unsigned long len = strlen(src);

    if (n > 0)
    {
        unsigned long i;

        for (i = 0; i < len && i + 1 < n; i++)
            dst[i] = src[i];
        dst[i < n ? i : n - 1] = '\0';
    }
    return len;
}

int strncasecmp(const char *a, const char *b, unsigned long n)
{
    while (n > 0)
    {
        int ca = str_lower((unsigned char)*a);
        int cb = str_lower((unsigned char)*b);

        if (ca != cb)
            return ca - cb;
        if (ca == '\0')
            return 0;
        a++;
        b++;
        n--;
    }
    return 0;
}

char *strchr(const char *s, int c)
{
    char ch = (char)c;

    while (*s != '\0')
    {
        if (*s == ch)
            return (char *)s;
        s++;
    }
    return (ch == '\0') ? (char *)s : (char *)NULL;
}

void *memcpy(void *dst, const void *src, unsigned long n)
{
    unsigned long i;
    char *d = (char *)dst;
    const char *s = (const char *)src;

    for (i = 0; i < n; i++)
        d[i] = s[i];
    return dst;
}

void *memset(void *s, int c, unsigned long n)
{
    unsigned long i;
    char *p = (char *)s;

    for (i = 0; i < n; i++)
        p[i] = (char)c;
    return s;
}

int memcmp(const void *a, const void *b, unsigned long n)
{
    const unsigned char *p = (const unsigned char *)a;
    const unsigned char *q = (const unsigned char *)b;

    while (n > 0)
    {
        if (*p != *q)
            return (int)*p - (int)*q;
        p++;
        q++;
        n--;
    }
    return 0;
}

void *memmove(void *dst, const void *src, unsigned long n)
{
    unsigned char *d = (unsigned char *)dst;
    const unsigned char *s = (const unsigned char *)src;

    if (d == s || n == 0)
        return dst;
    if (d < s)
    {
        unsigned long i;

        for (i = 0; i < n; i++)
            d[i] = s[i];
    }
    else
    {
        unsigned long i = n;

        while (i > 0)
        {
            i--;
            d[i] = s[i];
        }
    }
    return dst;
}

void *memchr(const void *s, int c, unsigned long n)
{
    const unsigned char *p = (const unsigned char *)s;

    while (n > 0)
    {
        if (*p == (unsigned char)c)
            return (void *)p;
        p++;
        n--;
    }
    return NULL;
}

char *strncpy(char *dst, const char *src, unsigned long n);

char *strncat(char *dst, const char *src, unsigned long n)
{
    char *d = dst + strlen(dst);

    while (n > 0 && *src != '\0')
    {
        *d++ = *src++;
        n--;
    }
    *d = '\0';
    return dst;
}

char *strrchr(const char *s, int c)
{
    const char *last = NULL;
    char ch = (char)c;

    while (*s != '\0')
    {
        if (*s == ch)
            last = s;
        s++;
    }
    if (ch == '\0')
        return (char *)s;
    return (char *)last;
}

unsigned long strnlen(const char *s, unsigned long maxlen)
{
    unsigned long n = 0;

    while (n < maxlen && s[n] != '\0')
        n++;
    return n;
}

char *strstr(const char *haystack, const char *needle)
{
    unsigned long i;
    unsigned long n;

    if (*needle == '\0')
        return (char *)haystack;
    n = strlen(needle);
    for (i = 0; haystack[i] != '\0'; i++)
    {
        if (strncmp(haystack + i, needle, n) == 0)
            return (char *)(haystack + i);
    }
    return NULL;
}

unsigned long strspn(const char *s, const char *accept)
{
    unsigned long n = 0;

    while (s[n] != '\0' && strchr(accept, s[n]) != NULL)
        n++;
    return n;
}

unsigned long strcspn(const char *s, const char *reject)
{
    unsigned long n = 0;

    while (s[n] != '\0' && strchr(reject, s[n]) == NULL)
        n++;
    return n;
}

char *strpbrk(const char *s, const char *accept)
{
    while (*s != '\0')
    {
        if (strchr(accept, *s) != NULL)
            return (char *)s;
        s++;
    }
    return NULL;
}

char *strtok_r(char *str, const char *delim, char **saveptr)
{
    char *s;
    char *end;

    if (str != NULL)
        *saveptr = str;
    s = *saveptr;
    if (s == NULL)
        return NULL;
    while (*s != '\0' && strchr(delim, *s) != NULL)
        s++;
    if (*s == '\0')
    {
        *saveptr = NULL;
        return NULL;
    }
    end = s;
    while (*end != '\0' && strchr(delim, *end) == NULL)
        end++;
    if (*end != '\0')
    {
        *end = '\0';
        *saveptr = end + 1;
    }
    else
    {
        *saveptr = NULL;
    }
    return s;
}

char *strtok(char *str, const char *delim)
{
    static char *save;

    return strtok_r(str, delim, &save);
}

char *strdup(const char *s)
{
    unsigned long n;
    char *p;

    if (s == NULL)
        return NULL;
    n = strlen(s) + 1;
    p = (char *)malloc(n);
    if (p != NULL)
        memcpy(p, s, n);
    return p;
}

char *strndup(const char *s, unsigned long n)
{
    unsigned long len;
    char *p;

    if (s == NULL)
        return NULL;
    len = strnlen(s, n);
    p = (char *)malloc(len + 1);
    if (p == NULL)
        return NULL;
    memcpy(p, s, len);
    p[len] = '\0';
    return p;
}

char *strerror(int errnum)
{
    switch (errnum)
    {
    case 0:
        return "Success";
    case EPERM:
        return "Operation not permitted";
    case ENOENT:
        return "No such file or directory";
    case ESRCH:
        return "No such process";
    case EINTR:
        return "Interrupted system call";
    case EIO:
        return "Input/output error";
    case ENOEXEC:
        return "Exec format error";
    case EBADF:
        return "Bad file descriptor";
    case ECHILD:
        return "No child processes";
    case EAGAIN:
        return "Resource temporarily unavailable";
    case ENOMEM:
        return "Cannot allocate memory";
    case EACCES:
        return "Permission denied";
    case EFAULT:
        return "Bad address";
    case EBUSY:
        return "Device or resource busy";
    case EEXIST:
        return "File exists";
    case ENODEV:
        return "No such device";
    case ENOTDIR:
        return "Not a directory";
    case EISDIR:
        return "Is a directory";
    case EINVAL:
        return "Invalid argument";
    case ENFILE:
        return "Too many open files in system";
    case EMFILE:
        return "Too many open files";
    case ENOTTY:
        return "Inappropriate ioctl for device";
    case EFBIG:
        return "File too large";
    case ENOSPC:
        return "No space left on device";
    case ESPIPE:
        return "Illegal seek";
    case EROFS:
        return "Read-only file system";
    case EPIPE:
        return "Broken pipe";
    case EDOM:
        return "Numerical argument out of domain";
    case ERANGE:
        return "Numerical result out of range";
    case ENAMETOOLONG:
        return "File name too long";
    case ENOSYS:
        return "Function not implemented";
    case ENOTEMPTY:
        return "Directory not empty";
    case ELOOP:
        return "Too many levels of symbolic links";
    case ENOTSOCK:
        return "Socket operation on non-socket";
    case EMSGSIZE:
        return "Message too long";
    case EPROTOTYPE:
        return "Protocol wrong type for socket";
    case ENOPROTOOPT:
        return "Protocol not available";
    case EPROTONOSUPPORT:
        return "Protocol not supported";
    case EOPNOTSUPP:
        return "Operation not supported";
    case EAFNOSUPPORT:
        return "Address family not supported by protocol";
    case EADDRINUSE:
        return "Address already in use";
    case ENETUNREACH:
        return "Network is unreachable";
    case ECONNRESET:
        return "Connection reset by peer";
    case ENOBUFS:
        return "No buffer space available";
    case ENOTCONN:
        return "Transport endpoint is not connected";
    case ETIMEDOUT:
        return "Connection timed out";
    case ECONNREFUSED:
        return "Connection refused";
    default:
        return "Unknown error";
    }
}

char *strerror_r(int errnum, char *buf, size_t buflen)
{
    const char *msg = strerror(errnum);

    if (buf == NULL || buflen == 0)
        return buf;
    strncpy(buf, msg, buflen - 1);
    buf[buflen - 1] = '\0';
    return buf;
}
