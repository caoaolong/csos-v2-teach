#include "unistd.h"
#include "stdlib.h"
#include "string.h"
#include "errno.h"
#include "stdio.h"

struct _FILE
{
    int fd;
    int mode; /* _IOFBF / _IOLBF / _IONBF */
    int eof;
    int error;
    int has_unget;
    unsigned char unget;
    size_t rpos;
    size_t rlen;
    size_t wlen;
    unsigned char buf[BUFSIZ];
    FILE *next; /* 动态打开的流链表，fflush(NULL) 用 */
    char tmp_path[L_tmpnam];
};

static FILE g_stdin = {.fd = 0, .mode = _IOLBF};
static FILE g_stdout = {.fd = 1, .mode = _IOLBF};
static FILE g_stderr = {.fd = 2, .mode = _IONBF};

FILE *stdin = &g_stdin;
FILE *stdout = &g_stdout;
FILE *stderr = &g_stderr;

static FILE *g_files;
static unsigned long g_tmp_seq;

static int file_raw_write(FILE *f, const unsigned char *p, size_t n)
{
    while (n > 0)
    {
        long w = write(f->fd, p, n);

        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            f->error = 1;
            return -1;
        }
        if (w == 0)
        {
            f->error = 1;
            return -1;
        }
        p += w;
        n -= (size_t)w;
    }
    return 0;
}

static int file_flush_out(FILE *f)
{
    size_t off = 0;

    if (f == NULL || f->fd < 0)
        return EOF;
    if (f->wlen == 0)
        return 0;
    while (off < f->wlen)
    {
        long w = write(f->fd, f->buf + off, f->wlen - off);

        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            f->error = 1;
            if (off > 0)
            {
                size_t i;
                size_t rem = f->wlen - off;

                for (i = 0; i < rem; i++)
                    f->buf[i] = f->buf[off + i];
                f->wlen = rem;
            }
            return EOF;
        }
        if (w == 0)
        {
            f->error = 1;
            return EOF;
        }
        off += (size_t)w;
    }
    f->wlen = 0;
    return 0;
}

static int file_putc_raw(FILE *f, unsigned char c)
{
    if (f == NULL || f->fd < 0)
        return EOF;
    if (f->mode == _IONBF)
    {
        if (file_raw_write(f, &c, 1) != 0)
            return EOF;
        return (int)c;
    }
    if (f->wlen == sizeof(f->buf) && file_flush_out(f) != 0)
        return EOF;
    f->buf[f->wlen++] = c;
    if (f->mode == _IOLBF && c == '\n' && file_flush_out(f) != 0)
        return EOF;
    return (int)c;
}

static int file_puts_raw(FILE *f, const char *s)
{
    if (f == NULL || s == NULL)
        return EOF;
    while (*s != '\0')
    {
        if (file_putc_raw(f, (unsigned char)*s++) == EOF)
            return EOF;
    }
    return 0;
}

static size_t file_unread(const FILE *f)
{
    return (f->rlen > f->rpos ? f->rlen - f->rpos : 0) +
           (f->has_unget ? 1u : 0u);
}

static void file_prepare_write(FILE *f)
{
    size_t unread = file_unread(f);

    if (unread > 0)
        (void)lseek(f->fd, -(long)unread, SEEK_CUR);
    f->rpos = 0;
    f->rlen = 0;
    f->has_unget = 0;
}

static int file_fill(FILE *f)
{
    long n;

    if (file_flush_out(f) != 0)
        return -1;
    f->rpos = 0;
    f->rlen = 0;
    for (;;)
    {
        errno = 0;
        n = read(f->fd, f->buf, sizeof(f->buf));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            f->error = 1;
            return -1;
        }
        break;
    }
    if (n == 0)
    {
        f->eof = 1;
        return 0;
    }
    f->rlen = (size_t)n;
    f->eof = 0;
    return 1;
}

