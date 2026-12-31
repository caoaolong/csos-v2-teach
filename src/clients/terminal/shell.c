/*
 * terminal PTY session manager (pure terminal emulator side)
 *
 * The window/renderer lives in screen.c; the actual command interpreter is
 * /bin/sh running as a child attached to a PTY.  This file only forwards
 * keyboard bytes to the PTY master and feeds PTY output into the screen.
 */
#include "terminal.h"
#include <stdio.h>
#include <stdlib.h>
#include <errno.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <sys/ioctl.h>
#include <signal.h>
#include <pwd.h>
#include <pty.h>

static int g_shell_pid = -1;
static int g_shell_master = -1;
static int g_shell_eof;
static bool g_shift;
static bool g_ctrl;
static uint8_t g_cap[1024];

static int shell_write_master(const void *buf, size_t len)
{
    const uint8_t *p = (const uint8_t *)buf;
    size_t off = 0;

    if (g_shell_master < 0)
        return 0;
    while (off < len)
    {
        ssize_t n = write(g_shell_master, p + off, len - off);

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

static void shell_setup_env(void)
{
    char cwd[256];
    const char *path = getenv("PATH");

    if (path == NULL || path[0] == '\0')
        setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 1);
    if (getenv("HOME") == NULL)
    {
        struct passwd *pw = getpwuid(getuid());

        setenv("HOME", pw != NULL && pw->pw_dir != NULL ? pw->pw_dir : "/", 1);
    }
    if (getenv("TERM") == NULL)
        setenv("TERM", "ansi", 1);
    setenv("SHELL", "/bin/sh", 1);
    if (getcwd(cwd, sizeof(cwd)) != NULL)
        setenv("PWD", cwd, 1);
}

static int shell_spawn(void)
{
    int fds[2];
    long pid;
    int fd;
    int pgrp;

    if (pty_open(fds) != 0)
        return -1;
    pid = fork();
    if (pid < 0)
    {
        close(fds[0]);
        close(fds[1]);
        return -1;
    }
    if (pid == 0)
    {
        char *argv[2];

        close(fds[0]);
        (void)setpgid(0, 0);
        if (dup2(fds[1], STDIN_FILENO) < 0 ||
            dup2(fds[1], STDOUT_FILENO) < 0 ||
            dup2(fds[1], STDERR_FILENO) < 0)
            _exit(127);
        if (fds[1] > STDERR_FILENO)
            close(fds[1]);
        for (fd = 3; fd < 256; fd++)
            close(fd);
        shell_setup_env();
        argv[0] = "-sh";
        argv[1] = NULL;
        execve("/bin/sh", argv, environ);
        write(STDERR_FILENO, "/bin/sh: exec failed\n", 21);
        _exit(127);
    }
    close(fds[1]);
    g_shell_pid = (int)pid;
    g_shell_master = fds[0];
    g_shell_eof = 0;
    (void)setpgid((pid_t)pid, (pid_t)pid);
    pgrp = (int)pid;
    (void)ioctl(g_shell_master, TIOCSPGRP, &pgrp);
    return 0;
}

int shell_prompt(void)
{
    if (g_shell_master < 0)
    {
        if (shell_spawn() != 0)
        {
            (void)terminal_puts("terminal: failed to start /bin/sh\n");
            return -1;
        }
        return 0;
    }
    /* Reconnected to a new compositor window: ask the shell for a fresh prompt. */
    return shell_write_master("\n", 1);
}

int shell_reanchor(void)
{
    return 0;
}

int shell_child_fd(void)
{
    return g_shell_master;
}

static int shell_drain_output(void)
{
    for (;;)
    {
        ssize_t n = read(g_shell_master, g_cap, sizeof(g_cap));
        ssize_t k;

        if (n > 0)
        {
            if (terminal_batch_begin() != 0)
                return -1;
            for (k = 0; k < n; k++)
            {
                if (terminal_putc((char)g_cap[k]) != 0)
                {
                    (void)terminal_batch_end();
                    return -1;
                }
            }
            if (terminal_batch_end() != 0)
                return -1;
            continue;
        }
        if (n == 0)
        {
            g_shell_eof = 1;
            return 0;
        }
        if (errno == EINTR)
            continue;
        if (errno == EAGAIN)
            return 0;
        return -1;
    }
}

int shell_child_tick(void)
{
    if (g_shell_master < 0)
        return 0;
    if (shell_drain_output() != 0)
        return -1;
    if (g_shell_pid > 0)
    {
        int st = 0;
        pid_t r = waitpid((pid_t)g_shell_pid, &st, WNOHANG);

        if (r == g_shell_pid)
        {
            g_shell_pid = -1;
            g_shell_eof = 1;
        }
    }
    if (g_shell_eof)
    {
        (void)shell_drain_output();
        return 1;
    }
    return 0;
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
                g_shift = evs[i].value ? true : false;
                continue;
            }
            if (code == INPUT_KEY_LEFTCTRL ||
                code == INPUT_KEY_RIGHTCTRL)
            {
                g_ctrl = evs[i].value ? true : false;
                continue;
            }
            if (evs[i].value != INPUT_KEY_PRESS)
                continue;
            {
                char ch = input_key_to_ascii_shift((uint16_t)code,
                                                   g_shift ? 1 : 0);

                if (g_ctrl)
                {
                    if (ch >= 'a' && ch <= 'z')
                        ch = (char)(ch - 'a' + 1);
                    else if (ch >= 'A' && ch <= 'Z')
                        ch = (char)(ch - 'A' + 1);
                    else
                        continue;
                }
                if (ch == 0)
                    continue;
                if (shell_write_master(&ch, 1) != 0)
                    return -1;
            }
        }
        else if (evs[i].type == INPUT_EV_TEXT)
        {
            uint32_t cp = (uint32_t)evs[i].value;
            char tmp[4];
            unsigned long nb;

            if (cp < 0x20u || cp > 0x10FFFFu)
                continue;
            nb = input_utf8_encode(cp, tmp);
            if (shell_write_master(tmp, nb) != 0)
                return -1;
        }
        else if (evs[i].type == INPUT_EV_REL)
        {
            if (evs[i].code == INPUT_REL_WHEEL && evs[i].value != 0)
            {
                if (screen_scroll_by(-(int)evs[i].value *
                                     TERMINAL_WHEEL_LINES) != 0)
                    return -1;
            }
        }
    }
    return 0;
}
