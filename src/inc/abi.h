#ifndef CSOS_ABI_H
#define CSOS_ABI_H

/*
 * 内核↔用户态 ABI 契约：两边都可以 include 本文件。
 * 约束：只放整数常量（系统调用号、fd 编号、错误码等），
 * 不放函数声明、结构体定义和任何一方的私有内容。
 * 改值即改契约，需内核与 libc 同步。
 */

/* 系统调用号：rdi/rsi/rdx 传参，rax 传调用号兼收返回值 */
/* 自陷向量：用户态执行 int $0x80，内核以 DPL3 中断门接住
 * （硬件经 TSS rsp0 原子切栈，入口见 kernel/interrupt.S） */
#define SYSCALL_TRAP_VECTOR 0x80
#define SYS_WRITE 1    /* rdi=fd, rsi=buf, rdx=len -> 写入字节数/-1 */
#define SYS_EXIT 2     /* rdi=code -> 不返回 */
#define SYS_SLEEP 3    /* rdi=ms -> 0 */
#define SYS_READ 4     /* rdi=fd, rsi=buf, rdx=len -> 读到字节数(阻塞)/-1 */
#define SYS_OPEN 5     /* rdi=path, rsi=flags(O_*), rdx=mode(保留) -> fd/-1 */
#define SYS_CLOSE 6    /* rdi=fd -> 0/-1 */
#define SYS_DUP2 7     /* rdi=oldfd, rsi=newfd -> newfd/-1 */
#define SYS_LSEEK 8    /* rdi=fd, rsi=offset, rdx=whence(SEEK_*) -> 新位置/-1 */
#define SYS_EXECVE 9   /* rdi=path, rsi=argv, rdx=envp -> 成功不返回/失败-1 */
#define SYS_FORK 10    /* -> 子 pid/子 0/失败-1 */
#define SYS_WAIT 11    /* rdi=status(out,可0),rsi=0(保留) -> pid/-ECHILD */
#define SYS_GETPID 12  /* -> 当前任务 pid */
#define SYS_GETPPID 13 /* -> 父任务 pid，无父则 -1 */
#define SYS_BRK 14     /* rdi=new_brk(0=查询) -> 调整后 brk/失败-1 */
#define SYS_PIPE 15    /* rdi=int[2] out -> 0(填入读/写fd)/-1 */
#define SYS_MKFIFO 16  /* rdi=path -> 0/-errno */
#define SYS_FBMAP 17   /* -> 显存用户态基址/-1（幂等） */
#define SYS_FBCTL 18   /* rdi=op(0=交还console,1=接管,2=等回扫,3=提交上屏) -> 0/-EINVAL */
#define SYS_CHDIR 19    /* rdi=path -> 0/-errno */
#define SYS_GETCWD 20   /* rdi=buf, rsi=size -> 0/-errno */
#define SYS_GETDENTS 21 /* rdi=path, rsi=buf(out, csos_dirent_t[n]), rdx=cap(个数) -> 条数/-errno */
#define SYS_PARTS 22    /* rdi=buf(out, csos_part_t[n]), rsi=cap(个数) -> 分区数/-errno */
#define SYS_MODESET 23  /* rdi=w, rsi=h -> 0/-errno（运行时切换分辨率） */

/* fbctl 操作码 */
#define FB_RELEASE 0 /* 屏幕交还 console（按文字模型重画） */
#define FB_ACQUIRE 1 /* compositor 接管屏幕（console 只走串口） */
#define FB_WAIT_VBLANK 2 /* 等待进入垂直回扫（消撕裂）；无回扫信号的设备为空操作 */
#define FB_FLUSH 3       /* 把帧缓冲推给显示设备；MMIO 直写设备为空操作 */

/* 标准文件描述符编号 */
#define STDIN_FILENO 0  /* 键盘输入 */
#define STDOUT_FILENO 1 /* 屏幕输出 */
#define STDERR_FILENO 2 /* 屏幕输出（暂与 stdout 同设备） */

/* open flags：与 VFS_O_* 同值，内核直接透传 vfs_open */
#define O_RDONLY 0x00
#define O_WRONLY 0x01
#define O_RDWR 0x02
#define O_CREAT 0x40
#define O_TRUNC 0x200
#define O_APPEND 0x400
#define O_NONBLOCK 0x800
#define O_DIRECTORY 0x1000

/* lseek whence：与 VFS_SEEK_* 同值 */
#define SEEK_SET 0
#define SEEK_CUR 1
#define SEEK_END 2

/* 错误号（取值与 Linux 兼容）：syscall 以负值回传，libc 填 errno 后回 -1 */
#define EINTR 4   /* 被信号打断（暂无信号机制，预留） */
#define ENOENT 2  /* 无此文件或目录 */
#define EINVAL 22 /* 非法参数 */
#define ENOMEM 12 /* 内存不足 */
#define EEXIST 17 /* 已存在（mkfifo 撞名） */
#define ECHILD 10 /* 无子进程可等 */
#define EAGAIN 11 /* 非阻塞 IO 暂无数据（O_NONBLOCK 轮询用） */
#define ENOTDIR 20 /* 不是目录（chdir/getdents 目标非法） */
#define EISDIR 21 /* 是目录（cat 等按文件读目录时） */
#define ERANGE 34 /* 结果超出缓冲（getcwd 缓冲太小） */
#define EIO 5     /* IO 错误（modeset 验证失败等硬件拒绝） */
#define ENODEV 19 /* 无此设备（modeset 时非目标显示后端） */

#endif /* CSOS_ABI_H */