int fflush(FILE *stream)
{
    if (stream == NULL)
    {
        FILE *f;
        int rc = 0;

        if (file_flush_out(stdout) != 0)
            rc = EOF;
        if (file_flush_out(stderr) != 0)
            rc = EOF;
        for (f = g_files; f != NULL; f = f->next)
        {
            if (file_flush_out(f) != 0)
                rc = EOF;
        }
        return rc;
    }
    if (stream->wlen > 0)
        return file_flush_out(stream);
    if (file_unread(stream) > 0)
    {
        size_t unread = file_unread(stream);

        if (lseek(stream->fd, -(long)unread, SEEK_CUR) < 0)
        {
            stream->error = 1;
            return EOF;
        }
        stream->rpos = 0;
        stream->rlen = 0;
        stream->has_unget = 0;
    }
    return 0;
}

static FILE *file_new(int fd)
{
    FILE *f = (FILE *)malloc(sizeof(*f));

    if (f == NULL)
        return NULL;
    memset(f, 0, sizeof(*f));
    f->fd = fd;
    f->mode = _IOFBF;
    f->next = g_files;
    g_files = f;
    return f;
}

FILE *fopen(const char *path, const char *mode)
{
    int flags;
    int plus = 0;
    const char *p;
    long fd;
    FILE *f;

    if (path == NULL || mode == NULL)
        return NULL;
    if (mode[0] == 'r')
        flags = O_RDONLY;
    else if (mode[0] == 'w')
        flags = O_WRONLY | O_CREAT | O_TRUNC;
    else if (mode[0] == 'a')
        flags = O_WRONLY | O_CREAT | O_APPEND;
    else
        return NULL;
    for (p = mode + 1; *p != '\0'; p++)
    {
        if (*p == '+')
            plus = 1;
        else if (*p != 'b')
            return NULL;
    }
    if (plus)
    {
        flags &= ~0x03;
        flags |= O_RDWR;
    }
    fd = open(path, flags);
    if (fd < 0)
        return NULL;
    f = file_new((int)fd);
    if (f == NULL)
    {
        close((int)fd);
        return NULL;
    }
    return f;
}

static int tmp_name(char *buf, size_t cap, unsigned long pid,
                    unsigned long seq)
{
    const char *pre = "/tmp/csos_";
    size_t n = 0;
    char num[32];
    int i = 0;

    while (*pre != '\0' && n + 1 < cap)
        buf[n++] = *pre++;
    if (pid == 0)
        num[i++] = '0';
    while (pid > 0 && i < (int)sizeof(num))
    {
        num[i++] = (char)('0' + pid % 10);
        pid /= 10;
    }
    while (i > 0 && n + 1 < cap)
        buf[n++] = num[--i];
    if (n + 1 < cap)
        buf[n++] = '_';
    i = 0;
    if (seq == 0)
        num[i++] = '0';
    while (seq > 0 && i < (int)sizeof(num))
    {
        num[i++] = (char)('0' + seq % 10);
        seq /= 10;
    }
    while (i > 0 && n + 1 < cap)
        buf[n++] = num[--i];
    buf[n] = '\0';
    return (int)n;
}

FILE *tmpfile(void)
{
    unsigned long pid = (unsigned long)getpid();
    int tries;

    for (tries = 0; tries < 32; tries++)
    {
        char name[L_tmpnam];
        csos_stat_t st;
        long fd;
        FILE *f;

        g_tmp_seq++;
        if (tmp_name(name, sizeof(name), pid, g_tmp_seq) >=
            (int)sizeof(name))
            return NULL;
        errno = 0;
        if (stat(name, &st) == 0)
            continue;
        fd = open(name, O_RDWR | O_CREAT | O_TRUNC);
        if (fd < 0)
            return NULL;
        f = file_new((int)fd);
        if (f == NULL)
        {
            close((int)fd);
            unlink(name);
            return NULL;
        }
        strncpy(f->tmp_path, name, sizeof(f->tmp_path) - 1);
        f->tmp_path[sizeof(f->tmp_path) - 1] = '\0';
        return f;
    }
    return NULL;
}

