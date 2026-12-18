#include "terminal.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <dirent.h>

char g_line[SHELL_MAX_LINE + 1];
unsigned long g_line_len;
char g_argbuf[SHELL_MAX_LINE + 1];
char *g_argv[SHELL_MAX_ARGS + 1];
uint8_t g_cap[1024];

char g_cwd_buf[256];
char g_exec_path[512];

bool g_shift;
bool g_ctrl;

unsigned long g_cur;
uint32_t g_lsx;
uint32_t g_lsy;
unsigned long g_vis_len;
char g_hist[HIST_N][SHELL_MAX_LINE + 1];
unsigned long g_hist_len[HIST_N];
int g_hist_count;
int g_hist_idx;
char g_draft[SHELL_MAX_LINE + 1];
unsigned long g_draft_len;

char g_comp_dir[256];
csos_dirent_t g_comp_ents[64];

int g_last_exit;

int shell_prompt(void)
{
    if (terminal_puts(g_last_exit == 0 ? "\x1b[32mo\x1b[0m "
                                   : "\x1b[31mo\x1b[0m ") != 0)
        return -1;
    if (getcwd(g_cwd_buf, sizeof(g_cwd_buf)) != NULL)
    {
        if (terminal_puts(g_cwd_buf) != 0)
            return -1;
    }
    if (terminal_puts("> ") != 0)
        return -1;
    g_lsx = g_cx;
    g_lsy = g_cy;
    g_cur = 0;
    g_vis_len = 0;
    return 0;
}

static int shell_anchor_ok(void)
{
    if (g_cols == 0 || g_rows < 2)
        return 0;
    if (g_lsy + 1 >= g_rows || g_lsx >= g_cols)
        return 0;
    return 1;
}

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

static int shell_place(void)
{
    if (!shell_anchor_ok())
        return shell_redraw();
    if (cursor_hide() != 0)
        return -1;
    disp_goto(g_cur);
    return 0;
}

int shell_redraw(void)
{
    unsigned long i;
    unsigned long old;

    if (cursor_hide() != 0)
        return -1;
    if (!shell_anchor_ok())
    {
        if (terminal_putc('\n') != 0)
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
        if (terminal_putc(g_line[i]) != 0)
            return -1;
    }
    while (old > g_line_len)
    {
        if (terminal_putc(' ') != 0)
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
        if (terminal_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    g_cur = 0;
    return shell_redraw();
}

static int shell_retype(void)
{
    unsigned long i;
    unsigned long save = g_cur;

    if (cursor_hide() != 0)
        return -1;
    for (i = 0; i < g_line_len; i++)
    {
        if (terminal_putc(g_line[i]) != 0)
            return -1;
    }
    g_cur = g_line_len;
    disp_goto(save);
    g_cur = save;
    g_vis_len = g_line_len;
    return 0;
}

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
            continue;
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
        char trail = 0;

        if (nmatch == 1)
            trail = g_comp_ents[match0].is_dir ? '/' : ' ';
        return shell_insert(g_comp_ents[match0].name + pre_len,
                            com_end - pre_len, trail);
    }
    if (terminal_putc('\n') != 0)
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
        if (terminal_puts(g_comp_ents[m].name) != 0)
            return -1;
        if (g_comp_ents[m].is_dir && terminal_putc('/') != 0)
            return -1;
        if (terminal_puts("  ") != 0)
            return -1;
    }
    if (terminal_putc('\n') != 0)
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
    return terminal_puts(buf);
}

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

#define SHELL_DEFAULT_PATH \
    "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

/* Search PATH like execvp()/a POSIX shell and execve() the first match.
   Must be called in the child process: it only returns if nothing matched. */
static void shell_exec_external_cmd(const char *cmd)
{
    const char *path;
    const char *p;
    unsigned long clen = strlen(cmd);

    if (strchr(cmd, '/') != NULL)
    {
        execve(cmd, g_argv, environ);
        return;
    }

    path = getenv("PATH");
    if (path == NULL || path[0] == '\0')
        path = SHELL_DEFAULT_PATH;

    p = path;
    for (;;)
    {
        const char *end = strchr(p, ':');
        unsigned long dlen = end != NULL ? (unsigned long)(end - p)
                                         : strlen(p);

        if (dlen == 0)
        {
            /* An empty PATH component means the current directory. */
            if (clen + 1 <= sizeof(g_exec_path))
            {
                memcpy(g_exec_path, cmd, clen + 1);
                g_argv[0] = g_exec_path;
                execve(g_exec_path, g_argv, environ);
            }
        }
        else if (dlen + 1 + clen + 1 <= sizeof(g_exec_path))
        {
            memcpy(g_exec_path, p, dlen);
            g_exec_path[dlen] = '/';
            memcpy(g_exec_path + dlen + 1, cmd, clen + 1);
            g_argv[0] = g_exec_path;
            execve(g_exec_path, g_argv, environ);
        }

        if (end == NULL)
            break;
        p = end + 1;
    }
}

