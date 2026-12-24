#include "terminal.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <fcntl.h>
#include <dirent.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <signal.h>
#include "pty.h"

char g_line[SHELL_MAX_LINE + 1];
unsigned long g_line_len;
char g_argbuf[1024];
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

static int g_child_pid = -1;
static int g_child_master = -1;

#define SHELL_MAX_JOBS 8

typedef enum shell_job_state
{
    SHELL_JOB_FREE = 0,
    SHELL_JOB_RUNNING,
    SHELL_JOB_STOPPED
} shell_job_state_t;

typedef struct shell_job
{
    int used;
    int id;
    int pid;
    int pgrp;
    int master;
    shell_job_state_t state;
    int foreground;
    int stop_status;
    char cmd[SHELL_MAX_LINE + 1];
} shell_job_t;

static shell_job_t g_jobs[SHELL_MAX_JOBS];
static int g_next_job_id = 1;
static char g_cmd_text[SHELL_MAX_LINE + 1];

#define SHELL_DEFAULT_PATH \
    "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

static const char *const g_shell_builtins[] = {
    "help", "echo", "clear", "pid", "pwd", "cd", "exit", "export", "unset",
    "jobs", "fg", "bg"
};
#define SHELL_BUILTIN_COUNT \
    (sizeof(g_shell_builtins) / sizeof(g_shell_builtins[0]))

static char g_redir_in_path[256];
static char g_redir_out_path[256];
static bool g_has_redir_in;
static bool g_has_redir_out;
static bool g_redir_out_append;
static const char *g_parse_error;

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

static void shell_cmd_add_match(char matches[][CSOS_NAME_MAX],
                                unsigned long *count, const char *name)
{
    unsigned long i;
    unsigned long max = 128;

    for (i = 0; i < *count; i++)
    {
        if (strcmp(matches[i], name) == 0)
            return;
    }
    if (*count >= max)
        return;
    for (i = 0; i + 1 < CSOS_NAME_MAX && name[i] != '\0'; i++)
        matches[*count][i] = name[i];
    matches[*count][i] = '\0';
    (*count)++;
}