int fclose(FILE *stream)
{
    int rc = 0;
    int keep = 0;

    if (stream == NULL)
        return EOF;
    if (file_flush_out(stream) != 0)
        rc = EOF;
    if (stream->fd >= 0)
    {
        if (close(stream->fd) < 0)
            rc = EOF;
        stream->fd = -1;
    }
    if (stream->tmp_path[0] != '\0')
    {
        (void)unlink(stream->tmp_path);
        stream->tmp_path[0] = '\0';
    }
    if (stream == stdin || stream == stdout || stream == stderr)
    {
        keep = 1;
    }
    if (!keep)
    {
        FILE **pp = &g_files;

        while (*pp != NULL && *pp != stream)
            pp = &(*pp)->next;
        if (*pp == stream)
            *pp = stream->next;
        free(stream);
    }
    return rc;
}

int fgetc(FILE *stream)
{
    if (stream == NULL || stream->fd < 0)
        return EOF;
    if (stream->has_unget)
    {
        stream->has_unget = 0;
        return (int)stream->unget;
    }
    if (stream->rpos >= stream->rlen)
    {
        if (file_fill(stream) <= 0)
            return EOF;
    }
    stream->eof = 0;
    return (int)stream->buf[stream->rpos++];
}

int getc(FILE *stream)
{
    return fgetc(stream);
}

int getchar(void)
{
    return fgetc(stdin);
}

int ungetc(int c, FILE *stream)
{
    if (stream == NULL || c == EOF)
        return EOF;
    if (stream->rpos > 0)
    {
        stream->buf[--stream->rpos] = (unsigned char)c;
    }
    else
    {
        if (stream->has_unget)
            return EOF;
        stream->unget = (unsigned char)c;
        stream->has_unget = 1;
    }
    stream->eof = 0;
    return (int)(unsigned char)c;
}

size_t fread(void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    unsigned char *dst = (unsigned char *)ptr;
    size_t total;
    size_t got = 0;

    if (stream == NULL || ptr == NULL || size == 0 || nmemb == 0)
        return 0;
    if (size > (size_t)-1 / nmemb)
    {
        stream->error = 1;
        return 0;
    }
    total = size * nmemb;
    while (got < total)
    {
        int c = fgetc(stream);

        if (c == EOF)
            break;
        dst[got++] = (unsigned char)c;
    }
    return got / size;
}

size_t fwrite(const void *ptr, size_t size, size_t nmemb, FILE *stream)
{
    const unsigned char *src = (const unsigned char *)ptr;
    size_t total;
    size_t done = 0;

    if (stream == NULL || ptr == NULL || size == 0 || nmemb == 0)
        return 0;
    if (size > (size_t)-1 / nmemb)
    {
        stream->error = 1;
        return 0;
    }
    total = size * nmemb;
    file_prepare_write(stream);
    while (done < total)
    {
        if (file_putc_raw(stream, src[done]) == EOF)
            break;
        done++;
    }
    return done / size;
}

int fputc(int c, FILE *stream)
{
    if (stream == NULL)
        return EOF;
    file_prepare_write(stream);
    return file_putc_raw(stream, (unsigned char)c);
}

int putc(int c, FILE *stream)
{
    return fputc(c, stream);
}

int putchar(int c)
{
    return fputc(c, stdout);
}

char *fgets(char *s, int size, FILE *stream)
{
    int i = 0;

    if (s == NULL || size <= 0 || stream == NULL)
        return NULL;
    while (i < size - 1)
    {
        int c = fgetc(stream);

        if (c == EOF)
            break;
        s[i++] = (char)c;
        if (c == '\n')
            break;
    }
    if (i == 0)
        return NULL;
    s[i] = '\0';
    return s;
}

