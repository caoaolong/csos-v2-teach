#include "term.h"
#include <stdio.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>

/* shell 行缓冲与外跑捕获缓冲放 bss（用户栈仅一页） */
char g_line[SHELL_MAX_LINE + 1];
unsigned long g_line_len;
char g_argbuf[SHELL_MAX_LINE + 1];
char *g_argv[SHELL_MAX_ARGS + 1];
uint8_t g_cap[256];

/* shell 杂项缓冲：cwd 显示 + 裸命令的 /bin/ 拼接 */
char g_cwd_buf[256];
char g_exec_path[256 + 6];

/* Shift 电平：左右 Shift 任一按住即置位，term 自跟踪 */
int g_shift;
/* Ctrl 电平：同上，用于 Ctrl+A/E/U 等行编辑组合键 */
int g_ctrl;

/* 行编辑状态：行内光标 + 输入起始格 + 历史 */
unsigned long g_cur; /* 行内光标 0..g_line_len */
uint32_t g_lsx;      /* 本行输入起始格（prompt 末尾） */
uint32_t g_lsy;
unsigned long g_vis_len; /* 当前已渲染的行字符数 */
char g_hist[HIST_N][SHELL_MAX_LINE + 1];
unsigned long g_hist_len[HIST_N];
int g_hist_count;
int g_hist_idx; /* -1=正在输的行，否则历史下标（0=最旧） */
char g_draft[SHELL_MAX_LINE + 1];
unsigned long g_draft_len;

/* TAB 补全缓冲 */
char g_comp_dir[256];
csos_dirent_t g_comp_ents[64];

int g_last_exit; /* 上条外部命令 exit 码，圆点颜色据此而定 */

int shell_prompt(void)
{
    /* 最左侧圆点：上条外部命令 exit 0 绿、非零红（内建命令不改） */
    if (term_puts(g_last_exit == 0 ? "\x1b[32mo\x1b[0m "
                                   : "\x1b[31mo\x1b[0m ") != 0)
        return -1;
    /* cwd 提示符：拿不到则退化成裸 > */
    if (getcwd(g_cwd_buf, sizeof(g_cwd_buf)) == 0)
    {
        if (term_puts(g_cwd_buf) != 0)
            return -1;
    }
    if (term_puts("> ") != 0)
        return -1;
    /* 输入起始锚点：其后所有行编辑重画都以此为基准 */
    g_lsx = g_cx;
    g_lsy = g_cy;
    g_cur = 0;
    g_vis_len = 0;
    return 0;
}

/* 锚点有效性：行首须在内容区内（resize/滚动后可能失效） */
static int shell_anchor_ok(void)
{
    if (g_cols == 0 || g_rows < 2)
        return 0;
    if (g_lsy + 1 >= g_rows || g_lsx >= g_cols)
        return 0;
    return 1;
}

/* 显示光标直达锚点后 n 格（纯变量移动，不发任何渲染） */
static void disp_goto(unsigned long n)
{
    unsigned long t;

    if (g_cols == 0)
        return;
    t = (unsigned long)g_lsx + n;
    g_cy = g_lsy + (uint32_t)(t / g_cols);
    g_cx = (uint32_t)(t % g_cols);
    if (g_cy + 1 >= g_rows && g_rows >= 2)
    {
        g_cy = g_rows - 2;
        g_cx = g_cols - 1;
    }
}

/* 无重画定位（左右键/Ctrl+A/E）：先藏旧处下划线，blink 循环会重显 */
static int shell_place(void)
{
    if (!shell_anchor_ok())
        return shell_redraw();
    if (cursor_hide() != 0)
        return -1;
    disp_goto(g_cur);
    return 0;
}

/* 从锚点起重画整行并落到 g_cur；行首到显示光标的不变量由调用方保证 */
int shell_redraw(void)
{
    unsigned long i;
    unsigned long old;

    /* 先擦旧处下划线：其后 disp_goto 会搬走显示光标，
     * 若靠重发首字符时的 term_putc 来藏，位置已错，残线越攒越长 */
    if (cursor_hide() != 0)
        return -1;
    if (!shell_anchor_ok())
    {
        /* 锚点已坏（极少）：另起一行重建 */
        if (term_putc('\n') != 0)
            return -1;
        g_lsx = g_cx;
        g_lsy = g_cy;
        g_vis_len = 0;
    }
    else
        disp_goto(0);
    old = g_vis_len;
    for (i = 0; i < g_line_len; i++)
    {
        if (term_putc(g_line[i]) != 0)
            return -1;
    }
    /* 新行变短：空格垫掉残留尾巴 */
    while (old > g_line_len)
    {
        if (term_putc(' ') != 0)
            return -1;
        old--;
    }
    disp_goto(g_cur);
    g_vis_len = g_line_len;
    return 0;
}

