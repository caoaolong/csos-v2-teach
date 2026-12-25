#ifndef CSOS_SCHED_H
#define CSOS_SCHED_H

#include <kernel/idt.h>
#include <stdint.h>
#include <kernel/fd.h>
#include <kernel/fpu.h>
#include <abi.h>

#define SCHED_YIELD_VECTOR 34

#define USER_KSTACK_PAGES 2
#define USER_KSTACK_SIZE (USER_KSTACK_PAGES * 4096ULL)

typedef enum task_state
{
    TASK_READY = 0,
    TASK_SLEEPING,
    TASK_BLOCKED,
    TASK_STOPPED,
    TASK_ZOMBIE,
} task_state_t;

struct signal_state;

typedef struct task
{
    uint64_t rsp;            /* 指向栈上 exception_frame_t */
    struct task *next;       /* per-CPU 就绪队列（仅 READY 且未运行） */
    struct task *sleep_next; /* 睡眠链表 */
    struct task *all_next;   /* 全局任务链表（exit 找孤儿、wait 找僵尸） */
    void (*entry)(void);     /* 入口（仅新建时使用） */
    const char *name;
    void *stack_page; /* 内核任务的内核栈；用户任务转用 kstack_page 后闲置 */
    int pid;          /* 0=idle，1=init 起 */
    struct task *parent;
    int pgid;
    int sid;         /* fork 父任务；init/内核任务为 NULL */
    uint64_t *pgdir; /* 用户地址空间顶级表；内核任务为 NULL（用 master） */
    /* ---- 需求分页的映像资源（定义与管理函数见 kernel/user.h） ---- */
    struct img_seg *img_segs;         /* ELF LOAD 段表（执行期间常驻）；NULL=未装需求分页映像 */
    uint32_t img_seg_count;           /* 段表项数 */
    char *img_path;                   /* 映像路径（kmalloc 副本）；缺页时据此懒打开句柄 */
    struct vfs_file *img_file;        /* 打开的映像句柄；fork 时不传子（子为 NULL，待自开） */
    uint64_t heap_base;               /* 用户堆下界（映像+固定栈页之上，按页对齐，只增不减直到 exec） */
    uint64_t heap_brk;                /* 用户堆当前顶；已映射 == [heap_base, ALIGN_UP(heap_brk)) */
    struct mmap_region *mmap_regions; /* mmap 区域链表（按 start 排序） */
    void *kstack_page;                /* 用户任务的内核栈页（含 trap 帧） */
    uint64_t kstack_top;
    int exit_code;       /* ZOMBIE 时有效 */
    int wait_child;      /* wait 中阻塞，子退出时被唤醒 */
    int stop_signal;     /* TASK_STOPPED 时的停止信号 */
    int stop_reported;   /* 停止事件是否已被父进程 wait 消费 */
    int continued_event; /* SIGCONT 恢复后待消费的 WCONTINUED 事件 */
    uint64_t alarm_at_ms;
    task_state_t state;
    uint64_t wake_jiffies; /* state==SLEEPING 时的唤醒时刻 */
    uint8_t on_ready;      /* 是否挂在 per-CPU 就绪队列上 */
    uint8_t on_cpu;        /* 是否正被某核执行（未 schedule 离开） */
    uint8_t is_idle;       /* per-CPU idle，不进就绪队列 */
    uint8_t pinned;        /* 绑定 CPU：不允许被其他核窃取（用户任务用） */
    uint8_t cpu;           /* 所属就绪队列的 apic_id（最后运行核） */
    struct signal_state *sig;
    fd_entry_t *fds[FD_MAX]; /* 本任务 fd 表（NULL=空闲；共享描述引用计数） */
    /* FPU/SSE 现场：上下文切换时 fxsave/fxrstor；必须 16 字节对齐 */
    uint8_t fpu[FPU_STATE_SIZE] __attribute__((aligned(16)));

    /* ---- ?????fork ???exec ??? ---- */
    uint32_t uid;
    uint32_t euid;
    uint32_t suid;
    uint32_t gid;
    uint32_t egid;
    uint32_t sgid;
    uint32_t ngroups;
    uint32_t groups[NGROUPS_MAX];
    uint32_t umask;
    /* ??? chroot ????????????????? */
    char root[VFS_PATH_MAX];
    char cwd[VFS_PATH_MAX];
} task_t;

_Static_assert(__builtin_offsetof(task_t, fpu) % 16 == 0,
               "task fpu state must stay 16-byte aligned for fxsave");

task_t *sched_current();
#define current (sched_current())

extern task_t *g_init_task;

void sched_cpu_init();

extern task_t *current;

void init_sched();

void sched_cpu_init();

task_t *task_create(void (*entry)(void), const char *name);

task_t *task_create_pinned(void (*entry)(void), const char *name);

void sched_wake_sleepers();

void sched_sleep_jiffies(uint64_t jf);

/* 只把当前任务置为 SLEEPING 并加入睡眠链，不调用 yield();
 * 需要调用方在合适时机自行 yield（poll 等待路径使用）。 */
void sched_sleep_prepare(uint64_t jf);

void sched_block();

void sched_unblock(task_t *t);

/* 事件唤醒：兼容睡链驻留（wait 限期驻留）与 BLOCKED 两种等待形态 */
void sched_wake_task(task_t *t);

int sched_signal_send(int pid, int sig);
int sched_signal_send_info(int pid, int sig, int sender_pid, int code,
                           int status);
int sched_signal_send_pgrp(int pgrp, int sig, int sender_pid, int code);
int sched_pgrp_exists(int pgrp);
int sched_setpgid(int pid, int pgid);
int sched_getpgid(int pid);
int sched_getpgrp(void);
int sched_setsid(void);
int sched_getsid(int pid);
void sched_alarm_tick(void);

task_t *task_alloc_fork(exception_frame_t *frame);

/* fork 中途失败回滚（未入队）：释放 kstack + task */
void task_abort_fork(task_t *t);

/* 入队（首次调度） */
void task_enqueue(task_t *t);

/* 任务的可读名：优先 exec 装载的映像基名（fork 子任务只继承父名，
 * 直接用 name 会把所有子进程都显示成 'init'），无映像时退回 name */
const char *sched_task_image_name(task_t *t);

/* 当前任务退出为僵尸，唤醒等待的父任务，不返回 */
void task_exit_current(int code) __attribute__((noreturn));

void task_exit_current_signal(int sig) __attribute__((noreturn));

/* 回收一个已退出子任务：>0=pid；0=有子但无僵尸（调用方 yield 重试）；-1=无子 */
void sched_stop_current(int sig);
int sched_wait_reap(int target_pid, int options, int *pid_out, int *code_out);

/* 标记 init 任务（pid 固定 1，孤儿的 reparent 目标） */
void sched_set_init_task(task_t *t);

uint64_t schedule_from_irq(exception_frame_t *frame);

/* 切到 next 栈之后调用：释放 prev（on_cpu=0 / 就绪入队） */
void schedule_tail(void);

void yield();

void handler_yield(exception_frame_t *frame);

#endif
