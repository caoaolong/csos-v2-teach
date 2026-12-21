#ifndef CSOS_SYS_IOCTL_H
#define CSOS_SYS_IOCTL_H

#ifdef __cplusplus
extern "C" {
#endif

struct winsize
{
    unsigned short ws_row;
    unsigned short ws_col;
    unsigned short ws_xpixel;
    unsigned short ws_ypixel;
};

/* 终端窗口大小查询（CSOS 无 tty ioctl，调用恒返回 -1/ENOTTY） */
#define TIOCGWINSZ 0x5413

int ioctl(int fd, unsigned long request, ...);

#ifdef __cplusplus
}
#endif

#endif