int shell_reanchor(void)
{
    if (!shell_anchor_ok())
    {
        if (term_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    g_cur = 0;
    return shell_redraw();
}

/* prompt 后原样重打当前行（补全列目录用，此时显示光标==锚点） */
static int shell_retype(void)
{
    unsigned long i;
    unsigned long save = g_cur;

    if (cursor_hide() != 0)
        return -1;
    for (i = 0; i < g_line_len; i++)
    {
        if (term_putc(g_line[i]) != 0)
            return -1;
    }
    g_cur = g_line_len;
    disp_goto(save);
    g_cur = save;
    g_vis_len = g_line_len;
    return 0;
}

/* 回车时收录历史：空行跳过，与最新一条重复不收 */
static void hist_push(void)
{
    int k;
    unsigned long i;

    if (g_line_len == 0)
        return;
    if (g_hist_count > 0)
    {
        int newest = g_hist_count - 1;

        if (g_hist_len[newest] == g_line_len &&
            strncmp(g_hist[newest], g_line, g_line_len) == 0)
            return;
    }
    if (g_hist_count < HIST_N)
        k = g_hist_count++;
    else
    {
        for (k = 0; k < HIST_N - 1; k++)
        {
            for (i = 0; i <= g_hist_len[k + 1]; i++)
                g_hist[k][i] = g_hist[k + 1][i];
            g_hist_len[k] = g_hist_len[k + 1];
        }
        k = HIST_N - 1;
    }
    for (i = 0; i < g_line_len; i++)
        g_hist[k][i] = g_line[i];
    g_hist[k][g_line_len] = '\0';
    g_hist_len[k] = g_line_len;
}

static int hist_load(int idx)
{
    unsigned long i;

    for (i = 0; i < g_hist_len[idx]; i++)
        g_line[i] = g_hist[idx][i];
    g_line_len = g_hist_len[idx];
    g_cur = g_line_len;
    return shell_redraw();
}

/* dir<0 上翻 dir>0 下翻；下翻越过最新恢复打草稿 */
int hist_nav(int dir)
{
    unsigned long i;

    if (g_hist_count == 0)
        return 0;
    if (dir < 0)
    {
        if (g_hist_idx == -1)
        {
            for (i = 0; i < g_line_len; i++)
                g_draft[i] = g_line[i];
            g_draft_len = g_line_len;
            g_hist_idx = g_hist_count - 1;
        }
        else if (g_hist_idx > 0)
            g_hist_idx--;
        else
            return 0;
        return hist_load(g_hist_idx);
    }
    if (g_hist_idx == -1)
        return 0;
    if (g_hist_idx == g_hist_count - 1)
    {
        for (i = 0; i < g_draft_len; i++)
            g_line[i] = g_draft[i];
        g_line_len = g_draft_len;
        g_cur = g_line_len;
        g_hist_idx = -1;
        return shell_redraw();
    }
    g_hist_idx++;
    return hist_load(g_hist_idx);
}

/* 在行内光标处插入串（+可选尾随字符），历史脱钩 */
static int shell_insert(const char *s, unsigned long slen, char trail)
{
    unsigned long need = slen + (trail ? 1 : 0);
    unsigned long i;

    if (slen == 0 && !trail)
        return 0;
    if (g_line_len + need > SHELL_MAX_LINE)
        return 0;
    for (i = g_line_len; i > g_cur; i--)
        g_line[i + need - 1] = g_line[i - 1];
    for (i = 0; i < slen; i++)
        g_line[g_cur + i] = s[i];
    if (trail)
        g_line[g_cur + slen] = trail;
    g_line_len += need;
    g_cur += need;
    g_hist_idx = -1;
    return shell_redraw();
}

/* TAB 补全：当前词按最后 '/' 切目录/前缀，getdents 匹配 */
int shell_complete(void)
{
    unsigned long tok = g_cur;
    unsigned long i;
    unsigned long sl = 0;
    int has_slash = 0;
    const char *dir;
    unsigned long pre_off;
    unsigned long pre_len;
    unsigned long dl;
    long n;
    long m;
    int nmatch = 0;
    unsigned long match0 = 0;
    unsigned long com_end = 0;

    while (tok > 0 && g_line[tok - 1] != ' ' && g_line[tok - 1] != '\t')
        tok--;
    for (i = tok; i < g_cur; i++)
    {
        if (g_line[i] == '/')
        {
            sl = i;
            has_slash = 1;
        }
    }
    if (has_slash)
    {
        dl = sl - tok + 1;
        if (dl >= sizeof(g_comp_dir))
            return 0;
        for (i = 0; i < dl; i++)
            g_comp_dir[i] = g_line[tok + i];
        g_comp_dir[dl] = '\0';
        dir = g_comp_dir;
        pre_off = sl + 1;
        pre_len = g_cur - pre_off;
    }
    else
    {
        dir = ".";
        pre_off = tok;
        pre_len = g_cur - tok;
    }
    n = getdents(dir, g_comp_ents, 64);
    if (n <= 0)
        return 0;
    for (m = 0; m < n; m++)
    {
        for (i = 0; i < pre_len; i++)
        {
            if (g_comp_ents[m].name[i] != g_line[pre_off + i])
                break;
        }
        if (i != pre_len)
            continue;
        if (g_comp_ents[m].name[pre_len] == '\0')
            continue; /* 已完整，跳过 */
        if (nmatch == 0)
        {
            match0 = (unsigned long)m;
            com_end = strlen(g_comp_ents[m].name);
        }
        else
        {
            unsigned long k = pre_len;

            while (k < com_end &&
                   g_comp_ents[match0].name[k] == g_comp_ents[m].name[k] &&
                   g_comp_ents[match0].name[k] != '\0')
                k++;
            com_end = k;
        }
        nmatch++;
    }
    if (nmatch == 0)
        return 0;
    if (com_end > pre_len)
    {
        /* 公共前缀推进；唯一匹配再缀 '/'（目录）或 ' '（文件） */
        char trail = 0;

        if (nmatch == 1)
            trail = g_comp_ents[match0].is_dir ? '/' : ' ';
        return shell_insert(g_comp_ents[match0].name + pre_len,
                            com_end - pre_len, trail);
    }
    /* 多个且无公共延长：列出候选后重打当前行 */
    if (term_putc('\n') != 0)
        return -1;
    for (m = 0; m < n; m++)
    {
        for (i = 0; i < pre_len; i++)
        {
            if (g_comp_ents[m].name[i] != g_line[pre_off + i])
                break;
        }
        if (i != pre_len || g_comp_ents[m].name[pre_len] == '\0')
            continue;
        if (term_puts(g_comp_ents[m].name) != 0)
            return -1;
        if (g_comp_ents[m].is_dir && term_putc('/') != 0)
            return -1;
        if (term_puts("  ") != 0)
            return -1;
    }
    if (term_putc('\n') != 0)
        return -1;
    if (shell_prompt() != 0)
        return -1;
    return shell_retype();
}

static int shell_put_int(long v)
{
    char buf[24];
    char rev[24];
    int n = 0;
    int neg = 0;
    int i;

    if (v < 0)
    {
        neg = 1;
        v = -v;
    }
    if (v == 0)
        rev[n++] = '0';
    while (v > 0 && n < 24)
    {
        rev[n++] = (char)('0' + v % 10);
        v /= 10;
    }
    if (neg && n < 24)
        rev[n++] = '-';
    for (i = 0; i < n; i++)
        buf[i] = rev[n - 1 - i];
    buf[n] = '\0';
    return term_puts(buf);
}

/* 行切分为 argv（只按空格/制表，无引号）；返回 argc */
static int shell_parse()
{
    int argc = 0;
    unsigned long i = 0;

    while (i < g_line_len)
    {
        while (i < g_line_len &&
               (g_line[i] == ' ' || g_line[i] == '\t'))
            i++;
        if (i >= g_line_len)
            break;
        if (argc >= SHELL_MAX_ARGS)
            break;
        g_argv[argc++] = g_argbuf + i;
        while (i < g_line_len &&
               g_line[i] != ' ' && g_line[i] != '\t')
        {
            g_argbuf[i] = g_line[i];
            i++;
        }
        g_argbuf[i] = '\0';
        i++;
    }
    g_argv[argc] = (char *)0;
    return argc;
}

/* 外跑程序：stdout/stderr 进管道回显，EOF 后报 exit 码 */
static int shell_run_external(int argc)
{
    int fds[2];
    long pid;
    long n;
    unsigned long k;
    int st = 0;
    const char *path = g_argv[0];

    (void)argc;
    if (path[0] != '/')
    {
        /* 裸命令名默认去 /bin 找（cd/pwd 之外的小工具都在那） */
        unsigned long i = 0;

        g_exec_path[0] = '/';
        g_exec_path[1] = 'b';
        g_exec_path[2] = 'i';
        g_exec_path[3] = 'n';
        g_exec_path[4] = '/';
        while (path[i] != '\0' && i + 5 < sizeof(g_exec_path) - 1)
        {
            g_exec_path[5 + i] = path[i];
            i++;
        }
        g_exec_path[5 + i] = '\0';
        if (path[i] != '\0')
        {
            if (term_puts("command too long\n") != 0)
                return -1;
            return shell_prompt();
        }
        path = g_exec_path;
    }
    if (pipe(fds) != 0)
    {
        if (term_puts("pipe failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    pid = fork();
    if (pid < 0)
    {
        close(fds[0]);
        close(fds[1]);
        if (term_puts("fork failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (pid == 0)
    {
        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        if (fds[1] != STDOUT_FILENO && fds[1] != STDERR_FILENO)
            close(fds[1]);
        execve(path, g_argv, (char *const *)0);
        write(STDOUT_FILENO, "exec failed\n", 13);
        exit(1);
    }
    close(fds[1]);
    for (;;)
    {
        n = read(fds[0], g_cap, sizeof(g_cap));
        if (n == 0)
            break; /* 写端全关 */
        if (n < 0)
            break; /* pipe 无读端之外的错误直接收尾 */
        for (k = 0; k < (unsigned long)n; k++)
        {
            if (term_putc((char)g_cap[k]) != 0)
            {
                close(fds[0]);
                wait(&st);
                return -1;
            }
        }
    }
    close(fds[0]);
    wait(&st);
    g_last_exit = st;
    if (term_putc('\n') != 0)
        return -1;
    return shell_prompt();
}

/* 执行一行：内建优先，否则外跑；返回 0 正常，-1 需重连 */
static int shell_run_line(void)
{
    int argc;

    if (term_putc('\n') != 0)
        return -1;
    if (g_line_len == 0)
        return shell_prompt();
    g_line[g_line_len] = '\0';
    hist_push();
    g_hist_idx = -1;
    {
        unsigned long i;

        for (i = 0; i <= g_line_len; i++)
            g_argbuf[i] = g_line[i];
    }
    argc = shell_parse();
    g_line_len = 0;
    if (argc <= 0)
        return shell_prompt();
    if (strcmp(g_argv[0], "help") == 0)
    {
        if (term_puts("builtins: help echo clear pid cd pwd exit\nrun: ls cat (/bin/…), abs path\nkeys: up/down hist, left/right, ctrl+a/e/u, tab complete\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "echo") == 0)
    {
        int i;

        for (i = 1; i < argc; i++)
        {
            if (i > 1 && term_putc(' ') != 0)
                return -1;
            if (term_puts(g_argv[i]) != 0)
                return -1;
        }
        if (term_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "clear") == 0)
    {
        term_reset();
        if (full_redraw() != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "pid") == 0)
    {
        if (shell_put_int(getpid()) != 0)
            return -1;
        if (term_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "pwd") == 0)
    {
        if (getcwd(g_cwd_buf, sizeof(g_cwd_buf)) != 0)
        {
            if (term_puts("pwd failed\n") != 0)
                return -1;
            return shell_prompt();
        }
        if (term_puts(g_cwd_buf) != 0)
            return -1;
        if (term_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    /* cd 只能是内建：fork 出的子进程改不了 shell 的目录 */
    if (strcmp(g_argv[0], "cd") == 0)
    {
        const char *dst = argc > 1 ? g_argv[1] : "/";

        if (chdir(dst) != 0)
        {
            if (errno == ENOENT)
            {
                if (term_puts("cd: no such dir\n") != 0)
                    return -1;
            }
            else if (errno == ENOTDIR)
            {
                if (term_puts("cd: not a dir\n") != 0)
                    return -1;
            }
            else
            {
                if (term_puts("cd failed\n") != 0)
                    return -1;
            }
            return shell_prompt();
        }
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "exit") == 0)
    {
        comp_send(g_cmdfd, COMP_MSG_DESTROY, NULL, 0);
        exit(0);
    }
    return shell_run_external(argc);
}

/* 键入一字：回显 + 行缓冲，回车执行；返回 0 正常，-1 需重连 */
int shell_on_key(char ch)
{
    unsigned long i;

    if (ch == '\n')
        return shell_run_line();
    if (ch == '\b')
    {
        if (g_cur == 0)
            return 0;
        for (i = g_cur; i < g_line_len; i++)
            g_line[i - 1] = g_line[i];
        g_line_len--;
        g_cur--;
        g_hist_idx = -1;
        return shell_redraw();
    }
    if (ch == 0x01) /* Ctrl+A 行首 */
    {
        g_cur = 0;
        return shell_place();
    }
    if (ch == 0x05) /* Ctrl+E 行尾 */
    {
        g_cur = g_line_len;
        return shell_place();
    }
    if (ch == 0x15) /* Ctrl+U 整行清 */
    {
        g_line_len = 0;
        g_cur = 0;
        g_hist_idx = -1;
        return shell_redraw();
    }
    if (ch == 0 || ch < 32)
        return 0; /* Ctrl+C/D 等暂留空（kill/signal 后续做） */
    if (g_line_len >= SHELL_MAX_LINE)
        return 0; /* 行满丢弃 */
    for (i = g_line_len; i > g_cur; i--)
        g_line[i] = g_line[i - 1];
    g_line[g_cur] = ch;
    g_line_len++;
    g_cur++;
    g_hist_idx = -1;
    return shell_redraw();
}

/* 输入事件分发（按键/修饰/历史/补全/字符）：返回 0 正常，-1 需重连 */
int shell_on_evts(const input_event_t *evs, long nev)
{
    long i;

    for (i = 0; i < nev; i++)
    {
        if (evs[i].type == INPUT_EV_KEY)
        {
            uint32_t code = evs[i].code;

            if (code == INPUT_BTN_LEFT ||
                code == INPUT_BTN_RIGHT ||
                code == INPUT_BTN_MIDDLE)
            {
                uint32_t bit = code == INPUT_BTN_LEFT    ? 1u
                               : code == INPUT_BTN_RIGHT ? 2u
                                                         : 4u;

                if (evs[i].value)
                    g_mbuttons |= bit;
                else
                    g_mbuttons &= ~bit;
                continue;
            }
            if (code == INPUT_KEY_LEFTSHIFT ||
                code == INPUT_KEY_RIGHTSHIFT)
            {
                g_shift = evs[i].value ? 1 : 0;
                continue;
            }
            if (code == INPUT_KEY_LEFTCTRL)
            {
                g_ctrl = evs[i].value ? 1 : 0;
                continue;
            }
            if (evs[i].value != INPUT_KEY_PRESS)
                continue;
            if (code == INPUT_KEY_UP)
            {
                if (hist_nav(-1) != 0)
                    return -1;
                continue;
            }
            if (code == INPUT_KEY_DOWN)
            {
                if (hist_nav(1) != 0)
                    return -1;
                continue;
            }
            if (code == INPUT_KEY_LEFT)
            {
                if (g_cur > 0)
                {
                    g_cur--;
                    if (shell_place() != 0)
                        return -1;
                }
                continue;
            }
            if (code == INPUT_KEY_RIGHT)
            {
                if (g_cur < g_line_len)
                {
                    g_cur++;
                    if (shell_place() != 0)
                        return -1;
                }
                continue;
            }
            if (code == INPUT_KEY_TAB)
            {
                if (shell_complete() != 0)
                    return -1;
                continue;
            }
            {
                char ch = input_key_to_ascii_shift((uint16_t)code,
                                                   g_shift);

                if (g_ctrl)
                {
                    /* Ctrl+字母 → 1..26，其余忽略 */
                    if (ch >= 'a' && ch <= 'z')
                        ch = (char)(ch - 'a' + 1);
                    else if (ch >= 'A' && ch <= 'Z')
                        ch = (char)(ch - 'A' + 1);
                    else
                        continue;
                }
                if (shell_on_key(ch) != 0)
                    return -1;
            }
        }
        else if (evs[i].type == INPUT_EV_REL ||
                 evs[i].type == INPUT_EV_SYN)
        {
            continue; /* 光标位置由 CURSOR 消息同步，相对位移忽略 */
        }
    }
    return 0;
}
