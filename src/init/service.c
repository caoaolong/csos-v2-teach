/*
 * Service manager for CSOS init.
 *
 * Loads /etc/services/<name>.service (systemd-like INI subset), starts
 * enabled Type=simple services at boot, tracks their exit status in the init
 * reap loop and applies Restart=/RestartSec= policies with a simple
 * restart-burst limit.  CLI / dependency scheduling come in later phases.
 */
#include "service.h"
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <stdarg.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <dirent.h>
#include <time.h>
#include <signal.h>
#include <pwd.h>
#include <grp.h>
#include <sys/stat.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>

#define SVC_FILE_MAX 4096
#define SVC_ARG_MAX 24
#define SVC_ARG_BUF 256

#define SVC_STATE_DIR "/var/lib/service"
#define SVC_DISABLED_DIR "/var/lib/service/disabled"
#define SVC_ENABLED_DIR "/var/lib/service/enabled"

static service_unit_t g_services[SVC_MAX];
static int g_service_count;
static char g_filebuf[SVC_FILE_MAX];
static int g_svc_listen_fd = -1;
static int g_svc_client_fd = -1;

static int svc_ensure_dir(const char *path);
static int svc_ensure_marker_dirs(void);

static uint64_t svc_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0)
        return 0;
    return (uint64_t)ts.tv_sec * 1000ULL +
           (uint64_t)(ts.tv_nsec / 1000000L);
}

static int svc_is_space(char c)
{
    return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static char *svc_trim(char *s)
{
    char *end;

    while (*s != '\0' && svc_is_space(*s))
        s++;
    end = s + strlen(s);
    while (end > s && svc_is_space(end[-1]))
        end--;
    *end = '\0';
    return s;
}

static int svc_ends_with(const char *s, const char *suffix)
{
    size_t sl = strlen(s);
    size_t fl = strlen(suffix);

    return sl >= fl && strcmp(s + sl - fl, suffix) == 0;
}

static int svc_read_file(const char *path, char *buf, size_t cap)
{
    int fd = open(path, O_RDONLY);
    size_t len = 0;

    if (fd < 0)
        return -1;
    while (len + 1 < cap)
    {
        ssize_t n = read(fd, buf + len, cap - 1 - len);

        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            return -1;
        }
        if (n == 0)
            break;
        len += (size_t)n;
    }
    close(fd);
    buf[len] = '\0';
    return (int)len;
}

enum
{
    SVC_SEC_NONE = 0,
    SVC_SEC_UNIT,
    SVC_SEC_SERVICE,
    SVC_SEC_INSTALL
};

static int parse_on_off(const char *v, int *out)
{
    if (strcmp(v, "yes") == 0 || strcmp(v, "true") == 0 ||
        strcmp(v, "1") == 0 || strcmp(v, "on") == 0)
    {
        *out = 1;
        return 0;
    }
    if (strcmp(v, "no") == 0 || strcmp(v, "false") == 0 ||
        strcmp(v, "0") == 0 || strcmp(v, "off") == 0)
    {
        *out = 0;
        return 0;
    }
    return -1;
}

static void parse_std_path(const char *v, char *out, size_t cap)
{
    if (strcmp(v, "console") == 0 || strcmp(v, "inherit") == 0 ||
        strcmp(v, "journal") == 0)
    {
        out[0] = '\0';
    }
    else if (strncmp(v, "file:", 5) == 0)
    {
        strncpy(out, v + 5, cap - 1);
        out[cap - 1] = '\0';
    }
    else
    {
        strncpy(out, v, cap - 1);
        out[cap - 1] = '\0';
    }
}

static void parse_dep_list(const char *val,
                           char arr[][SVC_NAME_MAX], int *count,
                           const char *path, int lineno, const char *key)
{
    const char *p = val;

    while (*p != '\0')
    {
        char name[SVC_NAME_MAX];
        size_t n = 0;
        size_t nl;

        while (*p != '\0' && (svc_is_space(*p) || *p == ','))
            p++;
        if (*p == '\0')
            break;
        while (*p != '\0' && !svc_is_space(*p) && *p != ',')
        {
            if (n + 1 < sizeof(name))
                name[n++] = *p;
            p++;
        }
        name[n] = '\0';
        nl = strlen(name);
        if (nl > 8 && strcmp(name + nl - 8, ".service") == 0)
            name[nl - 8] = '\0';
        if (name[0] == '\0')
            continue;
        if (*count < SVC_DEP_MAX)
        {
            strncpy(arr[*count], name, SVC_NAME_MAX - 1);
            arr[*count][SVC_NAME_MAX - 1] = '\0';
            (*count)++;
        }
        else
        {
            log_failure("SVC", "%s:%d too many %s entries\n", path, lineno,
                        key);
        }
    }
}