int fputs(const char *s, FILE *stream)
{
    if (stream == NULL || s == NULL)
        return EOF;
    file_prepare_write(stream);
    return file_puts_raw(stream, s);
}

int puts(const char *s)
{
    if (fputs(s, stdout) == EOF)
        return EOF;
    if (fputc('\n', stdout) == EOF)
        return EOF;
    return 0;
}

int fseek(FILE *stream, long offset, int whence)
{
    if (stream == NULL || stream->fd < 0)
        return -1;
    if (file_flush_out(stream) != 0)
        return -1;
    if (whence == SEEK_CUR)
        offset -= (long)file_unread(stream);
    stream->rpos = 0;
    stream->rlen = 0;
    stream->has_unget = 0;
    if (lseek(stream->fd, offset, whence) < 0)
    {
        stream->error = 1;
        return -1;
    }
    stream->eof = 0;
    return 0;
}

long ftell(FILE *stream)
{
    long pos;

    if (stream == NULL || stream->fd < 0)
        return -1;
    pos = lseek(stream->fd, 0, SEEK_CUR);
    if (pos < 0)
    {
        stream->error = 1;
        return -1;
    }
    return pos + (long)stream->wlen - (long)file_unread(stream);
}

void rewind(FILE *stream)
{
    if (stream != NULL)
    {
        (void)fseek(stream, 0, SEEK_SET);
        clearerr(stream);
    }
}

int feof(FILE *stream)
{
    return stream != NULL ? stream->eof : 0;
}

int ferror(FILE *stream)
{
    return stream != NULL ? stream->error : 0;
}

void clearerr(FILE *stream)
{
    if (stream != NULL)
    {
        stream->eof = 0;
        stream->error = 0;
    }
}

int fileno(FILE *stream)
{
    return stream != NULL ? stream->fd : -1;
}

int setvbuf(FILE *stream, char *buf, int mode, size_t size)
{
    (void)buf;
    (void)size;
    if (stream == NULL || (mode != _IOFBF && mode != _IOLBF && mode != _IONBF))
        return -1;
    if (file_flush_out(stream) != 0)
        return -1;
    stream->mode = mode;
    return 0;
}

static int fmt_uint(char *buf, unsigned long long v, int base, int upper)
{
    static const char dig_lo[] = "0123456789abcdef";
    static const char dig_hi[] = "0123456789ABCDEF";
    const char *dig = upper ? dig_hi : dig_lo;
    char rev[32];
    int n = 0;
    int i = 0;

    if (v == 0)
        rev[n++] = '0';
    while (v > 0 && n < 32)
    {
        rev[n++] = dig[v % (unsigned)base];
        v /= (unsigned)base;
    }
    while (n > 0)
        buf[i++] = rev[--n];
    buf[i] = '\0';
    return i;
}