static int shell_run_external(int argc)
{
    int fds[2];
    long pid;
    long n;
    unsigned long k;
    int st = 0;

    (void)argc;
    if (pipe(fds) != 0)
    {
        if (terminal_puts("pipe failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    pid = fork();
    if (pid < 0)
    {
        close(fds[0]);
        close(fds[1]);
        if (terminal_puts("fork failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (pid == 0)
    {
        int fd;

        close(fds[0]);
        dup2(fds[1], STDOUT_FILENO);
        dup2(fds[1], STDERR_FILENO);
        if (fds[1] != STDOUT_FILENO && fds[1] != STDERR_FILENO)
            close(fds[1]);
        /* 不要把 terminal 与 compositor 的 socket 连接继承给命令子进程，
         * 否则命令未退出时 terminal 关窗，compositor 收不到 EOF。 */
        for (fd = 3; fd < 256; fd++)
            close(fd);
        shell_exec_external_cmd(g_argv[0]);
        write(STDOUT_FILENO, "exec failed\n", 12);
        exit(1);
    }
    close(fds[1]);
    for (;;)
    {
        n = read(fds[0], g_cap, sizeof(g_cap));
        if (n == 0)
            break;
        if (n < 0)
            break;
        if (terminal_batch_begin() != 0)
        {
            close(fds[0]);
            wait(&st);
            return -1;
        }
        for (k = 0; k < (unsigned long)n; k++)
        {
            if (terminal_putc((char)g_cap[k]) != 0)
            {
                (void)terminal_batch_end();
                close(fds[0]);
                wait(&st);
                return -1;
            }
        }
        if (terminal_batch_end() != 0)
        {
            close(fds[0]);
            wait(&st);
            return -1;
        }
    }
    close(fds[0]);
    wait(&st);
    g_last_exit = st;
    if (terminal_putc('\n') != 0)
        return -1;
    return shell_prompt();
}

static int shell_run_line(void)
{
    int argc;

    if (terminal_putc('\n') != 0)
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
        if (terminal_puts("builtins: help echo clear pid cd pwd exit\nrun: ls cat rm mkdir mv arp ping (/bin/…), abs path\nkeys: up/down hist, left/right, ctrl+a/e/u, tab complete\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "echo") == 0)
    {
        int i;

        for (i = 1; i < argc; i++)
        {
            if (i > 1 && terminal_putc(' ') != 0)
                return -1;
            if (terminal_puts(g_argv[i]) != 0)
                return -1;
        }
        if (terminal_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "clear") == 0)
    {
        terminal_reset();
        if (screen_clear() != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "pid") == 0)
    {
        if (shell_put_int(getpid()) != 0)
            return -1;
        if (terminal_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "pwd") == 0)
    {
        if (getcwd(g_cwd_buf, sizeof(g_cwd_buf)) == NULL)
        {
            if (terminal_puts("pwd failed\n") != 0)
                return -1;
            return shell_prompt();
        }
        if (terminal_puts(g_cwd_buf) != 0)
            return -1;
        if (terminal_putc('\n') != 0)
            return -1;
        return shell_prompt();
    }
    if (strcmp(g_argv[0], "cd") == 0)
    {
        const char *dst = argc > 1 ? g_argv[1] : "/";

        if (chdir(dst) != 0)
        {
            if (errno == ENOENT)
            {
                if (terminal_puts("cd: no such dir\n") != 0)
                    return -1;
            }
            else if (errno == ENOTDIR)
            {
                if (terminal_puts("cd: not a dir\n") != 0)
                    return -1;
            }
            else
            {
                if (terminal_puts("cd failed\n") != 0)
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
    if (ch == 0x01)
    {
        g_cur = 0;
        return shell_place();
    }
    if (ch == 0x05)
    {
        g_cur = g_line_len;
        return shell_place();
    }
    if (ch == 0x15)
    {
        g_line_len = 0;
        g_cur = 0;
        g_hist_idx = -1;
        return shell_redraw();
    }
    if (ch == 0 || (unsigned char)ch < 32)
        return 0;
    if (g_line_len >= SHELL_MAX_LINE)
        return 0;
    for (i = g_line_len; i > g_cur; i--)
        g_line[i] = g_line[i - 1];
    g_line[g_cur] = ch;
    g_line_len++;
    g_cur++;
    g_hist_idx = -1;
    return shell_redraw();
}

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
            continue;
        }
    }
    return 0;
}
