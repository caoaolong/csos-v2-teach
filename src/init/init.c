#include <unistd.h>
#include <string.h>
#include <stdio.h>
#include <errno.h>

static long start_compositor()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"compositor", NULL};

        execve("/sbin/compositor", argv, NULL);

        log_failure("INIT", "execve compositor failed\n");
        exit(1);
    }

    log_success("INIT", "compositor started, pid=%ld\n", pid);
    return pid;
}

static long start_term()
{
    long pid = fork();

    if (pid < 0)
        return -1;

    if (pid == 0)
    {
        char *const argv[] = {"term", NULL};

        execve("/bin/term", argv, NULL);

        log_failure("INIT", "execve term failed\n");
        exit(1);
    }

    log_success("INIT", "term started, pid=%ld\n", pid);
    return pid;
}

int main()
{
    long compositor_pid = start_compositor();
    long term_pid = -1;

    for (;;)
    {
        int status;
        long pid = wait(&status);

        if (pid < 0)
        {
            if (errno == EINTR)
                continue;

            if (errno == ECHILD)
                break;

            continue;
        }

        if (status == 0)
            log_success("INIT", "reaped pid=%ld exit=%d\n", pid, status);
        else
            log_failure("INIT", "reaped pid=%ld exit=%d\n", pid, status);
        if (pid == compositor_pid)
        {
            if (status == 0)
            {
                log_success("INIT", "compositor exited cleanly, no respawn\n");
                compositor_pid = -1;
            }
            else
                compositor_pid = start_compositor();
        }
        if (pid == term_pid)
        {
            if (status == 0)
            {
                log_success("INIT", "term closed, no respawn\n");
                term_pid = -1;
            }
            else
                term_pid = start_term();
        }
    }
}
