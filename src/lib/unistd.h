#ifndef CSOS_LIBC_UNISTD_H
#define CSOS_LIBC_UNISTD_H

#include <abi.h>
#include <stat.h>
#include <icmp.h>
#include <netcfg.h>

long write(int fd, const void *buf, unsigned long len);
long read(int fd, void *buf, unsigned long len);
void sleep(unsigned long ms);
void exit(int code);

/* 文件描述符：成功返回 fd/新位置，失败返回 -1 */
long open(const char *path, int flags);
long close(int fd);
long dup2(int oldfd, int newfd);
long lseek(int fd, long offset, int whence);

/* 装载并替换当前程序：成功不返回，失败返回 -1；argv/envp 可为 0 */
long execve(const char *path, char *const argv[], char *const envp[]);

/* 复制当前任务：父返回子 pid，子返回 0，失败返回 -1 */
long fork(void);

/* 阻塞回收已退出子进程：成功返回子 pid，status 回填 exit 码，可传 0 */
/* 无子返回 -1（errno=ECHILD） */
long wait(int *status);
long wait_nohang(int *status);

/* 取当前任务 pid；失败返回 -1 */
long getpid(void);

/* 取父任务 pid；无父返回 -1 */
long getppid(void);

/* 堆顶管理：brk 设堆顶为 addr，sbrk 增量调整并返回旧堆顶 */
long brk(void *addr);
void *sbrk(long incr);

/* 匿名管道：fds[0]=读端，fds[1]=写端；成功 0，失败 -1 */
long pipe(int fds[2]);

/* 已连接的 Unix 域 socket 对（AF_UNIX + SOCK_SEQPACKET）；成功 0，失败 -1 */
long socketpair(int domain, int type, int protocol, int sv[2]);

/* AF_UNIX SOCK_SEQPACKET 命名服务：socket/bind/listen/accept/connect */
int socket(int domain, int type, int protocol);
int bind(int fd, const char *name);
int listen(int fd, int backlog);
int accept(int fd);
int connect(int fd, const char *name);

void *fbmap(void);

/* 屏幕归属仲裁：FB_ACQUIRE=compositor 接管，FB_RELEASE=交还 console */
/* 成功 0，失败 -1 */
long fbctl(int op);

/* 命名管道：在 /pipe 下建节点（如 "/pipe/log"）；mode 保留暂不用 */
/* 成功 0，失败 -1 并填 errno（EEXIST=撞名，ENOENT=路径非法） */
long mkfifo(const char *path, int mode);

/* 工作目录：chdir 切换，getcwd 拷出（成功 0，失败 -1 并填 errno） */
long chdir(const char *path);
long getcwd(char *buf, unsigned long size);

/* 列目录：buf 为调用方提供的 csos_dirent_t[cap]，返回条数，失败 -1 并填 errno */
long getdents(const char *path, void *buf, unsigned long cap);

/* 文件增删改：unlink/rmdir/mkdir/rename/stat，失败 -1 并填 errno */
/* rename 只支持同一挂载点内改名/移动（跨盘回 -1, errno=ENOTSUP） */
long unlink(const char *path);
long mkdir(const char *path, int mode);
long rmdir(const char *path);
long rename(const char *from, const char *to);
long stat(const char *path, csos_stat_t *out);

long listparts(void *buf, unsigned long cap);

long arp_resolve(unsigned long ip_be, unsigned char mac_out[6]);
long arp_table(void *buf, unsigned long cap);

/* 发一次 ICMP echo：成功 0 并填 out，失败 -1 并填 errno（ETIMEDOUT/ENOENT） */
long ping(unsigned long ip_be, csos_pingres_t *out, unsigned long timeout_ms);

/* 读取/设置内核运行时网络配置：成功 0，失败 -1 并填 errno */
long netcfg_get(csos_netcfg_t *out);
long netcfg_set(const csos_netcfg_t *in);

long modeset(unsigned long w, unsigned long h);

#endif