static int parse_service_file(const char *path, const char *name,
                              service_unit_t *svc)
{
    int n;
    char *line;
    int section = SVC_SEC_NONE;
    int lineno = 0;

    memset(svc, 0, sizeof(*svc));
    strncpy(svc->name, name, sizeof(svc->name) - 1);
    svc->enabled = 1;
    svc->type = SVC_TYPE_SIMPLE;
    svc->restart = SVC_RESTART_NO;
    svc->restart_sec = 2;
    svc->state = SVC_STATE_STOPPED;
    svc->pid = -1;

    n = svc_read_file(path, g_filebuf, sizeof(g_filebuf));
    if (n < 0)
    {
        log_failure("SVC", "cannot read %s\n", path);
        return -1;
    }
    line = g_filebuf;
    while (*line != '\0')
    {
        char *next = strchr(line, '\n');
        char *s;
        char *eq;

        if (next != NULL)
        {
            *next = '\0';
            next++;
        }
        lineno++;
        /* strip optional CR at line end */
        {
            size_t ll = strlen(line);

            if (ll > 0 && line[ll - 1] == '\r')
                line[ll - 1] = '\0';
        }
        s = svc_trim(line);
        if (*s == '\0' || *s == '#' || *s == ';')
        {
            if (next == NULL)
                break;
            line = next;
            continue;
        }
        if (*s == '[')
        {
            char *rb = strchr(s, ']');

            if (rb == NULL)
            {
                log_failure("SVC", "%s:%d bad section\n", path, lineno);
                if (next == NULL)
                    break;
                line = next;
                continue;
            }
            *rb = '\0';
            s++;
            s = svc_trim(s);
            if (strcmp(s, "Unit") == 0)
                section = SVC_SEC_UNIT;
            else if (strcmp(s, "Service") == 0)
                section = SVC_SEC_SERVICE;
            else if (strcmp(s, "Install") == 0)
                section = SVC_SEC_INSTALL;
            else
            {
                log_failure("SVC", "%s:%d unknown section [%s]\n", path,
                            lineno, s);
                section = SVC_SEC_NONE;
            }
            if (next == NULL)
                break;
            line = next;
            continue;
        }
        eq = strchr(s, '=');
        if (eq == NULL)
        {
            log_failure("SVC", "%s:%d missing '='\n", path, lineno);
        }
        else
        {
            char *key;
            char *val;

            *eq = '\0';
            key = svc_trim(s);
            val = svc_trim(eq + 1);

            if (section == SVC_SEC_UNIT && strcmp(key, "Description") == 0)
            {
                strncpy(svc->description, val,
                        sizeof(svc->description) - 1);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "ExecStart") == 0)
            {
                strncpy(svc->exec_raw, val, sizeof(svc->exec_raw) - 1);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "WorkingDirectory") == 0)
            {
                strncpy(svc->cwd, val, sizeof(svc->cwd) - 1);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "Environment") == 0)
            {
                if (svc->nenv < SVC_ENV_MAX)
                {
                    strncpy(svc->env[svc->nenv], val,
                            sizeof(svc->env[0]) - 1);
                    svc->nenv++;
                }
                else
                {
                    log_failure("SVC",
                                "%s:%d too many Environment entries\n",
                                path, lineno);
                }
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "Type") == 0)
            {
                if (strcmp(val, "simple") == 0)
                    svc->type = SVC_TYPE_SIMPLE;
                else if (strcmp(val, "oneshot") == 0)
                    svc->type = SVC_TYPE_ONESHOT;
                else
                    log_failure("SVC", "%s:%d unknown Type=%s (using simple)\n",
                                path, lineno, val);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "Restart") == 0)
            {
                if (strcmp(val, "no") == 0)
                    svc->restart = SVC_RESTART_NO;
                else if (strcmp(val, "on-failure") == 0)
                    svc->restart = SVC_RESTART_ON_FAILURE;
                else if (strcmp(val, "always") == 0)
                    svc->restart = SVC_RESTART_ALWAYS;
                else
                    log_failure("SVC", "%s:%d unknown Restart=%s\n", path,
                                lineno, val);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "RestartSec") == 0)
            {
                long v = strtol(val, NULL, 10);

                if (v < 0)
                    v = 0;
                if (v > 3600)
                    v = 3600;
                svc->restart_sec = (int)v;
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "StandardOutput") == 0)
            {
                parse_std_path(val, svc->out_path, sizeof(svc->out_path));
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "StandardError") == 0)
            {
                parse_std_path(val, svc->err_path, sizeof(svc->err_path));
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "User") == 0)
            {
                strncpy(svc->user, val, sizeof(svc->user) - 1);
            }
            else if (section == SVC_SEC_SERVICE &&
                     strcmp(key, "Group") == 0)
            {
                strncpy(svc->group, val, sizeof(svc->group) - 1);
            }
            else if (section == SVC_SEC_UNIT &&
                     strcmp(key, "After") == 0)
            {
                parse_dep_list(val, svc->after, &svc->nafter, path, lineno,
                               "After");
            }
            else if (section == SVC_SEC_UNIT &&
                     strcmp(key, "Requires") == 0)
            {
                parse_dep_list(val, svc->requires, &svc->nrequires, path,
                               lineno, "Requires");
            }
            else if (section == SVC_SEC_UNIT &&
                     strcmp(key, "Wants") == 0)
            {
                parse_dep_list(val, svc->wants, &svc->nwants, path, lineno,
                               "Wants");
            }
            else if (section == SVC_SEC_INSTALL &&
                     strcmp(key, "Enabled") == 0)
            {
                int en = 1;

                if (parse_on_off(val, &en) == 0)
                    svc->enabled = en;
                else
                    log_failure("SVC", "%s:%d bad Enabled=%s\n", path,
                                lineno, val);
            }
            else
            {
                log_failure("SVC", "%s:%d unsupported key %s (ignored)\n",
                            path, lineno, key);
            }
        }
        if (next == NULL)
            break;
        line = next;
    }

    if (svc->exec_raw[0] == '\0')
    {
        log_failure("SVC", "%s: missing ExecStart (unit skipped)\n", path);
        return -1;
    }
    return 0;
}

static void sort_services_arr(service_unit_t *arr, int count)
{
    int i;

    for (i = 1; i < count; i++)
    {
        service_unit_t key = arr[i];
        int j = i - 1;

        while (j >= 0 && strcmp(arr[j].name, key.name) > 0)
        {
            arr[j + 1] = arr[j];
            j--;
        }
        arr[j + 1] = key;
    }
}

static int svc_marker_path(const char *dir, const char *name, char *out,
                           size_t cap)
{
    int n = snprintf(out, cap, "%s/%s", dir, name);

    return (n > 0 && (size_t)n < cap) ? 0 : -1;
}

static int svc_marker_exists(const char *dir, const char *name)
{
    char path[SVC_PATH_MAX];

    if (svc_marker_path(dir, name, path, sizeof(path)) != 0)
        return 0;
    return access(path, F_OK) == 0;
}

