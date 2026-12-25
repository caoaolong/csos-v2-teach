#include <termios.h>
#include <errno.h>
#include <string.h>

speed_t cfgetispeed(const struct termios *t)
{
    return t != NULL ? t->c_ispeed : 0;
}

speed_t cfgetospeed(const struct termios *t)
{
    return t != NULL ? t->c_ospeed : 0;
}

int cfsetispeed(struct termios *t, speed_t speed)
{
    if (t == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    t->c_ispeed = speed;
    return 0;
}

int cfsetospeed(struct termios *t, speed_t speed)
{
    if (t == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    t->c_ospeed = speed;
    return 0;
}

void cfmakeraw(struct termios *t)
{
    if (t == NULL)
        return;
    t->c_iflag &= ~(IGNBRK | BRKINT | PARMRK | ISTRIP | INLCR | IGNCR |
                    ICRNL | IXON);
    t->c_oflag &= ~OPOST;
    t->c_lflag &= ~(ECHO | ECHONL | ICANON | ISIG | IEXTEN);
    t->c_cflag &= ~(CSIZE | PARENB);
    t->c_cflag |= CS8;
    t->c_cc[VMIN] = 1;
    t->c_cc[VTIME] = 0;
}

int tcgetattr(int fd, struct termios *t)
{
    (void)fd;
    if (t == NULL)
    {
        errno = EINVAL;
        return -1;
    }
    memset(t, 0, sizeof(*t));
    t->c_ispeed = B9600;
    t->c_ospeed = B9600;
    errno = ENOTTY;
    return -1;
}

int tcsetattr(int fd, int action, const struct termios *t)
{
    (void)fd;
    (void)action;
    (void)t;
    errno = ENOTTY;
    return -1;
}

int tcsendbreak(int fd, int duration)
{
    (void)fd;
    (void)duration;
    errno = ENOTTY;
    return -1;
}

int tcdrain(int fd)
{
    (void)fd;
    errno = ENOTTY;
    return -1;
}

int tcflush(int fd, int queue_selector)
{
    (void)fd;
    (void)queue_selector;
    errno = ENOTTY;
    return -1;
}

int tcflow(int fd, int action)
{
    (void)fd;
    (void)action;
    errno = ENOTTY;
    return -1;
}

pid_t tcgetpgrp(int fd)
{
    (void)fd;
    errno = ENOTTY;
    return (pid_t)-1;
}

int tcsetpgrp(int fd, pid_t pgrp)
{
    (void)fd;
    (void)pgrp;
    errno = ENOTTY;
    return -1;
}