int shell_complete(void)
{
    unsigned long tok = g_cur;
    unsigned long i;
    unsigned long sl = 0;
    int has_slash = 0;
    int command_pos = 1;
    const char *dir;
    unsigned long pre_off;
    unsigned long pre_len;
    unsigned long dl;
    long n;
    long m;
    unsigned long nmatch = 0;
    unsigned long match0 = 0;
    unsigned long com_end = 0;
    static char cmd_matches[128][CSOS_NAME_MAX];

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
    for (i = 0; i < tok; i++)
    {
        if (g_line[i] != ' ' && g_line[i] != '\t')
        {
            command_pos = 0;
            break;
        }
    }

    if (command_pos && !has_slash)
    {
        char prefix[SHELL_MAX_LINE + 1];
        const char *path;
        const char *p;

        pre_len = g_cur - tok;
        if (pre_len == 0)
            return 0;
        if (pre_len > SHELL_MAX_LINE)
            pre_len = SHELL_MAX_LINE;
        for (i = 0; i < pre_len; i++)
            prefix[i] = g_line[tok + i];
        prefix[pre_len] = '\0';

        for (m = 0; m < (long)SHELL_BUILTIN_COUNT; m++)
        {
            const char *name = g_shell_builtins[m];

            for (i = 0; i < pre_len; i++)
            {
                if (name[i] != prefix[i])
                    break;
            }
            if (i != pre_len)
                continue;
            shell_cmd_add_match(cmd_matches, &nmatch, name);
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
            char dirbuf[256];

            if (dlen == 0)
            {
                strcpy(dirbuf, ".");
            }
            else if (dlen < sizeof(dirbuf))
            {
                memcpy(dirbuf, p, dlen);
                dirbuf[dlen] = '\0';
            }
            else
            {
                dirbuf[0] = '\0';
            }
            if (dirbuf[0] != '\0')
            {
                n = getdents(dirbuf, g_comp_ents, 64);
                if (n > 0)
                {
                    for (m = 0; m < n; m++)
                    {
                        const char *name = g_comp_ents[m].name;

                        if (g_comp_ents[m].is_dir)
                            continue;
                        for (i = 0; i < pre_len; i++)
                        {
                            if (name[i] != prefix[i])
                                break;
                        }
                        if (i != pre_len)
                            continue;
                        shell_cmd_add_match(cmd_matches, &nmatch, name);
                    }
                }
            }
            if (end == NULL)
                break;
            p = end + 1;
        }

        if (nmatch == 0)
            return 0;
        com_end = strlen(cmd_matches[0]);
        for (m = 1; m < (long)nmatch; m++)
        {
            unsigned long k = pre_len;

            while (k < com_end && cmd_matches[0][k] != '\0' &&
                   cmd_matches[0][k] == cmd_matches[m][k])
                k++;
            com_end = k;
            if (com_end == pre_len)
                break;
        }
        if (nmatch == 1)
        {
            unsigned long add = strlen(cmd_matches[0]) - pre_len;

            if (add == 0)
                return shell_insert("", 0, ' ');
            return shell_insert(cmd_matches[0] + pre_len,
                                com_end - pre_len, ' ');
        }
        if (com_end > pre_len)
            return shell_insert(cmd_matches[0] + pre_len,
                                com_end - pre_len, 0);

        if (terminal_putc('\n') != 0)
            return -1;
        for (m = 0; m < (long)nmatch; m++)
        {
            if (terminal_puts(cmd_matches[m]) != 0)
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

static int shell_out_puts(int out_fd, const char *s)
{
    if (out_fd >= 0)
    {
        size_t len = strlen(s);
        const char *p = s;

        while (len > 0)
        {
            ssize_t n = write(out_fd, p, len);

            if (n <= 0)
                return -1;
            p += n;
            len -= (size_t)n;
        }
        return 0;
    }
    return terminal_puts(s);
}

static int shell_out_putc(int out_fd, char c)
{
    if (out_fd >= 0)
        return write(out_fd, &c, 1) == 1 ? 0 : -1;
    return terminal_putc(c);
}

static int shell_put_int(long v, int out_fd)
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
    return shell_out_puts(out_fd, buf);
}

static int shell_job_free_slot(void)
{
    int i;

    for (i = 0; i < SHELL_MAX_JOBS; i++)
    {
        if (!g_jobs[i].used)
            return i;
    }
    return -1;
}

static shell_job_t *shell_job_alloc(void)
{
    int slot = shell_job_free_slot();
    shell_job_t *j;

    if (slot < 0)
        return NULL;
    j = &g_jobs[slot];
    memset(j, 0, sizeof(*j));
    j->used = 1;
    j->master = -1;
    j->id = g_next_job_id++;
    return j;
}

static void shell_job_free(shell_job_t *j)
{
    if (j == NULL || !j->used)
        return;
    if (j->master >= 0)
        close(j->master);
    memset(j, 0, sizeof(*j));
    j->master = -1;
}

static shell_job_t *shell_job_by_pid(int pid)
{
    int i;

    for (i = 0; i < SHELL_MAX_JOBS; i++)
    {
        if (g_jobs[i].used && g_jobs[i].pid == pid)
            return &g_jobs[i];
    }
    return NULL;
}

static shell_job_t *shell_job_by_id(int id)
{
    int i;

    for (i = 0; i < SHELL_MAX_JOBS; i++)
    {
        if (g_jobs[i].used && g_jobs[i].id == id)
            return &g_jobs[i];
    }
    return NULL;
}

static shell_job_t *shell_job_pick(const char *spec)
{
    int i;
    int best = -1;
    int id = 0;
    const char *p = spec;

    if (p == NULL || p[0] == '\0')
        p = NULL;
    if (p != NULL && p[0] == '%')
        p++;
    if (p != NULL && p[0] == '\0')
        p = NULL;
    if (p != NULL && (p[0] == '+' || p[0] == '-'))
    {
        if (p[0] == '+' && p[1] == '\0')
            p = NULL;
        else
            return NULL;
    }
    if (p == NULL)
    {
        for (i = 0; i < SHELL_MAX_JOBS; i++)
        {
            if (g_jobs[i].used && g_jobs[i].id > best)
                best = g_jobs[i].id;
        }
        return best > 0 ? shell_job_by_id(best) : NULL;
    }
    while (*p >= '0' && *p <= '9')
    {
        id = id * 10 + (*p - '0');
        p++;
    }
    if (id <= 0 || *p != '\0')
        return NULL;
    return shell_job_by_id(id);
}

static void shell_job_print(const shell_job_t *j, const char *state, int out_fd)
{
    if (j == NULL)
        return;
    if (out_fd >= 0)
    {
        shell_out_puts(out_fd, "[");
        shell_put_int(j->id, out_fd);
        shell_out_puts(out_fd, "]+ ");
        shell_out_puts(out_fd, state);
        shell_out_puts(out_fd, "  ");
        shell_out_puts(out_fd, j->cmd);
        shell_out_putc(out_fd, '\n');
    }
    else
    {
        (void)terminal_puts("[");
        (void)shell_put_int(j->id, -1);
        (void)terminal_puts("]+ ");
        (void)terminal_puts(state);
        (void)terminal_puts("  ");
        (void)terminal_puts(j->cmd);
        (void)terminal_putc('\n');
    }
}

static int shell_append_char(char *out, unsigned long cap,
                             unsigned long *len, char c)
{
    if (*len + 1 >= cap)
    {
        g_parse_error = "syntax error: line too long\n";
        return -1;
    }
    out[*len] = c;
    (*len)++;
    out[*len] = '\0';
    return 0;
}

static int shell_expand_variable(unsigned long *pi, char *out,
                                 unsigned long cap, unsigned long *out_len)
{
    unsigned long i = *pi;
    char name[128];
    unsigned long nl = 0;
    const char *val;
    unsigned long k;

    if (i < g_line_len && g_line[i] == '{')
    {
        i++;
        while (i < g_line_len && g_line[i] != '}')
        {
            if (nl + 1 >= sizeof(name))
            {
                g_parse_error = "syntax error: variable name too long\n";
                return -1;
            }
            name[nl++] = g_line[i++];
        }
        if (i >= g_line_len)
        {
            g_parse_error = "syntax error: unmatched ${...\n";
            return -1;
        }
        i++;
    }
    else
    {
        while (i < g_line_len)
        {
            char c = g_line[i];

            if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
                (c >= '0' && c <= '9') || c == '_')
            {
                if (nl == 0 && !((c >= 'A' && c <= 'Z') ||
                                 (c >= 'a' && c <= 'z') || c == '_'))
                    break;
                if (nl + 1 >= sizeof(name))
                {
                    g_parse_error = "syntax error: variable name too long\n";
                    return -1;
                }
                name[nl++] = c;
                i++;
            }
            else
            {
                break;
            }
        }
    }

    if (nl == 0)
    {
        if (shell_append_char(out, cap, out_len, '$') != 0)
            return -1;
        *pi = i;
        return 0;
    }
    name[nl] = '\0';
    val = getenv(name);
    if (val != NULL)
    {
        for (k = 0; val[k] != '\0'; k++)
        {
            if (shell_append_char(out, cap, out_len, val[k]) != 0)
                return -1;
        }
    }
    *pi = i;
    return 0;
}

/* Parse one shell word with single/double quotes, backslash escapes and
   $VAR / ${VAR} expansion.  Returns 1 for a word, 0 at a delimiter, <0 on
   syntax/overflow error. */
static int shell_parse_word(unsigned long *pi, char *out,
                            unsigned long cap, unsigned long *out_len)
{
    unsigned long i = *pi;
    unsigned long n = 0;
    int started = 0;
    char quote = 0;

    out[0] = '\0';
    while (i < g_line_len)
    {
        char c = g_line[i];

        if (quote == 0)
        {
            if (c == ' ' || c == '\t' || c == '>' || c == '<')
                break;
            if (c == '\'')
            {
                quote = '\'';
                i++;
                started = 1;
                continue;
            }
            if (c == '"')
            {
                quote = '"';
                i++;
                started = 1;
                continue;
            }
            if (c == '\\')
            {
                i++;
                if (i < g_line_len)
                {
                    if (shell_append_char(out, cap, &n, g_line[i]) != 0)
                        return -1;
                    i++;
                }
                else
                {
                    if (shell_append_char(out, cap, &n, '\\') != 0)
                        return -1;
                }
                started = 1;
                continue;
            }
            if (c == '$')
            {
                i++;
                if (shell_expand_variable(&i, out, cap, &n) != 0)
                    return -1;
                started = 1;
                continue;
            }
            if (shell_append_char(out, cap, &n, c) != 0)
                return -1;
            i++;
            started = 1;
        }
        else if (quote == '\'')
        {
            if (c == '\'')
            {
                quote = 0;
                i++;
            }
            else
            {
                if (shell_append_char(out, cap, &n, c) != 0)
                    return -1;
                i++;
            }
        }
        else
        {
            if (c == '"')
            {
                quote = 0;
                i++;
            }
            else if (c == '\\' && i + 1 < g_line_len)
            {
                char nxt = g_line[i + 1];

                if (nxt == '"' || nxt == '\\' || nxt == '$')
                {
                    if (shell_append_char(out, cap, &n, nxt) != 0)
                        return -1;
                    i += 2;
                }
                else
                {
                    if (shell_append_char(out, cap, &n, '\\') != 0)
                        return -1;
                    i++;
                }
            }
            else if (c == '$')
            {
                i++;
                if (shell_expand_variable(&i, out, cap, &n) != 0)
                    return -1;
            }
            else
            {
                if (shell_append_char(out, cap, &n, c) != 0)
                    return -1;
                i++;
            }
        }
    }
    if (quote != 0)
    {
        g_parse_error = "syntax error: unmatched quote\n";
        *pi = i;
        return -2;
    }
    if (!started)
    {
        *pi = i;
        *out_len = 0;
        return 0;
    }
    *pi = i;
    *out_len = n;
    return 1;
}

static int shell_parse(void)
{
    int argc = 0;
    unsigned long i = 0;
    unsigned long used = 0;
    char word[1024];
    unsigned long wlen;
    int r;

    g_parse_error = NULL;
    g_has_redir_in = false;
    g_has_redir_out = false;
    g_redir_out_append = false;
    g_redir_in_path[0] = '\0';
    g_redir_out_path[0] = '\0';

    while (i < g_line_len)
    {
        while (i < g_line_len &&
               (g_line[i] == ' ' || g_line[i] == '\t'))
            i++;
        if (i >= g_line_len)
            break;
        if (g_line[i] == '>' || g_line[i] == '<')
        {
            int is_out = g_line[i] == '>';
            int append = 0;

            i++;
            if (is_out && i < g_line_len && g_line[i] == '>')
            {
                append = 1;
                i++;
            }
            while (i < g_line_len &&
                   (g_line[i] == ' ' || g_line[i] == '\t'))
                i++;
            r = shell_parse_word(&i, word, sizeof(word), &wlen);
            if (r <= 0)
            {
                if (g_parse_error == NULL)
                    g_parse_error = "syntax error: missing redirection file\n";
                return -1;
            }
            if (wlen >= sizeof(g_redir_in_path))
            {
                g_parse_error = "syntax error: redirection path too long\n";
                return -1;
            }
            if (is_out)
            {
                memcpy(g_redir_out_path, word, wlen + 1);
                g_has_redir_out = true;
                g_redir_out_append = append != 0;
            }
            else
            {
                memcpy(g_redir_in_path, word, wlen + 1);
                g_has_redir_in = true;
            }
            continue;
        }
        r = shell_parse_word(&i, word, sizeof(word), &wlen);
        if (r < 0)
        {
            if (g_parse_error == NULL)
                g_parse_error = (r == -2) ? "syntax error: unmatched quote\n"
                                          : "syntax error: line too long\n";
            return -1;
        }
        if (r == 0)
        {
            i++;
            continue;
        }
        if (argc >= SHELL_MAX_ARGS)
        {
            g_parse_error = "syntax error: too many arguments\n";
            return -1;
        }
        if (used + wlen + 1 > sizeof(g_argbuf))
        {
            g_parse_error = "syntax error: command too long\n";
            return -1;
        }
        memcpy(g_argbuf + used, word, wlen + 1);
        g_argv[argc++] = g_argbuf + used;
        used += wlen + 1;
    }
    g_argv[argc] = NULL;
    return argc;
}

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

static int shell_child_send(const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    if (g_child_master < 0)
        return 0;
    while (off < len)
    {
        ssize_t n = write(g_child_master, p + off, len - off);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            if (errno == EAGAIN)
            {
                (void)sched_yield();
                continue;
            }
            return -1;
        }
        if (n == 0)
            return -1;
        off += (size_t)n;
    }
    return 0;
}