static int svc_ensure_dir(const char *path)
{
    if (mkdir(path, 0755) == 0 || errno == EEXIST)
        return 0;
    return -1;
}

static int svc_ensure_marker_dirs(void)
{
    if (svc_ensure_dir("/var/lib") != 0)
        return -1;
    if (svc_ensure_dir(SVC_STATE_DIR) != 0)
        return -1;
    if (svc_ensure_dir(SVC_DISABLED_DIR) != 0)
        return -1;
    if (svc_ensure_dir(SVC_ENABLED_DIR) != 0)
        return -1;
    return 0;
}

static int svc_marker_write(const char *dir, const char *name)
{
    char path[SVC_PATH_MAX];
    int fd;

    if (svc_marker_path(dir, name, path, sizeof(path)) != 0)
        return -1;
    fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (fd < 0)
        return -1;
    close(fd);
    return 0;
}

static void svc_marker_remove(const char *dir, const char *name)
{
    char path[SVC_PATH_MAX];

    if (svc_marker_path(dir, name, path, sizeof(path)) == 0)
        (void)unlink(path);
}

static service_unit_t *svc_find_by_name(const char *name, int *index_out)
{
    int i;

    for (i = 0; i < g_service_count; i++)
    {
        if (strcmp(g_services[i].name, name) == 0)
        {
            if (index_out != NULL)
                *index_out = i;
            return &g_services[i];
        }
    }
    return NULL;
}

static int load_dir_into(service_unit_t *arr, int cap)
{
    DIR *dir;
    struct dirent *de;
    int count = 0;

    dir = opendir(SVC_SERVICE_DIR);
    if (dir == NULL)
        return 0;
    while ((de = readdir(dir)) != NULL)
    {
        char path[SVC_PATH_MAX];
        char name[SVC_NAME_MAX];
        size_t nl;
        service_unit_t tmp;

        if (strcmp(de->d_name, ".") == 0 || strcmp(de->d_name, "..") == 0)
            continue;
        if (!svc_ends_with(de->d_name, ".service"))
            continue;
        if (count >= cap)
        {
            log_failure("SVC", "too many service units (max %d)\n", cap);
            break;
        }
        nl = strlen(de->d_name) - strlen(".service");
        if (nl >= sizeof(name))
            nl = sizeof(name) - 1;
        memcpy(name, de->d_name, nl);
        name[nl] = '\0';
        snprintf(path, sizeof(path), "%s/%s", SVC_SERVICE_DIR, de->d_name);
        if (parse_service_file(path, name, &tmp) == 0)
        {
            if (svc_marker_exists(SVC_DISABLED_DIR, name))
                tmp.enabled = 0;
            else if (svc_marker_exists(SVC_ENABLED_DIR, name))
                tmp.enabled = 1;
            arr[count++] = tmp;
        }
    }
    closedir(dir);
    sort_services_arr(arr, count);
    return count;
}

void service_init(void)
{
    memset(g_services, 0, sizeof(g_services));
    g_service_count = 0;
    g_svc_listen_fd = -1;
    g_svc_client_fd = -1;
    (void)svc_ensure_marker_dirs();
    (void)svc_ensure_dir("/var/log");
}

int service_load_all(void)
{
    int n;

    g_service_count = 0;
    {
        DIR *d = opendir(SVC_SERVICE_DIR);

        if (d == NULL)
        {
            log_success("SVC", "no service directory %s\n", SVC_SERVICE_DIR);
            return 0;
        }
        closedir(d);
    }
    n = load_dir_into(g_services, SVC_MAX);
    g_service_count = n;
    sort_services_arr(g_services, g_service_count);
    log_success("SVC", "loaded %d unit(s) from %s\n", g_service_count,
                SVC_SERVICE_DIR);
    return g_service_count;
}

static void svc_copy_runtime(service_unit_t *dst, const service_unit_t *src)
{
    dst->state = src->state;
    dst->pid = src->pid;
    dst->last_status = src->last_status;
    dst->start_ms = src->start_ms;
    dst->restart_at_ms = src->restart_at_ms;
    dst->stop_deadline_ms = src->stop_deadline_ms;
    dst->restart_window_ms = src->restart_window_ms;
    dst->restart_burst = src->restart_burst;
    dst->restart_count = src->restart_count;
    dst->stop_requested = src->stop_requested;
    dst->restart_after_stop = src->restart_after_stop;
}

static int service_reload(void)
{
    service_unit_t *old;
    int old_count = g_service_count;
    int new_count;
    int i;
    int out = 0;

    old = (service_unit_t *)malloc(sizeof(service_unit_t) * SVC_MAX);
    if (old == NULL)
    {
        log_failure("SVC", "reload: out of memory\n");
        return -1;
    }
    if (old_count > 0)
        memcpy(old, g_services, sizeof(service_unit_t) * (size_t)old_count);
    new_count = load_dir_into(g_services, SVC_MAX);
    for (i = 0; i < new_count; i++)
    {
        int j;

        for (j = 0; j < old_count; j++)
        {
            if (strcmp(g_services[i].name, old[j].name) == 0)
            {
                svc_copy_runtime(&g_services[i], &old[j]);
                break;
            }
        }
    }
    out = new_count;
    for (i = 0; i < old_count; i++)
    {
        int j;
        int found = 0;

        for (j = 0; j < new_count; j++)
        {
            if (strcmp(old[i].name, g_services[j].name) == 0)
            {
                found = 1;
                break;
            }
        }
        if (found)
            continue;
        if (old[i].state == SVC_STATE_RUNNING ||
            old[i].state == SVC_STATE_STOPPING ||
            old[i].state == SVC_STATE_RESTARTING)
        {
            if (out < SVC_MAX)
            {
                g_services[out++] = old[i];
                log_failure("SVC",
                            "unit %s removed while active, keeping instance\n",
                            old[i].name);
            }
        }
        else
        {
            log_success("SVC", "removed unit %s\n", old[i].name);
        }
    }
    free(old);
    g_service_count = out;
    sort_services_arr(g_services, g_service_count);
    log_success("SVC", "reloaded %d unit(s) from %s\n", g_service_count,
                SVC_SERVICE_DIR);
    return g_service_count;
}

