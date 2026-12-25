#include <sys/select.h>
#include <sys/time.h>
#include <poll.h>
#include <errno.h>
#include <string.h>
#include <limits.h>

int select(int nfds, fd_set *readfds, fd_set *writefds, fd_set *exceptfds,
           struct timeval *timeout)
{
    struct pollfd pfds[FD_SETSIZE];
    int map[FD_SETSIZE];
    int count = 0;
    int fd;
    int i;
    int ready;
    int timeout_ms = -1;

    if (nfds < 0 || nfds > FD_SETSIZE)
    {
        errno = EINVAL;
        return -1;
    }
    if (timeout != NULL)
    {
        if (timeout->tv_sec < 0 || timeout->tv_usec < 0)
        {
            errno = EINVAL;
            return -1;
        }
        if (timeout->tv_sec > (time_t)(INT_MAX / 1000))
            timeout_ms = INT_MAX;
        else
            timeout_ms = (int)(timeout->tv_sec * 1000 +
                               (timeout->tv_usec + 999) / 1000);
    }
    for (fd = 0; fd < nfds; fd++)
    {
        short ev = 0;

        if (readfds != NULL && FD_ISSET(fd, readfds))
            ev |= POLLIN;
        if (writefds != NULL && FD_ISSET(fd, writefds))
            ev |= POLLOUT;
        if (exceptfds != NULL && FD_ISSET(fd, exceptfds))
            ev |= POLLPRI;
        if (ev == 0)
            continue;
        if (count >= FD_SETSIZE)
            break;
        pfds[count].fd = fd;
        pfds[count].events = ev;
        pfds[count].revents = 0;
        map[count] = fd;
        count++;
    }
    ready = poll(pfds, (unsigned long)count, timeout_ms);
    if (ready < 0)
        return -1;
    if (readfds != NULL)
        FD_ZERO(readfds);
    if (writefds != NULL)
        FD_ZERO(writefds);
    if (exceptfds != NULL)
        FD_ZERO(exceptfds);
    for (i = 0; i < count; i++)
    {
        short re = pfds[i].revents;

        if (re == 0)
            continue;
        fd = map[i];
        if (readfds != NULL && pfds[i].events & POLLIN &&
            (re & (POLLIN | POLLHUP | POLLERR)))
            FD_SET(fd, readfds);
        if (writefds != NULL && pfds[i].events & POLLOUT &&
            (re & (POLLOUT | POLLERR)))
            FD_SET(fd, writefds);
        if (exceptfds != NULL && pfds[i].events & POLLPRI &&
            (re & (POLLPRI | POLLERR)))
            FD_SET(fd, exceptfds);
    }
    return ready;
}
