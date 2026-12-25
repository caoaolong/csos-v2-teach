#include <sys/uio.h>
#include <errno.h>
#include <unistd.h>
#include <limits.h>
#include <stdint.h>

ssize_t readv(int fd, const struct iovec *iov, int iovcnt)
{
    ssize_t total = 0;
    int i;

    if (iov == NULL || iovcnt < 0 || iovcnt > IOV_MAX)
    {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < iovcnt; i++)
    {
        ssize_t n;

        if (iov[i].iov_len == 0)
            continue;
        n = read(fd, iov[i].iov_base, iov[i].iov_len);
        if (n < 0)
        {
            if (total > 0)
                break;
            return -1;
        }
        total += n;
        if ((size_t)n < iov[i].iov_len)
            break;
    }
    return total;
}

ssize_t writev(int fd, const struct iovec *iov, int iovcnt)
{
    ssize_t total = 0;
    int i;

    if (iov == NULL || iovcnt < 0 || iovcnt > IOV_MAX)
    {
        errno = EINVAL;
        return -1;
    }
    for (i = 0; i < iovcnt; i++)
    {
        ssize_t n;

        if (iov[i].iov_len == 0)
            continue;
        n = write(fd, iov[i].iov_base, iov[i].iov_len);
        if (n < 0)
        {
            if (total > 0)
                break;
            return -1;
        }
        total += n;
        if ((size_t)n < iov[i].iov_len)
            break;
    }
    return total;
}