static int service_set_enabled(const char *name, int enable)
{
    service_unit_t *svc = svc_find_by_name(name, NULL);

    if (svc == NULL)
        return -1;
    if (svc_ensure_marker_dirs() != 0)
    {
        log_failure("SVC", "cannot create marker directory\n");
        return -1;
    }
    if (enable)
    {
        svc_marker_remove(SVC_DISABLED_DIR, name);
        if (svc_marker_write(SVC_ENABLED_DIR, name) != 0)
            return -1;
        svc->enabled = 1;
        log_success("SVC", "enabled %s\n", name);
    }
    else
    {
        svc_marker_remove(SVC_ENABLED_DIR, name);
        if (svc_marker_write(SVC_DISABLED_DIR, name) != 0)
            return -1;
        svc->enabled = 0;
        log_success("SVC", "disabled %s\n", name);
    }
    return 0;
}

int service_count(void)
{
    return g_service_count;
}

service_unit_t *service_get(int index)
{
    if (index < 0 || index >= g_service_count)
        return NULL;
    return &g_services[index];
}

static int split_exec(const char *cmd, char *argv[], char *argbuf, size_t cap)
{
    size_t i = 0;
    size_t out = 0;
    int argc = 0;

    while (cmd[i] != '\0')
    {
        size_t start;

        while (cmd[i] != '\0' && (cmd[i] == ' ' || cmd[i] == '\t'))
            i++;
        if (cmd[i] == '\0')
            break;
        if (argc >= SVC_ARG_MAX - 1)
            return -1;
        start = out;
        while (cmd[i] != '\0' && cmd[i] != ' ' && cmd[i] != '\t')
        {
            char c = cmd[i];

            if (c == '\'')
            {
                i++;
                while (cmd[i] != '\0' && cmd[i] != '\'')
                {
                    if (out + 1 >= cap)
                        return -1;
                    argbuf[out++] = cmd[i++];
                }
                if (cmd[i] == '\'')
                    i++;
            }
            else if (c == '"')
            {
                i++;
                while (cmd[i] != '\0' && cmd[i] != '"')
                {
                    if (cmd[i] == '\\' && cmd[i + 1] != '\0' &&
                        (cmd[i + 1] == '"' || cmd[i + 1] == '\\'))
                        i++;
                    if (out + 1 >= cap)
                        return -1;
                    argbuf[out++] = cmd[i++];
                }
                if (cmd[i] == '"')
                    i++;
            }
            else if (c == '\\' && cmd[i + 1] != '\0')
            {
                i++;
                if (out + 1 >= cap)
                    return -1;
                argbuf[out++] = cmd[i++];
            }
            else
            {
                if (out + 1 >= cap)
                    return -1;
                argbuf[out++] = c;
                i++;
            }
        }
        if (out + 1 >= cap)
            return -1;
        argbuf[out++] = '\0';
        argv[argc++] = argbuf + start;
    }
    argv[argc] = NULL;
    return argc;
}

static int redirect_file(const char *path, int target_fd)
{
    int fd;

    if (path == NULL || path[0] == '\0')
        return 0;
    fd = open(path, O_WRONLY | O_CREAT | O_APPEND, 0644);
    if (fd < 0)
        return -1;
    if (fd != target_fd)
    {
        if (dup2(fd, target_fd) < 0)
        {
            close(fd);
            return -1;
        }
        close(fd);
    }
    return 0;
}

static void service_child_exec(service_unit_t *svc)
{
    int fd;
    int i;
    char *argv[SVC_ARG_MAX];
    char argbuf[SVC_ARG_BUF];
    int argc;

    (void)setpgid(0, 0);

    if (svc->out_path[0] != '\0')
    {
        if (redirect_file(svc->out_path, STDOUT_FILENO) != 0)
        {
            log_failure("SVC", "%s: cannot open stdout %s\n", svc->name,
                        svc->out_path);
            _exit(127);
        }
    }
    if (svc->err_path[0] != '\0')
    {
        if (redirect_file(svc->err_path, STDERR_FILENO) != 0)
        {
            log_failure("SVC", "%s: cannot open stderr %s\n", svc->name,
                        svc->err_path);
            _exit(127);
        }
    }

    /* default PATH, overridable by Environment=... below */
    setenv("PATH", "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", 0);
    for (i = 0; i < svc->nenv; i++)
    {
        char *eq = strchr(svc->env[i], '=');

        if (eq != NULL)
        {
            *eq = '\0';
            setenv(svc->env[i], eq + 1, 1);
            *eq = '=';
        }
    }
    if (svc->cwd[0] != '\0')
    {
        if (chdir(svc->cwd) != 0)
        {
            log_failure("SVC", "%s: chdir %s failed errno=%d\n", svc->name,
                        svc->cwd, errno);
            _exit(127);
        }
    }
    if (svc->user[0] != '\0' || svc->group[0] != '\0')
    {
        struct passwd *pw = NULL;
        struct group *gr = NULL;
        gid_t gid;

        if (svc->user[0] != '\0')
        {
            pw = getpwnam(svc->user);
            if (pw == NULL)
            {
                log_failure("SVC", "%s: unknown user %s\n", svc->name,
                            svc->user);
                _exit(127);
            }
        }
        if (svc->group[0] != '\0')
        {
            gr = getgrnam(svc->group);
            if (gr == NULL)
            {
                log_failure("SVC", "%s: unknown group %s\n", svc->name,
                            svc->group);
                _exit(127);
            }
        }
        gid = gr != NULL ? gr->gr_gid : (pw != NULL ? pw->pw_gid : getgid());
        if (pw != NULL)
        {
            (void)initgroups(pw->pw_name, gid);
            if (setgid(gid) != 0)
            {
                log_failure("SVC", "%s: setgid %u failed errno=%d\n",
                            svc->name, (unsigned)gid, errno);
                _exit(127);
            }
        }
        else if (gr != NULL)
        {
            if (setgid(gid) != 0)
            {
                log_failure("SVC", "%s: setgid %u failed errno=%d\n",
                            svc->name, (unsigned)gid, errno);
                _exit(127);
            }
        }
        if (pw != NULL && setuid(pw->pw_uid) != 0)
        {
            log_failure("SVC", "%s: setuid %u failed errno=%d\n", svc->name,
                        (unsigned)pw->pw_uid, errno);
            _exit(127);
        }
    }
    for (fd = 3; fd < 256; fd++)
        close(fd);

    argc = split_exec(svc->exec_raw, argv, argbuf, sizeof(argbuf));
    if (argc <= 0)
    {
        log_failure("SVC", "%s: empty/invalid ExecStart\n", svc->name);
        _exit(127);
    }
    execvp(argv[0], argv);
    log_failure("SVC", "%s: exec %s failed errno=%d\n", svc->name, argv[0],
                errno);
    _exit(127);
}