int vfprintf(FILE *stream, const char *fmt, va_list ap)
{
    long total = 0;
    char tmp[32];
    int n;

    if (stream == NULL || fmt == NULL)
        return -1;
    file_prepare_write(stream);
    for (; *fmt != '\0'; fmt++)
    {
        if (*fmt != '%')
        {
            if (file_putc_raw(stream, (unsigned char)*fmt) == EOF)
                return EOF;
            total++;
            continue;
        }
        fmt++;
        {
            int longs = 0;

            while (*fmt == 'l')
            {
                longs++;
                fmt++;
            }
            switch (*fmt)
            {
            case '\0':
                goto done;
            case '%':
                if (file_putc_raw(stream, '%') == EOF)
                    return EOF;
                total++;
                break;
            case 'c':
            {
                char ch = (char)va_arg(ap, int);

                if (file_putc_raw(stream, (unsigned char)ch) == EOF)
                    return EOF;
                total++;
                break;
            }
            case 's':
            {
                const char *s = va_arg(ap, const char *);

                if (s == NULL)
                    s = "(null)";
                if (file_puts_raw(stream, s) != 0)
                    return EOF;
                total += (long)strlen(s);
                break;
            }
            case 'd':
            case 'i':
            {
                long long v;

                if (longs >= 2)
                    v = va_arg(ap, long long);
                else if (longs == 1)
                    v = va_arg(ap, long);
                else
                    v = va_arg(ap, int);
                if (v < 0)
                {
                    if (file_putc_raw(stream, '-') == EOF)
                        return EOF;
                    total++;
                    v = -v;
                }
                n = fmt_uint(tmp, (unsigned long long)v, 10, 0);
                if (n > 0 && file_puts_raw(stream, tmp) != 0)
                    return EOF;
                total += n;
                break;
            }
            case 'u':
            case 'x':
            case 'X':
            case 'o':
            case 'p':
            {
                unsigned long long v;
                int base = 10;
                int upper = 0;

                if (*fmt == 'x' || *fmt == 'p')
                    base = 16;
                else if (*fmt == 'X')
                {
                    base = 16;
                    upper = 1;
                }
                else if (*fmt == 'o')
                    base = 8;
                if (*fmt == 'p')
                    v = (unsigned long long)(unsigned long)va_arg(ap, void *);
                else if (longs >= 2)
                    v = va_arg(ap, unsigned long long);
                else if (longs == 1)
                    v = va_arg(ap, unsigned long);
                else
                    v = va_arg(ap, unsigned int);
                if (*fmt == 'p')
                {
                    if (file_puts_raw(stream, "0x") != 0)
                        return EOF;
                    total += 2;
                }
                n = fmt_uint(tmp, v, base, upper);
                for (int i = 0; i < n; i++)
                {
                    if (file_putc_raw(stream, (unsigned char)tmp[i]) == EOF)
                        return EOF;
                }
                total += n;
                break;
            }
            default:
                if (file_putc_raw(stream, '%') == EOF ||
                    file_putc_raw(stream, (unsigned char)*fmt) == EOF)
                    return EOF;
                total += 2;
                break;
            }
        }
    }
done:
    return (int)total;
}

int fprintf(FILE *stream, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vfprintf(stream, fmt, ap);
    va_end(ap);
    return r;
}

int vprintf(const char *fmt, va_list ap)
{
    int r = vfprintf(stdout, fmt, ap);

    if (r >= 0 && fflush(stdout) != 0)
        return -1;
    return r;
}

int printf(const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = vprintf(fmt, ap);
    va_end(ap);
    return r;
}

static int log_vstatus(int ok, const char *mod, const char *fmt, va_list ap)
{
    int n = 0;

    if (fputc('[', stdout) == EOF)
        return -1;
    if (fputs(ok ? "\x1b[32mSUCCESS\x1b[0m" : "\x1b[31mFAILURE\x1b[0m",
              stdout) == EOF)
        return -1;
    if (fputs("] ", stdout) == EOF)
        return -1;
    if (mod == NULL)
        mod = "?";
    while (mod[n] != '\0' && n < 31)
    {
        char c = mod[n];

        if (fputc((c >= 'a' && c <= 'z') ? (char)(c - ('a' - 'A')) : c,
                  stdout) == EOF)
            return -1;
        n++;
    }
    if (fputs(": ", stdout) == EOF)
        return -1;
    {
        int r = vfprintf(stdout, fmt, ap);

        if (r < 0)
            return -1;
        if (fflush(stdout) != 0)
            return -1;
        return r;
    }
}

int log_success(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = log_vstatus(1, mod, fmt, ap);
    va_end(ap);
    return r;
}

int log_failure(const char *mod, const char *fmt, ...)
{
    va_list ap;
    int r;

    va_start(ap, fmt);
    r = log_vstatus(0, mod, fmt, ap);
    va_end(ap);
    return r;
}