static int shell_run_external(int argc)
{
    int fds[2];
    int in_fd = -1;
    int out_fd = -1;
    long pid;
    int fd;

    (void)argc;
    if (shell_job_free_slot() < 0)
    {
        if (terminal_puts("jobs: table full\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (pty_open(fds) != 0)
    {
        if (terminal_puts("pty failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (g_has_redir_out)
    {
        int flags = O_WRONLY | O_CREAT |
                    (g_redir_out_append ? O_APPEND : O_TRUNC);

        out_fd = open(g_redir_out_path, flags, 0644);
        if (out_fd < 0)
        {
            close(fds[0]);
            close(fds[1]);
            if (terminal_puts("redirect: cannot open output\n") != 0)
                return -1;
            return shell_prompt();
        }
    }
    if (g_has_redir_in)
    {
        in_fd = open(g_redir_in_path, O_RDONLY);
        if (in_fd < 0)
        {
            if (out_fd >= 0)
                close(out_fd);
            close(fds[0]);
            close(fds[1]);
            if (terminal_puts("redirect: cannot open input\n") != 0)
                return -1;
            return shell_prompt();
        }
    }
    pid = fork();
    if (pid < 0)
    {
        if (in_fd >= 0)
            close(in_fd);
        if (out_fd >= 0)
            close(out_fd);
        close(fds[0]);
        close(fds[1]);
        if (terminal_puts("fork failed\n") != 0)
            return -1;
        return shell_prompt();
    }
    if (pid == 0)
    {
        (void)setpgid(0, 0);
        close(fds[0]);
        if (in_fd >= 0)
            dup2(in_fd, STDIN_FILENO);
        else
            dup2(fds[1], STDIN_FILENO);
        if (out_fd >= 0)
        {
            dup2(out_fd, STDOUT_FILENO);
            dup2(out_fd, STDERR_FILENO);
        }
        else
        {
            dup2(fds[1], STDOUT_FILENO);
            dup2(fds[1], STDERR_FILENO);
        }
        for (fd = 3; fd < 256; fd++)
            close(fd);
        shell_exec_external_cmd(g_argv[0]);
        write(STDERR_FILENO, "exec failed\n", 12);
        exit(1);
    }
    close(fds[1]);
    if (in_fd >= 0)
        close(in_fd);
    if (out_fd >= 0)
        close(out_fd);
    (void)setpgid((pid_t)pid, (pid_t)pid);
    {
        int fg_pgrp = (int)pid;

        (void)ioctl(fds[0], TIOCSPGRP, &fg_pgrp);
    }
    {
        shell_job_t *j = shell_job_alloc();

        if (j != NULL)
        {
            j->pid = (int)pid;
            j->pgrp = (int)pid;
            j->master = fds[0];
            j->state = SHELL_JOB_RUNNING;
            j->foreground = 1;
            j->stop_status = 0;
            memcpy(j->cmd, g_cmd_text, sizeof(j->cmd));
            j->cmd[SHELL_MAX_LINE] = '\0';
        }
    }
    g_child_master = fds[0];
    g_child_pid = (int)pid;
    return 0;
}

int shell_child_fd(void)
{
    return g_child_master;
}

static int shell_job_drain(shell_job_t *j, int show)
{
    for (;;)
    {
        ssize_t n = read(j->master, g_cap, sizeof(g_cap));

        if (n > 0)
        {
            unsigned long k;

            if (show)
            {
                if (terminal_batch_begin() != 0)
                    return -1;
                for (k = 0; k < (unsigned long)n; k++)
                {
                    if (terminal_putc((char)g_cap[k]) != 0)
                    {
                        (void)terminal_batch_end();
                        return -1;
                    }
                }
                if (terminal_batch_end() != 0)
                    return -1;
            }
            continue;
        }
        if (n == 0)
            return 1;
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN)
            return 0;
        return 1;
    }
}

int shell_child_tick(void)
{
    int i;
    int prompt = 0;
    int fg_done = 0;
    int fg_status = g_last_exit;

    for (i = 0; i < SHELL_MAX_JOBS; i++)
    {
        shell_job_t *j = &g_jobs[i];
        int eof;
        int st = 0;
        pid_t r;

        if (!j->used || j->master < 0)
            continue;
        eof = shell_job_drain(j, j->foreground);
        if (eof < 0)
            return -1;
        r = waitpid(j->pid, &st, WNOHANG | WUNTRACED);
        if (r == j->pid)
        {
            if (WIFSTOPPED(st))
            {
                if (j->foreground)
                {
                    int shell_pgrp = (int)getpgrp();

                    if (shell_job_drain(j, 1) < 0)
                        return -1;
                    (void)ioctl(j->master, TIOCSPGRP, &shell_pgrp);
                    j->foreground = 0;
                    j->state = SHELL_JOB_STOPPED;
                    j->stop_status = st;
                    g_child_master = -1;
                    g_child_pid = -1;
                    shell_job_print(j, "Stopped", -1);
                    prompt = 1;
                }
                else
                {
                    j->state = SHELL_JOB_STOPPED;
                    j->stop_status = st;
                }
                continue;
            }
            if (j->foreground)
            {
                if (shell_job_drain(j, 1) < 0)
                    return -1;
                fg_done = 1;
                fg_status = st;
                g_child_master = -1;
                g_child_pid = -1;
                shell_job_free(j);
                if (terminal_putc('\n') != 0)
                    return -1;
                prompt = 1;
            }
            else
            {
                shell_job_free(j);
            }
            continue;
        }
        if (eof && j->foreground)
        {
            pid_t w;

            do
            {
                w = waitpid(j->pid, &st, 0);
            } while (w < 0 && errno == EINTR);
            if (w == j->pid)
            {
                fg_done = 1;
                fg_status = st;
            }
            if (shell_job_drain(j, 1) < 0)
                return -1;
            g_child_master = -1;
            g_child_pid = -1;
            shell_job_free(j);
            if (terminal_putc('\n') != 0)
                return -1;
            prompt = 1;
        }
    }
    if (prompt)
    {
        if (fg_done)
            g_last_exit = fg_status;
        return shell_prompt();
    }
    return 0;
}

static int shell_valid_env_name(const char *s, unsigned long len)
{
    unsigned long i;

    if (len == 0)
        return 0;
    if (!((s[0] >= 'A' && s[0] <= 'Z') ||
          (s[0] >= 'a' && s[0] <= 'z') || s[0] == '_'))
        return 0;
    for (i = 1; i < len; i++)
    {
        char c = s[i];

        if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
              (c >= '0' && c <= '9') || c == '_'))
            return 0;
    }
    return 1;
}

static int shell_builtin_export(int argc, int out_fd)
{
    int i;

    if (argc == 1)
    {
        char **e = environ;

        if (e != NULL)
        {
            for (; *e != NULL; ++e)
            {
                if (shell_out_puts(out_fd, *e) != 0)
                    return -1;
                if (shell_out_putc(out_fd, '\n') != 0)
                    return -1;
            }
        }
        return 0;
    }
    for (i = 1; i < argc; i++)
    {
        const char *arg = g_argv[i];
        const char *eq = strchr(arg, '=');
        unsigned long nlen = eq != NULL ? (unsigned long)(eq - arg)
                                        : strlen(arg);
        char name[128];
        const char *val;

        if (nlen >= sizeof(name) || !shell_valid_env_name(arg, nlen))
        {
            if (terminal_puts("export: invalid variable name\n") != 0)
                return -1;
            continue;
        }
        memcpy(name, arg, nlen);
        name[nlen] = '\0';
        if (eq != NULL)
            val = eq + 1;
        else
        {
            val = getenv(name);
            if (val == NULL)
                val = "";
        }
        if (setenv(name, val, 1) != 0)
        {
            if (terminal_puts("export: setenv failed\n") != 0)
                return -1;
        }
    }
    return 0;
}

static int shell_builtin_unset(int argc)
{
    int i;

    for (i = 1; i < argc; i++)
    {
        unsigned long len = strlen(g_argv[i]);

        if (len >= 128 || !shell_valid_env_name(g_argv[i], len))
        {
            if (terminal_puts("unset: invalid variable name\n") != 0)
                return -1;
            continue;
        }
        if (unsetenv(g_argv[i]) != 0)
        {
            if (terminal_puts("unset: failed\n") != 0)
                return -1;
        }
    }
    return 0;
}

static int shell_builtin_jobs(int out_fd)
{
    int id;
    int any = 0;

    for (id = 1; id < g_next_job_id; id++)
    {
        shell_job_t *j = shell_job_by_id(id);

        if (j == NULL)
            continue;
        shell_job_print(j, j->state == SHELL_JOB_STOPPED ? "Stopped"
                                                         : "Running",
                        out_fd);
        any = 1;
    }
    if (!any)
        return shell_out_puts(out_fd, "no jobs\n");
    return 0;
}

static int shell_builtin_fg(int argc, int out_fd)
{
    shell_job_t *j = shell_job_pick(argc > 1 ? g_argv[1] : NULL);
    int fg;
    int i;

    if (j == NULL)
    {
        if (shell_out_puts(out_fd, "fg: no such job\n") != 0)
            return -1;
        return 0;
    }
    for (i = 0; i < SHELL_MAX_JOBS; i++)
    {
        if (g_jobs[i].used)
            g_jobs[i].foreground = 0;
    }
    fg = j->pgrp;
    if (ioctl(j->master, TIOCSPGRP, &fg) != 0)
    {
        if (shell_out_puts(out_fd, "fg: cannot set foreground pgrp\n") != 0)
            return -1;
        return 0;
    }
    j->foreground = 1;
    j->state = SHELL_JOB_RUNNING;
    g_child_master = j->master;
    g_child_pid = j->pid;
    if (kill(-j->pgrp, SIGCONT) != 0)
    {
        if (shell_out_puts(out_fd, "fg: cannot continue job\n") != 0)
            return -1;
    }
    return 0;
}

static int shell_builtin_bg(int argc, int out_fd)
{
    shell_job_t *j = shell_job_pick(argc > 1 ? g_argv[1] : NULL);

    if (j == NULL || j->foreground)
    {
        if (shell_out_puts(out_fd, "bg: no such job\n") != 0)
            return -1;
        return 0;
    }
    if (kill(-j->pgrp, SIGCONT) != 0 && j->state != SHELL_JOB_RUNNING)
    {
        if (shell_out_puts(out_fd, "bg: cannot continue job\n") != 0)
            return -1;
        return 0;
    }
    j->state = SHELL_JOB_RUNNING;
    if (shell_out_puts(out_fd, "[") != 0 ||
        shell_put_int(j->id, out_fd) != 0 ||
        shell_out_puts(out_fd, "]+ ") != 0 ||
        shell_out_puts(out_fd, j->cmd) != 0 ||
        shell_out_puts(out_fd, " &\n") != 0)
        return -1;
    return 0;
}

static int shell_run_line(void)
{
    static const char help_text[] =
        "builtins: help echo clear pid cd pwd exit export unset jobs fg bg\n"
        "run: PATH commands (e.g. gcc ls cat), or /abs/path\n"
        "redir: > file, >> file, < file; quotes: 'literal' \"$VAR\"\n"
        "env: export NAME=value, unset NAME, $NAME expansion\n"
        "jobs: ctrl+z stops foreground job, fg/bg resumes it, jobs lists\n"
        "keys: up/down hist, left/right, ctrl+a/e/u, tab complete\n";
    int argc;
    int out_fd = -1;
    int rc = 0;
    int is_builtin = 0;
    unsigned long i;

    if (terminal_putc('\n') != 0)
        return -1;
    if (g_line_len == 0)
        return shell_prompt();
    g_line[g_line_len] = '\0';
    memcpy(g_cmd_text, g_line, g_line_len + 1);
    hist_push();
    g_hist_idx = -1;
    argc = shell_parse();
    g_line_len = 0;
    if (g_parse_error != NULL)
    {
        if (terminal_puts(g_parse_error) != 0)
            return -1;
        return shell_prompt();
    }
    if (argc <= 0)
    {
        if (g_has_redir_in || g_has_redir_out)
        {
            if (terminal_puts("syntax error: missing command\n") != 0)
                return -1;
        }
        return shell_prompt();
    }

    for (i = 0; i < SHELL_BUILTIN_COUNT; i++)
    {
        if (strcmp(g_argv[0], g_shell_builtins[i]) == 0)
        {
            is_builtin = 1;
            break;
        }
    }
    if (!is_builtin)
        return shell_run_external(argc);

    if (g_has_redir_out)
    {
        int flags = O_WRONLY | O_CREAT |
                    (g_redir_out_append ? O_APPEND : O_TRUNC);

        out_fd = open(g_redir_out_path, flags, 0644);
        if (out_fd < 0)
        {
            if (terminal_puts("redirect: cannot open output\n") != 0)
                return -1;
            return shell_prompt();
        }
    }

    if (strcmp(g_argv[0], "help") == 0)
    {
        rc = shell_out_puts(out_fd, help_text);
    }
    else if (strcmp(g_argv[0], "echo") == 0)
    {
        int j;

        for (j = 1; j < argc; j++)
        {
            if (j > 1 && shell_out_putc(out_fd, ' ') != 0)
            {
                rc = -1;
                break;
            }
            if (shell_out_puts(out_fd, g_argv[j]) != 0)
            {
                rc = -1;
                break;
            }
        }
        if (rc == 0 && shell_out_putc(out_fd, '\n') != 0)
            rc = -1;
    }
    else if (strcmp(g_argv[0], "clear") == 0)
    {
        terminal_reset();
        rc = screen_clear();
    }
    else if (strcmp(g_argv[0], "pid") == 0)
    {
        rc = shell_put_int(getpid(), out_fd);
        if (rc == 0 && shell_out_putc(out_fd, '\n') != 0)
            rc = -1;
    }
    else if (strcmp(g_argv[0], "pwd") == 0)
    {
        if (getcwd(g_cwd_buf, sizeof(g_cwd_buf)) == NULL)
        {
            if (terminal_puts("pwd failed\n") != 0)
                return -1;
        }
        else if (shell_out_puts(out_fd, g_cwd_buf) != 0 ||
                 shell_out_putc(out_fd, '\n') != 0)
        {
            rc = -1;
        }
    }
    else if (strcmp(g_argv[0], "cd") == 0)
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
        }
    }
    else if (strcmp(g_argv[0], "exit") == 0)
    {
        if (out_fd >= 0)
            close(out_fd);
        comp_send(g_cmdfd, COMP_MSG_DESTROY, NULL, 0);
        exit(0);
    }
    else if (strcmp(g_argv[0], "export") == 0)
    {
        rc = shell_builtin_export(argc, out_fd);
    }
    else if (strcmp(g_argv[0], "unset") == 0)
    {
        rc = shell_builtin_unset(argc);
    }
    else if (strcmp(g_argv[0], "jobs") == 0)
    {
        rc = shell_builtin_jobs(out_fd);
    }
    else if (strcmp(g_argv[0], "fg") == 0)
    {
        rc = shell_builtin_fg(argc, out_fd);
    }
    else if (strcmp(g_argv[0], "bg") == 0)
    {
        rc = shell_builtin_bg(argc, out_fd);
    }

    if (out_fd >= 0)
    {
        if (close(out_fd) != 0 && rc == 0)
            rc = -1;
    }
    if (rc != 0)
        return -1;
    if (g_child_master >= 0)
        return 0;
    return shell_prompt();
}

int shell_on_key(char ch)
{
    unsigned long i;

    if (ch == '\n')
        return shell_run_line();
    if (ch == '\b')
    {
        unsigned long nb;

        if (g_cur == 0)
            return 0;
        i = g_cur - 1;
        while (i > 0 && ((unsigned char)g_line[i] & 0xC0) == 0x80)
            i--;
        nb = g_cur - i;
        for (i = g_cur; i < g_line_len; i++)
            g_line[i - nb] = g_line[i];
        g_line_len -= nb;
        g_cur -= nb;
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
                if (code == INPUT_BTN_LEFT)
                {
                    if (screen_pointer_button(evs[i].value != 0,
                                              g_mx, g_my) != 0)
                        return -1;
                }
                continue;
            }
            if (code == INPUT_KEY_LEFTSHIFT ||
                code == INPUT_KEY_RIGHTSHIFT)
            {
                g_shift = evs[i].value ? 1 : 0;
                continue;
            }
            if (code == INPUT_KEY_LEFTCTRL ||
                code == INPUT_KEY_RIGHTCTRL)
            {
                g_ctrl = evs[i].value ? 1 : 0;
                continue;
            }
            if (evs[i].value != INPUT_KEY_PRESS)
                continue;
            if (g_child_master >= 0)
            {
                const char *seq = NULL;
                size_t seq_len = 0;
                char one[2];
                char ch;

                if (code == INPUT_KEY_UP)
                {
                    seq = "\x1b[A";
                    seq_len = 3;
                }
                else if (code == INPUT_KEY_DOWN)
                {
                    seq = "\x1b[B";
                    seq_len = 3;
                }
                else if (code == INPUT_KEY_RIGHT)
                {
                    seq = "\x1b[C";
                    seq_len = 3;
                }
                else if (code == INPUT_KEY_LEFT)
                {
                    seq = "\x1b[D";
                    seq_len = 3;
                }
                else if (code == INPUT_KEY_DELETE)
                {
                    seq = "\x1b[3~";
                    seq_len = 4;
                }
                if (seq == NULL)
                {
                    ch = input_key_to_ascii_shift((uint16_t)code,
                                                  g_shift);
                    if (g_ctrl)
                    {
                        if (ch >= 'a' && ch <= 'z')
                            ch = (char)(ch - 'a' + 1);
                        else if (ch >= 'A' && ch <= 'Z')
                            ch = (char)(ch - 'A' + 1);
                        else
                            ch = 0;
                    }
                    if (ch == 0)
                        continue;
                    one[0] = ch;
                    one[1] = '\0';
                    seq = one;
                    seq_len = 1;
                }
                if (shell_child_send(seq, seq_len) != 0)
                    return -1;
                continue;
            }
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
                    while (g_cur > 0 &&
                           ((unsigned char)g_line[g_cur] & 0xC0) == 0x80)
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
                    while (g_cur < g_line_len &&
                           ((unsigned char)g_line[g_cur] & 0xC0) == 0x80)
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
        else if (evs[i].type == INPUT_EV_TEXT)
        {
            uint32_t cp = (uint32_t)evs[i].value;
            char tmp[4];
            unsigned long nb;
            unsigned long k;

            if (cp < 0x20u || cp > 0x10FFFFu)
                continue;
            nb = input_utf8_encode(cp, tmp);
            if (g_child_master >= 0)
            {
                if (shell_child_send(tmp, nb) != 0)
                    return -1;
                continue;
            }
            for (k = 0; k < nb; k++)
            {
                if (shell_on_key(tmp[k]) != 0)
                    return -1;
            }
        }
        else if (evs[i].type == INPUT_EV_REL)
        {
            if (evs[i].code == INPUT_REL_WHEEL && evs[i].value != 0)
            {
                if (screen_scroll_by(-(int)evs[i].value *
                                     TERMINAL_WHEEL_LINES) != 0)
                    return -1;
            }
            continue;
        }
        else if (evs[i].type == INPUT_EV_SYN)
        {
            continue;
        }
    }
    return 0;
}