static int service_start_one(service_unit_t *svc)
{
    long pid;

    if (svc->pid > 0)
        return 0;
    if (svc->type != SVC_TYPE_SIMPLE)
    {
        log_failure("SVC", "%s: Type=oneshot not supported yet\n", svc->name);
        svc->state = SVC_STATE_FAILED;
        return -1;
    }
    pid = fork();
    if (pid < 0)
    {
        log_failure("SVC", "%s: fork failed\n", svc->name);
        svc->state = SVC_STATE_FAILED;
        return -1;
    }
    if (pid == 0)
        service_child_exec(svc);
    svc->pid = (pid_t)pid;
    svc->state = SVC_STATE_RUNNING;
    svc->start_ms = svc_now_ms();
    svc->restart_at_ms = 0;
    svc->stop_deadline_ms = 0;
    log_success("SVC", "start %s pid=%ld%s%s\n", svc->name, pid,
                svc->description[0] != '\0' ? " -- " : "",
                svc->description);
    return 0;
}

static int svc_index_of(const char *name)
{
    int i;

    for (i = 0; i < g_service_count; i++)
        if (strcmp(g_services[i].name, name) == 0)
            return i;
    return -1;
}

static int svc_dep_lists_contain(service_unit_t *svc, const char *dep)
{
    int i;

    for (i = 0; i < svc->nafter; i++)
        if (strcmp(svc->after[i], dep) == 0)
            return 1;
    for (i = 0; i < svc->nrequires; i++)
        if (strcmp(svc->requires[i], dep) == 0)
            return 1;
    for (i = 0; i < svc->nwants; i++)
        if (strcmp(svc->wants[i], dep) == 0)
            return 1;
    return 0;
}

static void svc_mark_wanted_deps(int idx, unsigned char *want, int *changed)
{
    service_unit_t *svc = &g_services[idx];
    int i;

    for (i = 0; i < svc->nrequires; i++)
    {
        int j = svc_index_of(svc->requires[i]);

        if (j >= 0 && j != idx && !want[j])
        {
            want[j] = 1;
            *changed = 1;
        }
    }
    for (i = 0; i < svc->nwants; i++)
    {
        int j = svc_index_of(svc->wants[i]);

        if (j >= 0 && j != idx && !want[j])
        {
            want[j] = 1;
            *changed = 1;
        }
    }
}

static int svc_requires_satisfied(service_unit_t *svc)
{
    int i;

    for (i = 0; i < svc->nrequires; i++)
    {
        int j = svc_index_of(svc->requires[i]);

        if (j < 0)
        {
            log_failure("SVC", "%s requires unknown unit %s\n", svc->name,
                        svc->requires[i]);
            return 0;
        }
        if (g_services[j].state != SVC_STATE_RUNNING ||
            g_services[j].pid <= 0)
        {
            log_failure("SVC", "%s requires %s which is not running\n",
                        svc->name, svc->requires[i]);
            return 0;
        }
    }
    return 1;
}

static void svc_check_wants(service_unit_t *svc)
{
    int i;

    for (i = 0; i < svc->nwants; i++)
    {
        int j = svc_index_of(svc->wants[i]);

        if (j < 0)
        {
            log_failure("SVC", "%s wants unknown unit %s (ignored)\n",
                        svc->name, svc->wants[i]);
        }
        else if (g_services[j].state == SVC_STATE_FAILED)
        {
            log_failure("SVC", "%s wants %s which failed (continuing)\n",
                        svc->name, svc->wants[i]);
        }
    }
}

