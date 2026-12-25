#include <syslog.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static const char *g_syslog_ident = "csos";
static int g_syslog_option;
static int g_syslog_facility = LOG_USER;
static int g_syslog_mask = 0xff;

void openlog(const char *ident, int option, int facility)
{
    if (ident != NULL)
        g_syslog_ident = ident;
    g_syslog_option = option;
    g_syslog_facility = facility;
    (void)g_syslog_option;
}

void syslog(int priority, const char *format, ...)
{
    char buf[1024];
    va_list ap;
    int n;
    int off = 0;

    if (format == NULL)
        return;
    if ((g_syslog_mask & LOG_MASK(LOG_PRI(priority))) == 0)
        return;
    if (g_syslog_ident != NULL)
    {
        n = snprintf(buf, sizeof(buf), "%s: ", g_syslog_ident);
        if (n > 0)
            off = n < (int)sizeof(buf) ? n : (int)sizeof(buf) - 1;
    }
    va_start(ap, format);
    n = vsnprintf(buf + off, sizeof(buf) - (size_t)off, format, ap);
    va_end(ap);
    if (n < 0)
        return;
    off += n;
    if (off > (int)sizeof(buf) - 2)
        off = (int)sizeof(buf) - 2;
    buf[off++] = '\n';
    buf[off] = '\0';
    (void)write(STDERR_FILENO, buf, (size_t)off);
}

void closelog(void)
{
    g_syslog_ident = NULL;
}

int setlogmask(int mask)
{
    int old = g_syslog_mask;

    if (mask != 0)
        g_syslog_mask = mask;
    return old;
}