int service_start_all(void)
{
    unsigned char want[SVC_MAX];
    unsigned char done[SVC_MAX];
    int order[SVC_MAX];
    int nwant = 0;
    int norder = 0;
    int i;
    int changed;
    int started = 0;

    memset(want, 0, sizeof(want));
    memset(done, 0, sizeof(done));
    for (i = 0; i < g_service_count; i++)
    {
        if (g_services[i].enabled)
        {
            want[i] = 1;
            nwant++;
        }
    }
    changed = 1;
    while (changed)
    {
        changed = 0;
        for (i = 0; i < g_service_count; i++)
        {
            if (want[i])
                svc_mark_wanted_deps(i, want, &changed);
        }
    }
    nwant = 0;
    for (i = 0; i < g_service_count; i++)
    {
        if (want[i])
            nwant++;
        else
            log_success("SVC", "skip disabled unit %s\n", g_services[i].name);
    }

    while (norder < nwant)
    {
        int picked = -1;

        for (i = 0; i < g_service_count; i++)
        {
            int blocked = 0;
            int j;

            if (!want[i] || done[i])
                continue;
            for (j = 0; j < g_service_count; j++)
            {
                if (!want[j] || done[j] || j == i)
                    continue;
                if (svc_dep_lists_contain(&g_services[i], g_services[j].name))
                {
                    blocked = 1;
                    break;
                }
            }
            if (!blocked)
            {
                picked = i;
                break;
            }
        }
        if (picked < 0)
        {
            for (i = 0; i < g_service_count; i++)
            {
                if (want[i] && !done[i])
                {
                    log_failure("SVC",
                                "dependency cycle involving %s\n",
                                g_services[i].name);
                    picked = i;
                    break;
                }
            }
        }
        if (picked < 0)
            break;
        order[norder++] = picked;
        done[picked] = 1;
    }

    for (i = 0; i < norder; i++)
    {
        service_unit_t *svc = &g_services[order[i]];

        if (!svc_requires_satisfied(svc))
        {
            svc->state = SVC_STATE_FAILED;
            svc->last_status = 1;
            continue;
        }
        svc_check_wants(svc);
        if (service_start_one(svc) == 0)
            started++;
    }
    return started;
}

static void service_schedule_restart(service_unit_t *svc, uint64_t now,
                                     int failed)
{
    uint64_t delay_ms;

    if (svc->restart_window_ms == 0 ||
        now < svc->restart_window_ms ||
        now - svc->restart_window_ms >= SVC_RESTART_WINDOW_MS)
    {
        svc->restart_window_ms = now;
        svc->restart_burst = 0;
    }
    if (svc->restart_burst >= SVC_RESTART_MAX_BURST)
    {
        svc->state = SVC_STATE_FAILED;
        svc->restart_at_ms = 0;
        log_failure("SVC",
                    "%s entered failed state after %d restarts in %llus\n",
                    svc->name, svc->restart_burst,
                    (unsigned long long)(SVC_RESTART_WINDOW_MS / 1000ULL));
        return;
    }
    svc->restart_burst++;
    svc->restart_count++;
    delay_ms = (uint64_t)svc->restart_sec * 1000ULL;
    svc->restart_at_ms = now + delay_ms;
    svc->state = SVC_STATE_RESTARTING;
    if (failed)
        log_failure("SVC",
                    "%s scheduled restart in %ds (attempt %d/%d)\n",
                    svc->name, svc->restart_sec, svc->restart_burst,
                    SVC_RESTART_MAX_BURST);
    else
        log_success("SVC",
                    "%s scheduled restart in %ds (attempt %d/%d)\n",
                    svc->name, svc->restart_sec, svc->restart_burst,
                    SVC_RESTART_MAX_BURST);
}

int service_on_child_exit(pid_t pid, int wait_status)
{
    int i;

    for (i = 0; i < g_service_count; i++)
    {
        service_unit_t *svc = &g_services[i];
        int code;
        int failed;
        int restart_allowed;
        uint64_t now;

        if (svc->pid != pid)
            continue;
        if (svc->state != SVC_STATE_RUNNING &&
            svc->state != SVC_STATE_STOPPING)
            continue;
        svc->pid = -1;
        svc->stop_deadline_ms = 0;
        if (WIFEXITED(wait_status))
        {
            code = WEXITSTATUS(wait_status);
            failed = code != 0;
            svc->last_status = code;
            if (code == 0)
                log_success("SVC", "%s exited status=0\n", svc->name);
            else
                log_failure("SVC", "%s exited status=%d\n", svc->name, code);
        }
        else if (WIFSIGNALED(wait_status))
        {
            int sig = WTERMSIG(wait_status);

            code = 128 + sig;
            failed = 1;
            svc->last_status = code;
            log_failure("SVC", "%s killed by signal %d\n", svc->name, sig);
        }
        else
        {
            code = 1;
            failed = 1;
            svc->last_status = wait_status;
            log_failure("SVC", "%s exited status=0x%x\n", svc->name,
                        wait_status);
        }

        if (svc->restart_after_stop)
        {
            svc->restart_after_stop = 0;
            svc->stop_requested = 0;
            svc->restart_at_ms = 0;
            svc->restart_burst = 0;
            svc->restart_window_ms = 0;
            log_success("SVC", "restart %s\n", svc->name);
            if (service_start_one(svc) != 0)
            {
                svc->state = SVC_STATE_FAILED;
                svc->restart_at_ms = 0;
            }
            return 1;
        }
        if (svc->stop_requested)
        {
            svc->stop_requested = 0;
            svc->state = SVC_STATE_STOPPED;
            svc->restart_at_ms = 0;
            log_success("SVC", "%s stopped\n", svc->name);
            return 1;
        }

        restart_allowed = 0;
        if (svc->restart == SVC_RESTART_ALWAYS)
            restart_allowed = 1;
        else if (svc->restart == SVC_RESTART_ON_FAILURE && failed)
            restart_allowed = 1;

        if (!restart_allowed)
        {
            svc->state = failed ? SVC_STATE_FAILED : SVC_STATE_STOPPED;
            svc->restart_at_ms = 0;
            return 1;
        }
        now = svc_now_ms();
        service_schedule_restart(svc, now, failed);
        return 1;
    }
    return 0;
}

int service_tick(void)
{
    int i;
    int busy = 0;

    for (i = 0; i < g_service_count; i++)
    {
        service_unit_t *svc = &g_services[i];
        uint64_t now = svc_now_ms();

        if (svc->state == SVC_STATE_STOPPING && svc->pid > 0 &&
            svc->stop_deadline_ms != 0 && now >= svc->stop_deadline_ms)
        {
            log_failure("SVC", "%s stop timeout, sending SIGKILL\n",
                        svc->name);
            if (kill(-svc->pid, SIGKILL) != 0)
                (void)kill(svc->pid, SIGKILL);
            svc->stop_deadline_ms = 0;
            busy = 1;
            continue;
        }
        if (svc->state != SVC_STATE_RESTARTING)
            continue;
        if (svc->restart_at_ms == 0)
            continue;
        if (now < svc->restart_at_ms)
            continue;
        log_success("SVC", "restart %s (attempt %d/%d)\n", svc->name,
                    svc->restart_burst, SVC_RESTART_MAX_BURST);
        if (service_start_one(svc) != 0)
        {
            svc->state = SVC_STATE_FAILED;
            svc->restart_at_ms = 0;
        }
        busy = 1;
    }
    return busy;
}

/* ------------------------------------------------------------------ */
/* control socket + CLI protocol                                      */
/* ------------------------------------------------------------------ */

static const char *svc_state_name(int state)
{
    switch (state)
    {
    case SVC_STATE_STOPPED:
        return "stopped";
    case SVC_STATE_RUNNING:
        return "running";
    case SVC_STATE_FAILED:
        return "failed";
    case SVC_STATE_RESTARTING:
        return "restarting";
    case SVC_STATE_STOPPING:
        return "stopping";
    default:
        return "unknown";
    }
}

static void svc_msg_add(char *buf, size_t cap, size_t *off, const char *fmt, ...)
{
    va_list ap;
    int n;

    if (*off >= cap)
        return;
    va_start(ap, fmt);
    n = vsnprintf(buf + *off, cap - *off, fmt, ap);
    va_end(ap);
    if (n < 0)
        return;
    if ((size_t)n >= cap - *off)
        *off = cap - 1;
    else
        *off += (size_t)n;
}

static void svc_strip_suffix(char *name)
{
    size_t nl = strlen(name);

    if (nl > 8 && strcmp(name + nl - 8, ".service") == 0)
        name[nl - 8] = '\0';
}

static int svc_start_manual(service_unit_t *svc)
{
    if (svc->state == SVC_STATE_RUNNING && svc->pid > 0)
        return 0;
    svc->stop_requested = 0;
    svc->restart_after_stop = 0;
    svc->restart_at_ms = 0;
    svc->restart_burst = 0;
    svc->restart_window_ms = 0;
    svc->state = SVC_STATE_STOPPED;
    return service_start_one(svc);
}

static void svc_handle_request(const service_req_t *req, service_resp_t *resp)
{
    char name[SVC_IPC_NAME_MAX];
    service_unit_t *svc;
    size_t off = 0;

    memset(resp, 0, sizeof(*resp));
    resp->magic = SVC_IPC_MAGIC;
    resp->version = SVC_IPC_VERSION;
    resp->status = -1;
    resp->state = -1;
    resp->pid = -1;

    memcpy(name, req->name, sizeof(name));
    name[sizeof(name) - 1] = '\0';
    svc_strip_suffix(name);

    if (req->magic != SVC_IPC_MAGIC || req->version != SVC_IPC_VERSION)
    {
        svc_msg_add(resp->msg, sizeof(resp->msg), &off, "bad request\n");
        return;
    }

    switch (req->op)
    {
    case SVC_OP_LIST:
        resp->status = 0;
        if (g_service_count == 0)
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "no services\n");
        for (int i = 0; i < g_service_count; i++)
        {
            service_unit_t *s = &g_services[i];

            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "%-16s %-10s pid=%-5d exit=%-3d restarts=%d  %s\n",
                        s->name, svc_state_name(s->state), (int)s->pid,
                        s->last_status, s->restart_count, s->description);
        }
        break;

    case SVC_OP_STATUS:
        svc = svc_find_by_name(name, NULL);
        if (svc == NULL)
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s not found\n", name);
            break;
        }
        resp->status = 0;
        resp->state = svc->state;
        resp->pid = (int)svc->pid;
        resp->exit_status = svc->last_status;
        resp->restart_count = (uint32_t)svc->restart_count;
        svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                    "service %s: state=%s pid=%d exit=%d restarts=%d\n",
                    svc->name, svc_state_name(svc->state), (int)svc->pid,
                    svc->last_status, svc->restart_count);
        if (svc->description[0] != '\0')
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "  description: %s\n", svc->description);
        break;

    case SVC_OP_START:
        svc = svc_find_by_name(name, NULL);
        if (svc == NULL)
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s not found\n", name);
            break;
        }
        if (svc->state == SVC_STATE_RUNNING && svc->pid > 0)
        {
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s already running pid=%d\n", svc->name,
                        (int)svc->pid);
            break;
        }
        if (svc_start_manual(svc) == 0)
        {
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "started %s pid=%d\n", svc->name, (int)svc->pid);
        }
        else
        {
            resp->state = svc->state;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "failed to start %s\n", svc->name);
        }
        break;

    case SVC_OP_STOP:
        svc = svc_find_by_name(name, NULL);
        if (svc == NULL)
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s not found\n", name);
            break;
        }
        if (svc->state == SVC_STATE_RUNNING && svc->pid > 0)
        {
            svc->stop_requested = 1;
            svc->restart_after_stop = 0;
            svc->restart_at_ms = 0;
            svc->state = SVC_STATE_STOPPING;
            svc->stop_deadline_ms = svc_now_ms() + SVC_STOP_TIMEOUT_MS;
            if (kill(-svc->pid, SIGTERM) != 0)
                (void)kill(svc->pid, SIGTERM);
            log_success("SVC", "stop %s pid=%d\n", svc->name, (int)svc->pid);
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "stopping %s pid=%d\n", svc->name, (int)svc->pid);
        }
        else if (svc->state == SVC_STATE_RESTARTING)
        {
            svc->restart_at_ms = 0;
            svc->restart_after_stop = 0;
            svc->state = SVC_STATE_STOPPED;
            resp->status = 0;
            resp->state = svc->state;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "cancelled pending restart of %s\n", svc->name);
        }
        else if (svc->state == SVC_STATE_STOPPING)
        {
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s is already stopping\n", svc->name);
        }
        else
        {
            resp->status = 0;
            resp->state = svc->state;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s is not running\n", svc->name);
        }
        break;

    case SVC_OP_RESTART:
        svc = svc_find_by_name(name, NULL);
        if (svc == NULL)
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s not found\n", name);
            break;
        }
        if (svc->state == SVC_STATE_RUNNING && svc->pid > 0)
        {
            svc->stop_requested = 1;
            svc->restart_after_stop = 1;
            svc->restart_at_ms = 0;
            svc->state = SVC_STATE_STOPPING;
            svc->stop_deadline_ms = svc_now_ms() + SVC_STOP_TIMEOUT_MS;
            if (kill(-svc->pid, SIGTERM) != 0)
                (void)kill(svc->pid, SIGTERM);
            log_success("SVC", "stop %s pid=%d for restart\n", svc->name,
                        (int)svc->pid);
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "restarting %s (stopping pid=%d)\n", svc->name,
                        (int)svc->pid);
        }
        else if (svc->state == SVC_STATE_STOPPING)
        {
            svc->restart_after_stop = 1;
            svc->stop_requested = 1;
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "restart queued after stop of %s\n", svc->name);
        }
        else
        {
            if (svc_start_manual(svc) == 0)
            {
                resp->status = 0;
                resp->state = svc->state;
                resp->pid = (int)svc->pid;
                svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                            "restarted %s pid=%d\n", svc->name,
                            (int)svc->pid);
            }
            else
            {
                resp->state = svc->state;
                svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                            "failed to restart %s\n", svc->name);
            }
        }
        break;

    case SVC_OP_RELOAD:
        if (service_reload() >= 0)
        {
            resp->status = 0;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "reloaded %d unit(s)\n", g_service_count);
        }
        else
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "reload failed\n");
        }
        break;

    case SVC_OP_ENABLE:
    case SVC_OP_DISABLE:
        svc = svc_find_by_name(name, NULL);
        if (svc == NULL)
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "service %s not found\n", name);
            break;
        }
        if (service_set_enabled(name, req->op == SVC_OP_ENABLE) == 0)
        {
            resp->status = 0;
            resp->state = svc->state;
            resp->pid = (int)svc->pid;
            svc_msg_add(resp->msg, sizeof(resp->msg), &off, "%s %s\n",
                        req->op == SVC_OP_ENABLE ? "enabled" : "disabled",
                        svc->name);
        }
        else
        {
            svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                        "failed to %s %s\n",
                        req->op == SVC_OP_ENABLE ? "enable" : "disable",
                        svc->name);
        }
        break;

    default:
        svc_msg_add(resp->msg, sizeof(resp->msg), &off,
                    "unsupported op %u\n", (unsigned)req->op);
        break;
    }
}

int service_ipc_init(void)
{
    struct sockaddr_un addr;
    int fd;

    if (g_svc_listen_fd >= 0)
        return 0;
    fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_NONBLOCK, 0);
    if (fd < 0)
    {
        log_failure("SVC", "control socket failed errno=%d\n", errno);
        return -1;
    }
    memset(&addr, 0, sizeof(addr));
    addr.sun_family = AF_UNIX;
    strncpy(addr.sun_path, SVC_SOCK, sizeof(addr.sun_path) - 1);
    if (bind(fd, (const struct sockaddr *)&addr, sizeof(addr)) != 0)
    {
        log_failure("SVC", "control bind %s failed errno=%d\n", SVC_SOCK,
                    errno);
        close(fd);
        return -1;
    }
    if (listen(fd, 4) != 0)
    {
        log_failure("SVC", "control listen failed errno=%d\n", errno);
        close(fd);
        return -1;
    }
    g_svc_listen_fd = fd;
    log_success("SVC", "control socket on %s\n", SVC_SOCK);
    return 0;
}

int service_poll(void)
{
    int busy = 0;

    if (g_svc_listen_fd >= 0)
    {
        for (;;)
        {
            int fd = accept(g_svc_listen_fd, NULL, NULL);

            if (fd < 0)
                break;
            if (g_svc_client_fd >= 0)
            {
                close(fd);
                continue;
            }
            g_svc_client_fd = fd;
            busy = 1;
        }
    }
    if (g_svc_client_fd >= 0)
    {
        service_req_t req;
        service_resp_t resp;
        long n = read(g_svc_client_fd, &req, sizeof(req));

        if (n < 0)
        {
            if (errno == EAGAIN || errno == EINTR)
                return busy;
            log_failure("SVC", "control read failed errno=%d\n", errno);
            close(g_svc_client_fd);
            g_svc_client_fd = -1;
            return 1;
        }
        if (n == 0)
        {
            close(g_svc_client_fd);
            g_svc_client_fd = -1;
            return 1;
        }
        if (n != (long)sizeof(req))
        {
            log_failure("SVC", "bad control request size=%ld\n", n);
            close(g_svc_client_fd);
            g_svc_client_fd = -1;
            return 1;
        }
        svc_handle_request(&req, &resp);
        {
            int tries;

            for (tries = 0; tries < 100; tries++)
            {
                long w = write(g_svc_client_fd, &resp, sizeof(resp));

                if (w == (long)sizeof(resp))
                    break;
                if (w < 0 && errno == EAGAIN)
                {
                    sleep(1);
                    continue;
                }
                log_failure("SVC", "control write failed n=%ld errno=%d\n", w,
                            errno);
                break;
            }
        }
        close(g_svc_client_fd);
        g_svc_client_fd = -1;
        busy = 1;
    }
    return busy;
}
