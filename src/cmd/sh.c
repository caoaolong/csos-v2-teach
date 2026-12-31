/*
 * sh - minimal POSIX-like shell for CSOS
 *
 * Supports:
 *   - interactive and script modes, sh -c, script files
 *   - quoting, $VAR/${VAR}, $?, $$, $#, $0..$9, $@, $*
 *   - glob expansion (*, ?, [..])
 *   - ; && || | &, redirections < > >> 2> 2>> 2>&1
 *   - if/elif/else/fi, while/until/do/done, for/in/do/done, { }, ( )
 *   - functions name() { ...; }
 *   - builtins: : true false echo printf cd pwd exit export unset set
 *               read shift test [ exec sleep kill umask source . break
 *               continue return env
 */
#include <unistd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <dirent.h>
#include <pwd.h>
#include <sys/stat.h>
#include <sys/wait.h>

#define SH_MAX_POS 64
#define SH_MAX_FUNCS 64
#define SH_MAX_ARGS 256
#define SH_DEFAULT_PATH "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin"

typedef struct sbuf
{
    char *data;
    size_t len;
    size_t cap;
} sbuf_t;

static void *xmalloc(size_t n)
{
    return malloc(n == 0 ? 1 : n);
}

static char *xstrdup(const char *s)
{
    size_t n;
    char *p;

    if (s == NULL)
        return NULL;
    n = strlen(s);
    p = (char *)xmalloc(n + 1);
    if (p != NULL)
        memcpy(p, s, n + 1);
    return p;
}

static void sbuf_init(sbuf_t *b)
{
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static int sbuf_reserve(sbuf_t *b, size_t extra)
{
    size_t need = b->len + extra + 1;
    size_t ncap;
    char *np;

    if (need <= b->cap)
        return 0;
    ncap = b->cap ? b->cap : 64;
    while (ncap < need)
        ncap *= 2;
    np = (char *)realloc(b->data, ncap);
    if (np == NULL)
        return -1;
    b->data = np;
    b->cap = ncap;
    return 0;
}

static int sbuf_putn(sbuf_t *b, const char *s, size_t n)
{
    if (sbuf_reserve(b, n) != 0)
        return -1;
    if (n > 0)
        memcpy(b->data + b->len, s, n);
    b->len += n;
    b->data[b->len] = '\0';
    return 0;
}

static int sbuf_puts(sbuf_t *b, const char *s)
{
    return sbuf_putn(b, s, strlen(s));
}

static int sbuf_putc(sbuf_t *b, char c)
{
    return sbuf_putn(b, &c, 1);
}

static void sbuf_free(sbuf_t *b)
{
    free(b->data);
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
}

static char *sbuf_detach(sbuf_t *b)
{
    char *p;

    if (b->data == NULL)
        return xstrdup("");
    p = b->data;
    b->data = NULL;
    b->len = 0;
    b->cap = 0;
    return p;
}

#define SH_ESC_PLAIN 0
#define SH_ESC_ANSIC 1
#define SH_ESC_PROMPT 2

static int sh_hex_val(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    if (c >= 'A' && c <= 'F')
        return c - 'A' + 10;
    return -1;
}

static void sh_sbuf_put_utf8(sbuf_t *out, uint32_t cp)
{
    char b[4];
    unsigned long n;

    if (cp < 0x80u)
    {
        b[0] = (char)cp;
        n = 1;
    }
    else if (cp < 0x800u)
    {
        b[0] = (char)(0xC0u | (cp >> 6));
        b[1] = (char)(0x80u | (cp & 0x3Fu));
        n = 2;
    }
    else if (cp < 0x10000u)
    {
        b[0] = (char)(0xE0u | (cp >> 12));
        b[1] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[2] = (char)(0x80u | (cp & 0x3Fu));
        n = 3;
    }
    else
    {
        b[0] = (char)(0xF0u | (cp >> 18));
        b[1] = (char)(0x80u | ((cp >> 12) & 0x3Fu));
        b[2] = (char)(0x80u | ((cp >> 6) & 0x3Fu));
        b[3] = (char)(0x80u | (cp & 0x3Fu));
        n = 4;
    }
    sbuf_putn(out, b, n);
}

/* Append the expansion of one backslash escape.  *ip points to the
 * character immediately after the backslash and is advanced past the
 * consumed sequence.  *stop is set for \c in echo/printf format strings. */
static void sh_escape_append(const char *s, size_t *ip, sbuf_t *out,
                             int mode, int *stop)
{
    size_t i = *ip;
    char c = s[i];

    if (c == '\0')
    {
        sbuf_putc(out, '\\');
        *ip = i;
        return;
    }
    if (mode == SH_ESC_PROMPT)
    {
        if (c == '[' || c == ']')
        {
            *ip = i + 1;
            return;
        }
        if (c == '$')
        {
            sbuf_putc(out, geteuid() == 0 ? '#' : '$');
            *ip = i + 1;
            return;
        }
        if (c == 'u')
        {
            struct passwd *pw = getpwuid(getuid());
            const char *u = pw != NULL ? pw->pw_name : getenv("USER");

            sbuf_puts(out, u != NULL ? u : "root");
            *ip = i + 1;
            return;
        }
        if (c == 'h' || c == 'H')
        {
            char host[128];

            host[0] = '\0';
            (void)gethostname(host, sizeof(host) - 1);
            host[sizeof(host) - 1] = '\0';
            sbuf_puts(out, host[0] != '\0' ? host : "csos");
            *ip = i + 1;
            return;
        }
        if (c == 'w' || c == 'W')
        {
            char cwd[256];
            const char *p = ".";

            if (getcwd(cwd, sizeof(cwd)) != NULL)
                p = cwd;
            if (c == 'W')
            {
                const char *slash = strrchr(p, '/');

                if (slash != NULL && slash[1] != '\0')
                    p = slash + 1;
            }
            sbuf_puts(out, p);
            *ip = i + 1;
            return;
        }
    }
    switch (c)
    {
    case 'a':
        sbuf_putc(out, 7);
        *ip = i + 1;
        return;
    case 'b':
        sbuf_putc(out, '\b');
        *ip = i + 1;
        return;
    case 'e':
    case 'E':
        sbuf_putc(out, 0x1B);
        *ip = i + 1;
        return;
    case 'f':
        sbuf_putc(out, '\f');
        *ip = i + 1;
        return;
    case 'n':
        sbuf_putc(out, '\n');
        *ip = i + 1;
        return;
    case 'r':
        sbuf_putc(out, '\r');
        *ip = i + 1;
        return;
    case 't':
        sbuf_putc(out, '\t');
        *ip = i + 1;
        return;
    case 'v':
        sbuf_putc(out, '\v');
        *ip = i + 1;
        return;
    case '\\':
    case '\'':
    case '"':
    case '?':
        sbuf_putc(out, c);
        *ip = i + 1;
        return;
    case 'c':
        if (mode != SH_ESC_PROMPT && stop != NULL)
        {
            *stop = 1;
            *ip = i + 1;
            return;
        }
        break;
    case 'x':
    {
        int val = 0;
        int nd = 0;
        size_t j = i + 1;

        while (nd < 2)
        {
            int hv = sh_hex_val(s[j]);

            if (hv < 0)
                break;
            val = val * 16 + hv;
            j++;
            nd++;
        }
        if (nd > 0)
        {
            sbuf_putc(out, (char)val);
            *ip = j;
            return;
        }
        break;
    }
    case 'u':
    case 'U':
    {
        int maxd = c == 'u' ? 4 : 8;
        int nd = 0;
        uint32_t cp = 0;
        size_t j = i + 1;

        while (nd < maxd)
        {
            int hv = sh_hex_val(s[j]);

            if (hv < 0)
                break;
            cp = cp * 16u + (uint32_t)hv;
            j++;
            nd++;
        }
        if (nd > 0)
        {
            sh_sbuf_put_utf8(out, cp);
            *ip = j;
            return;
        }
        break;
    }
    default:
        break;
    }
    if (c >= '0' && c <= '7')
    {
        int val = 0;
        int nd = 0;
        size_t j = i;
        int maxd = c == '0' ? 3 : 3;

        if (c == '0')
            j++;
        while (nd < maxd && s[j] >= '0' && s[j] <= '7')
        {
            val = val * 8 + (s[j] - '0');
            j++;
            nd++;
        }
        sbuf_putc(out, (char)(val & 0xff));
        *ip = j;
        return;
    }
    if (mode == SH_ESC_PROMPT)
        sbuf_putc(out, c);
    else
    {
        sbuf_putc(out, '\\');
        sbuf_putc(out, c);
    }
    *ip = i + 1;
}

static void sh_write_all(int fd, const char *s, size_t n)
{
    size_t off = 0;

    while (off < n)
    {
        long w = write(fd, s + off, n - off);

        if (w < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (w == 0)
            break;
        off += (size_t)w;
    }
}

static void sh_puts_fd(int fd, const char *s)
{
    if (s != NULL)
        sh_write_all(fd, s, strlen(s));
}

static void sh_err(const char *prefix, const char *msg)
{
    const char *p = getenv("_SH_NAME");

    if (p == NULL || p[0] == '\0')
        p = "sh";
    sh_puts_fd(2, p);
    sh_puts_fd(2, ": ");
    if (prefix != NULL && prefix[0] != '\0')
    {
        sh_puts_fd(2, prefix);
        sh_puts_fd(2, ": ");
    }
    if (msg != NULL)
        sh_puts_fd(2, msg);
    sh_puts_fd(2, "\n");
}

static int sh_is_ident_start(char c)
{
    return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static int sh_is_ident(char c)
{
    return sh_is_ident_start(c) || (c >= '0' && c <= '9');
}

static int sh_is_word_ident(const char *s)
{
    size_t i;

    if (s == NULL || !sh_is_ident_start(s[0]))
        return 0;
    for (i = 1; s[i] != '\0'; i++)
        if (!sh_is_ident(s[i]))
            return 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* lexer                                                              */
/* ------------------------------------------------------------------ */

enum
{
    T_EOF = 0,
    T_NEWLINE,
    T_WORD,
    T_SEMI,
    T_AMP,
    T_AND,
    T_OR,
    T_PIPE,
    T_LPAREN,
    T_RPAREN,
    T_REDIR
};

enum
{
    R_IN = 1,
    R_OUT,
    R_APPEND,
    R_DUPIN,
    R_DUPOUT
};

typedef struct token
{
    int type;
    int quoted;
    int fd;
    int rkind;
    char *text;
} token_t;

typedef struct toklist
{
    token_t *v;
    int n;
    int cap;
    int err;
} toklist_t;

static int tok_push(toklist_t *tl, int type, char *text, int quoted,
                    int fd, int rkind)
{
    token_t *t;

    if (tl->n >= tl->cap)
    {
        int ncap = tl->cap ? tl->cap * 2 : 64;
        token_t *nv = (token_t *)realloc(tl->v, (size_t)ncap * sizeof(*nv));

        if (nv == NULL)
        {
            tl->err = 1;
            return -1;
        }
        tl->v = nv;
        tl->cap = ncap;
    }
    t = &tl->v[tl->n++];
    memset(t, 0, sizeof(*t));
    t->type = type;
    t->text = text;
    t->quoted = quoted;
    t->fd = fd;
    t->rkind = rkind;
    return 0;
}

static void tok_free_all(toklist_t *tl)
{
    int i;

    for (i = 0; i < tl->n; i++)
        free(tl->v[i].text);
    free(tl->v);
    tl->v = NULL;
    tl->n = tl->cap = 0;
}

static int lex_input(const char *src, toklist_t *out)
{
    size_t i = 0;
    size_t n = strlen(src);

    out->v = NULL;
    out->n = out->cap = 0;
    out->err = 0;

    while (i < n)
    {
        char c = src[i];

        if (c == ' ' || c == '\t' || c == '\r')
        {
            i++;
            continue;
        }
        if (c == '\n')
        {
            tok_push(out, T_NEWLINE, NULL, 0, 0, 0);
            i++;
            continue;
        }
        if (c == '#')
        {
            while (i < n && src[i] != '\n')
                i++;
            continue;
        }
        if (c == ';')
        {
            tok_push(out, T_SEMI, NULL, 0, 0, 0);
            i++;
            continue;
        }
        if (c == '&')
        {
            if (i + 1 < n && src[i + 1] == '&')
            {
                tok_push(out, T_AND, NULL, 0, 0, 0);
                i += 2;
            }
            else
            {
                tok_push(out, T_AMP, NULL, 0, 0, 0);
                i++;
            }
            continue;
        }
        if (c == '|')
        {
            if (i + 1 < n && src[i + 1] == '|')
            {
                tok_push(out, T_OR, NULL, 0, 0, 0);
                i += 2;
            }
            else
            {
                tok_push(out, T_PIPE, NULL, 0, 0, 0);
                i++;
            }
            continue;
        }
        if (c == '(')
        {
            tok_push(out, T_LPAREN, NULL, 0, 0, 0);
            i++;
            continue;
        }
        if (c == ')')
        {
            tok_push(out, T_RPAREN, NULL, 0, 0, 0);
            i++;
            continue;
        }
        if (c == '<' || c == '>')
        {
            int fd = c == '<' ? 0 : 1;
            int rkind;

            if (c == '<')
            {
                if (i + 1 < n && src[i + 1] == '&')
                {
                    rkind = R_DUPIN;
                    i += 2;
                }
                else
                {
                    rkind = R_IN;
                    i++;
                }
            }
            else
            {
                if (i + 1 < n && src[i + 1] == '>')
                {
                    rkind = R_APPEND;
                    i += 2;
                }
                else if (i + 1 < n && src[i + 1] == '&')
                {
                    rkind = R_DUPOUT;
                    i += 2;
                }
                else
                {
                    rkind = R_OUT;
                    i++;
                }
            }
            tok_push(out, T_REDIR, NULL, 0, fd, rkind);
            continue;
        }
        if (c >= '0' && c <= '9')
        {
            size_t j = i;
            int fd = 0;
            int is_redir = 0;

            while (j < n && src[j] >= '0' && src[j] <= '9')
            {
                fd = fd * 10 + (src[j] - '0');
                j++;
            }
            if (j < n && (src[j] == '<' || src[j] == '>'))
            {
                is_redir = 1;
            }
            if (is_redir)
            {
                int rkind;

                c = src[j];
                if (c == '<')
                {
                    if (j + 1 < n && src[j + 1] == '&')
                    {
                        rkind = R_DUPIN;
                        j += 2;
                    }
                    else
                    {
                        rkind = R_IN;
                        j++;
                    }
                }
                else
                {
                    if (j + 1 < n && src[j + 1] == '>')
                    {
                        rkind = R_APPEND;
                        j += 2;
                    }
                    else if (j + 1 < n && src[j + 1] == '&')
                    {
                        rkind = R_DUPOUT;
                        j += 2;
                    }
                    else
                    {
                        rkind = R_OUT;
                        j++;
                    }
                }
                tok_push(out, T_REDIR, NULL, 0, fd, rkind);
                i = j;
                continue;
            }
        }

        /* word */
        {
            size_t start = i;
            int quoted = 0;

            while (i < n)
            {
                c = src[i];
                if (c == ' ' || c == '\t' || c == '\r' || c == '\n' ||
                    c == ';' || c == '&' || c == '|' || c == '<' ||
                    c == '>' || c == '(' || c == ')')
                    break;
                if (c == '$' && i + 1 < n && src[i + 1] == '\'')
                {
                    quoted = 1;
                    i += 2;
                    while (i < n && src[i] != '\'')
                    {
                        if (src[i] == '\\' && i + 1 < n)
                            i += 2;
                        else
                            i++;
                    }
                    if (i >= n)
                    {
                        out->err = 1;
                        return -1;
                    }
                    i++;
                    continue;
                }
                if (c == '$' && i + 2 < n && src[i + 1] == '(' &&
                    src[i + 2] == '(')
                {
                    size_t j = i + 1;
                    int depth = 0;

                    while (j < n)
                    {
                        if (src[j] == '(')
                            depth++;
                        else if (src[j] == ')')
                        {
                            depth--;
                            if (depth == 0)
                            {
                                j++;
                                break;
                            }
                        }
                        j++;
                    }
                    if (depth != 0)
                    {
                        out->err = 1;
                        return -1;
                    }
                    i = j;
                    continue;
                }
                if (c == '\\')
                {
                    quoted = 1;
                    i++;
                    if (i < n)
                        i++;
                    continue;
                }
                if (c == '\'')
                {
                    quoted = 1;
                    i++;
                    while (i < n && src[i] != '\'')
                        i++;
                    if (i >= n)
                    {
                        out->err = 1;
                        return -1;
                    }
                    i++;
                    continue;
                }
                if (c == '"')
                {
                    quoted = 1;
                    i++;
                    while (i < n && src[i] != '"')
                    {
                        if (src[i] == '\\' && i + 1 < n)
                            i += 2;
                        else
                            i++;
                    }
                    if (i >= n)
                    {
                        out->err = 1;
                        return -1;
                    }
                    i++;
                    continue;
                }
                i++;
            }
            if (i == start)
            {
                /* should not happen */
                i++;
                continue;
            }
            {
                size_t wl = i - start;
                char *w = (char *)xmalloc(wl + 1);

                if (w == NULL)
                {
                    out->err = 1;
                    return -1;
                }
                memcpy(w, src + start, wl);
                w[wl] = '\0';
                tok_push(out, T_WORD, w, quoted, 0, 0);
            }
        }
    }
    tok_push(out, T_EOF, NULL, 0, 0, 0);
    return out->err ? -1 : 0;
}

/* ------------------------------------------------------------------ */
/* AST + parser                                                       */
/* ------------------------------------------------------------------ */

enum
{
    N_SIMPLE = 1,
    N_PIPE,
    N_AND,
    N_OR,
    N_SEQ,
    N_BG,
    N_IF,
    N_WHILE,
    N_FOR,
    N_GROUP,
    N_SUBSHELL,
    N_FUNC
};

typedef struct redir
{
    int fd;
    int kind;
    char *target; /* raw word */
    struct redir *next;
} redir_t;

typedef struct cmd cmd_t;

struct cmd
{
    int type;
    int op; /* negate / until / has_in */
    cmd_t *c1;
    cmd_t *c2;
    cmd_t *c3;
    cmd_t **items;
    int nitems;
    char **words;
    int nwords;
    redir_t *redirs;
    char *name;
};

typedef struct parser
{
    toklist_t *tl;
    int pos;
    int err;
    int need_more;
} parser_t;

static token_t *p_tok(parser_t *p)
{
    if (p->pos < p->tl->n)
        return &p->tl->v[p->pos];
    return &p->tl->v[p->tl->n - 1];
}

static int p_is_eof(parser_t *p)
{
    return p_tok(p)->type == T_EOF;
}

static int p_word_is(parser_t *p, const char *s)
{
    token_t *t = p_tok(p);

    return t->type == T_WORD && !t->quoted && t->text != NULL &&
           strcmp(t->text, s) == 0;
}

static void p_skip_newlines(parser_t *p)
{
    while (p_tok(p)->type == T_NEWLINE)
        p->pos++;
}

static cmd_t *cmd_new(int type)
{
    cmd_t *c = (cmd_t *)xmalloc(sizeof(*c));

    if (c != NULL)
        memset(c, 0, sizeof(*c));
    if (c != NULL)
        c->type = type;
    return c;
}

static int redir_append(redir_t **head, redir_t **tail, int fd, int kind,
                        char *target)
{
    redir_t *r = (redir_t *)xmalloc(sizeof(*r));

    if (r == NULL)
        return -1;
    r->fd = fd;
    r->kind = kind;
    r->target = target;
    r->next = NULL;
    if (*tail != NULL)
        (*tail)->next = r;
    else
        *head = r;
    *tail = r;
    return 0;
}

static cmd_t *parse_list(parser_t *p, const char *const *stops,
                         int stop_rparen);

static int p_at_stop(parser_t *p, const char *const *stops, int stop_rparen)
{
    int i;

    if (p_is_eof(p))
        return 1;
    if (stop_rparen && p_tok(p)->type == T_RPAREN)
        return 1;
    if (stops != NULL)
    {
        for (i = 0; stops[i] != NULL; i++)
            if (p_word_is(p, stops[i]))
                return 1;
    }
    return 0;
}

static int p_expect_word(parser_t *p, const char *kw)
{
    p_skip_newlines(p);
    if (p_word_is(p, kw))
    {
        p->pos++;
        return 0;
    }
    if (p_is_eof(p))
        p->need_more = 1;
    else
        p->err = 1;
    return -1;
}

static cmd_t *parse_simple(parser_t *p)
{
    cmd_t *n = cmd_new(N_SIMPLE);
    redir_t *rtail = NULL;
    int wcap = 0;

    if (n == NULL)
        return NULL;
    for (;;)
    {
        token_t *t = p_tok(p);

        if (t->type == T_REDIR)
        {
            int fd = t->fd;
            int kind = t->rkind;
            token_t *target;

            p->pos++;
            target = p_tok(p);
            if (target->type != T_WORD)
            {
                if (p_is_eof(p))
                    p->need_more = 1;
                else
                    p->err = 1;
                return NULL;
            }
            p->pos++;
            if (redir_append(&n->redirs, &rtail, fd, kind,
                             xstrdup(target->text)) != 0)
                return NULL;
            continue;
        }
        if (t->type != T_WORD)
            break;
        if (n->nwords >= SH_MAX_ARGS)
        {
            p->err = 1;
            return NULL;
        }
        if (n->nwords >= wcap)
        {
            int ncap = wcap ? wcap * 2 : 16;
            char **nv = (char **)realloc(n->words,
                                         (size_t)ncap * sizeof(char *));

            if (nv == NULL)
                return NULL;
            n->words = nv;
            wcap = ncap;
        }
        n->words[n->nwords++] = xstrdup(t->text);
        p->pos++;
    }
    if (n->nwords == 0 && n->redirs == NULL)
    {
        if (p_is_eof(p))
            p->need_more = 1;
        else
            p->err = 1;
        return NULL;
    }
    return n;
}

static cmd_t *parse_if_elif(parser_t *p);

static cmd_t *parse_if(parser_t *p)
{
    static const char *const stop_then[] = {"then", NULL};
    static const char *const stop_body[] = {"elif", "else", "fi", NULL};
    static const char *const stop_fi[] = {"fi", NULL};
    cmd_t *n = cmd_new(N_IF);

    if (n == NULL)
        return NULL;
    p->pos++; /* if */
    p_skip_newlines(p);
    n->c1 = parse_list(p, stop_then, 0);
    if (n->c1 == NULL)
        return NULL;
    if (p_expect_word(p, "then") != 0)
        return NULL;
    p_skip_newlines(p);
    n->c2 = parse_list(p, stop_body, 0);
    if (n->c2 == NULL)
        return NULL;
    if (p_word_is(p, "elif"))
    {
        cmd_t *elif_n = parse_if_elif(p);

        if (elif_n == NULL)
            return NULL;
        n->c3 = elif_n;
        return n;
    }
    if (p_word_is(p, "else"))
    {
        p->pos++;
        p_skip_newlines(p);
        n->c3 = parse_list(p, stop_fi, 0);
        if (n->c3 == NULL)
            return NULL;
    }
    if (p_expect_word(p, "fi") != 0)
        return NULL;
    return n;
}

/* structurally the same as an if without the leading 'if' keyword */
static cmd_t *parse_if_elif(parser_t *p)
{
    static const char *const stop_then[] = {"then", NULL};
    static const char *const stop_body[] = {"elif", "else", "fi", NULL};
    static const char *const stop_fi[] = {"fi", NULL};
    cmd_t *n = cmd_new(N_IF);

    if (n == NULL)
        return NULL;
    p->pos++; /* elif */
    p_skip_newlines(p);
    n->c1 = parse_list(p, stop_then, 0);
    if (n->c1 == NULL)
        return NULL;
    if (p_expect_word(p, "then") != 0)
        return NULL;
    p_skip_newlines(p);
    n->c2 = parse_list(p, stop_body, 0);
    if (n->c2 == NULL)
        return NULL;
    if (p_word_is(p, "elif"))
    {
        cmd_t *e = parse_if_elif(p);

        if (e == NULL)
            return NULL;
        n->c3 = e;
        return n;
    }
    if (p_word_is(p, "else"))
    {
        p->pos++;
        p_skip_newlines(p);
        n->c3 = parse_list(p, stop_fi, 0);
        if (n->c3 == NULL)
            return NULL;
    }
    if (p_expect_word(p, "fi") != 0)
        return NULL;
    return n;
}

static cmd_t *parse_while(parser_t *p)
{
    static const char *const stop_do[] = {"do", NULL};
    static const char *const stop_done[] = {"done", NULL};
    cmd_t *n = cmd_new(N_WHILE);
    int is_until = p_word_is(p, "until");

    if (n == NULL)
        return NULL;
    n->op = is_until;
    p->pos++;
    p_skip_newlines(p);
    n->c1 = parse_list(p, stop_do, 0);
    if (n->c1 == NULL)
        return NULL;
    if (p_expect_word(p, "do") != 0)
        return NULL;
    p_skip_newlines(p);
    n->c2 = parse_list(p, stop_done, 0);
    if (n->c2 == NULL)
        return NULL;
    if (p_expect_word(p, "done") != 0)
        return NULL;
    return n;
}

static cmd_t *parse_for(parser_t *p)
{
    static const char *const stop_do[] = {"do", NULL};
    static const char *const stop_done[] = {"done", NULL};
    cmd_t *n = cmd_new(N_FOR);
    token_t *name_tok;
    int wcap = 0;

    if (n == NULL)
        return NULL;
    p->pos++; /* for */
    p_skip_newlines(p);
    name_tok = p_tok(p);
    if (name_tok->type != T_WORD || !sh_is_word_ident(name_tok->text))
    {
        if (p_is_eof(p))
            p->need_more = 1;
        else
            p->err = 1;
        return NULL;
    }
    n->name = xstrdup(name_tok->text);
    p->pos++;
    p_skip_newlines(p);
    if (p_word_is(p, "in"))
    {
        p->pos++;
        n->op = 1;
        for (;;)
        {
            token_t *t = p_tok(p);

            if (t->type == T_WORD)
            {
                if (p_word_is(p, "do"))
                    break;
                if (n->nwords >= wcap)
                {
                    int ncap = wcap ? wcap * 2 : 8;
                    char **nv = (char **)realloc(
                        n->words, (size_t)ncap * sizeof(char *));

                    if (nv == NULL)
                        return NULL;
                    n->words = nv;
                    wcap = ncap;
                }
                n->words[n->nwords++] = xstrdup(t->text);
                p->pos++;
            }
            else
            {
                break;
            }
        }
        if (p_tok(p)->type == T_SEMI || p_tok(p)->type == T_NEWLINE)
        {
            while (p_tok(p)->type == T_SEMI ||
                   p_tok(p)->type == T_NEWLINE)
                p->pos++;
        }
    }
    else
    {
        if (p_tok(p)->type == T_SEMI || p_tok(p)->type == T_NEWLINE)
        {
            while (p_tok(p)->type == T_SEMI ||
                   p_tok(p)->type == T_NEWLINE)
                p->pos++;
        }
    }
    if (p_expect_word(p, "do") != 0)
        return NULL;
    p_skip_newlines(p);
    n->c1 = parse_list(p, stop_done, 0);
    if (n->c1 == NULL)
        return NULL;
    if (p_expect_word(p, "done") != 0)
        return NULL;
    return n;
}

static cmd_t *parse_command(parser_t *p)
{
    token_t *t = p_tok(p);

    if (p_word_is(p, "if"))
        return parse_if(p);
    if (p_word_is(p, "while") || p_word_is(p, "until"))
        return parse_while(p);
    if (p_word_is(p, "for"))
        return parse_for(p);
    if (p_word_is(p, "{"))
    {
        static const char *const stop_brace[] = {"}", NULL};
        cmd_t *n = cmd_new(N_GROUP);

        if (n == NULL)
            return NULL;
        p->pos++;
        p_skip_newlines(p);
        n->c1 = parse_list(p, stop_brace, 0);
        if (n->c1 == NULL)
            return NULL;
        if (p_expect_word(p, "}") != 0)
            return NULL;
        return n;
    }
    if (t->type == T_LPAREN)
    {
        cmd_t *n = cmd_new(N_SUBSHELL);

        if (n == NULL)
            return NULL;
        p->pos++;
        p_skip_newlines(p);
        n->c1 = parse_list(p, NULL, 1);
        if (n->c1 == NULL)
            return NULL;
        p_skip_newlines(p);
        if (p_tok(p)->type != T_RPAREN)
        {
            if (p_is_eof(p))
                p->need_more = 1;
            else
                p->err = 1;
            return NULL;
        }
        p->pos++;
        return n;
    }
    /* function definition: name() compound-command */
    if (t->type == T_WORD && !t->quoted && sh_is_word_ident(t->text) &&
        p->pos + 2 < p->tl->n &&
        p->tl->v[p->pos + 1].type == T_LPAREN &&
        p->tl->v[p->pos + 2].type == T_RPAREN)
    {
        cmd_t *n = cmd_new(N_FUNC);

        if (n == NULL)
            return NULL;
        n->name = xstrdup(t->text);
        p->pos += 3;
        p_skip_newlines(p);
        n->c1 = parse_command(p);
        return n;
    }
    return parse_simple(p);
}

static cmd_t *parse_pipeline(parser_t *p)
{
    cmd_t *pipe = cmd_new(N_PIPE);
    int cap = 0;
    int negate = 0;

    if (pipe == NULL)
        return NULL;
    if (p_word_is(p, "!"))
    {
        negate = 1;
        p->pos++;
    }
    for (;;)
    {
        cmd_t *c = parse_command(p);

        if (c == NULL)
            return NULL;
        if (pipe->nitems >= cap)
        {
            int ncap = cap ? cap * 2 : 4;
            cmd_t **nv = (cmd_t **)realloc(pipe->items,
                                           (size_t)ncap * sizeof(*nv));

            if (nv == NULL)
                return NULL;
            pipe->items = nv;
            cap = ncap;
        }
        pipe->items[pipe->nitems++] = c;
        if (p_tok(p)->type != T_PIPE)
            break;
        p->pos++;
        p_skip_newlines(p);
    }
    pipe->op = negate;
    return pipe;
}

static cmd_t *parse_and_or(parser_t *p)
{
    cmd_t *left = parse_pipeline(p);

    if (left == NULL)
        return NULL;
    for (;;)
    {
        int tt = p_tok(p)->type;
        int type;
        cmd_t *right;
        cmd_t *n;

        if (tt == T_AND)
            type = N_AND;
        else if (tt == T_OR)
            type = N_OR;
        else
            break;
        p->pos++;
        p_skip_newlines(p);
        right = parse_pipeline(p);
        if (right == NULL)
            return NULL;
        n = cmd_new(type);
        if (n == NULL)
            return NULL;
        n->c1 = left;
        n->c2 = right;
        left = n;
    }
    return left;
}

static cmd_t *parse_list(parser_t *p, const char *const *stops,
                         int stop_rparen)
{
    cmd_t *res = NULL;

    p_skip_newlines(p);
    while (!p->err && !p->need_more)
    {
        cmd_t *item;
        int sep = 0;

        if (p_at_stop(p, stops, stop_rparen))
            break;
        item = parse_and_or(p);
        if (item == NULL)
            break;
        if (p_tok(p)->type == T_AMP)
        {
            cmd_t *bg = cmd_new(N_BG);

            p->pos++;
            if (bg == NULL)
                return NULL;
            bg->c1 = item;
            item = bg;
            sep = 1;
        }
        else if (p_tok(p)->type == T_SEMI)
        {
            p->pos++;
            sep = 1;
        }
        else if (p_tok(p)->type == T_NEWLINE)
        {
            p_skip_newlines(p);
            sep = 1;
        }
        else if (p_at_stop(p, stops, stop_rparen))
        {
            sep = 0;
        }
        else
        {
            if (p_is_eof(p))
                p->need_more = 1;
            else
                p->err = 1;
            break;
        }
        if (res == NULL)
        {
            res = item;
        }
        else
        {
            cmd_t *seq = cmd_new(N_SEQ);

            if (seq == NULL)
                return NULL;
            seq->c1 = res;
            seq->c2 = item;
            res = seq;
        }
        if (!sep)
            break;
        p_skip_newlines(p);
        if (p_at_stop(p, stops, stop_rparen))
            break;
    }
    if (res == NULL && !p->err && !p->need_more)
    {
        if (p_is_eof(p))
            p->need_more = 1;
        else
            p->err = 1;
    }
    return res;
}

static cmd_t *parse_script(const char *src, toklist_t *tl, parser_t *p)
{
    cmd_t *root;

    if (lex_input(src, tl) != 0)
    {
        p->tl = tl;
        p->pos = 0;
        p->err = 1;
        p->need_more = 0;
        return NULL;
    }
    p->tl = tl;
    p->pos = 0;
    p->err = 0;
    p->need_more = 0;
    root = parse_list(p, NULL, 0);
    if (!p->err && !p->need_more && !p_is_eof(p))
        p->err = 1;
    return root;
}

/* ------------------------------------------------------------------ */
/* shell state + expansion                                            */
/* ------------------------------------------------------------------ */

typedef struct func_def
{
    char *name;
    cmd_t *body;
} func_def_t;

static const char *g_argv0 = "sh";
static char *g_pos[SH_MAX_POS];
static int g_npos;
static int g_last_status;
static int g_exit_flag;
static int g_exit_code;
static int g_return_flag;
static int g_return_code;
static int g_break_count;
static int g_continue_count;
static pid_t g_last_bg = -1;
static func_def_t g_funcs[SH_MAX_FUNCS];
static int g_nfuncs;
static volatile int g_sigint_received;

static void sh_sigint_handler(int sig)
{
    (void)sig;
    g_sigint_received = 1;
}

static void set_status(int s)
{
    g_last_status = s & 0xff;
}

static int var_is_special(const char *name)
{
    return strcmp(name, "?") == 0 || strcmp(name, "$") == 0 ||
           strcmp(name, "#") == 0 || strcmp(name, "@") == 0 ||
           strcmp(name, "*") == 0 || (name[0] >= '0' && name[0] <= '9' &&
                                       name[1] == '\0');
}

static const char *get_pos(int i)
{
    if (i < 0 || i >= g_npos)
        return "";
    return g_pos[i] != NULL ? g_pos[i] : "";
}

static const char *lookup_var(const char *name)
{
    if (strcmp(name, "?") == 0)
    {
        static char sb[16];

        snprintf(sb, sizeof(sb), "%d", g_last_status);
        return sb;
    }
    if (strcmp(name, "$") == 0)
    {
        static char sb[32];

        snprintf(sb, sizeof(sb), "%d", (int)getpid());
        return sb;
    }
    if (strcmp(name, "#") == 0)
    {
        static char sb[16];

        snprintf(sb, sizeof(sb), "%d", g_npos);
        return sb;
    }
    if (strcmp(name, "0") == 0)
        return g_argv0;
    if (strcmp(name, "@") == 0 || strcmp(name, "*") == 0)
    {
        static sbuf_t sb;
        int i;

        static int init = 0;

        if (!init)
        {
            sbuf_init(&sb);
            init = 1;
        }
        sb.len = 0;
        if (sb.data != NULL)
            sb.data[0] = '\0';
        for (i = 0; i < g_npos; i++)
        {
            if (i > 0)
                sbuf_putc(&sb, ' ');
            sbuf_puts(&sb, g_pos[i]);
        }
        return sb.data != NULL ? sb.data : "";
    }
    if (name[0] >= '0' && name[0] <= '9')
        return get_pos(name[0] - '0' - 1);
    {
        const char *v = getenv(name);

        return v != NULL ? v : "";
    }
}

typedef struct arith_parser
{
    const char *s;
    size_t len;
    size_t pos;
    int err;
} arith_parser_t;

static long arith_expr(arith_parser_t *ap);

static void arith_skip_ws(arith_parser_t *ap)
{
    while (ap->pos < ap->len &&
           (ap->s[ap->pos] == ' ' || ap->s[ap->pos] == '\t' ||
            ap->s[ap->pos] == '\n' || ap->s[ap->pos] == '\r'))
        ap->pos++;
}

static long arith_factor(arith_parser_t *ap)
{
    arith_skip_ws(ap);
    if (ap->pos >= ap->len)
    {
        ap->err = 1;
        return 0;
    }
    if (ap->s[ap->pos] == '(')
    {
        long v;

        ap->pos++;
        v = arith_expr(ap);
        arith_skip_ws(ap);
        if (ap->pos >= ap->len || ap->s[ap->pos] != ')')
        {
            ap->err = 1;
            return 0;
        }
        ap->pos++;
        return v;
    }
    if (ap->s[ap->pos] == '+')
    {
        ap->pos++;
        return arith_factor(ap);
    }
    if (ap->s[ap->pos] == '-')
    {
        ap->pos++;
        return -arith_factor(ap);
    }
    if (ap->s[ap->pos] == '~')
    {
        ap->pos++;
        return ~arith_factor(ap);
    }
    if (ap->s[ap->pos] == '!')
    {
        ap->pos++;
        return !arith_factor(ap);
    }
    if ((ap->s[ap->pos] >= '0' && ap->s[ap->pos] <= '9'))
    {
        long v = 0;
        int base = 10;

        if (ap->s[ap->pos] == '0' &&
            (ap->s[ap->pos + 1] == 'x' || ap->s[ap->pos + 1] == 'X'))
        {
            base = 16;
            ap->pos += 2;
        }
        while (ap->pos < ap->len)
        {
            char c = ap->s[ap->pos];
            int d = -1;

            if (c >= '0' && c <= '9')
                d = c - '0';
            else if (base == 16 && c >= 'a' && c <= 'f')
                d = c - 'a' + 10;
            else if (base == 16 && c >= 'A' && c <= 'F')
                d = c - 'A' + 10;
            if (d < 0 || d >= base)
                break;
            v = v * base + d;
            ap->pos++;
        }
        return v;
    }
    if (sh_is_ident_start(ap->s[ap->pos]) || ap->s[ap->pos] == '$')
    {
        char name[128];
        size_t nl = 0;
        const char *v;

        if (ap->s[ap->pos] == '$')
            ap->pos++;
        while (ap->pos < ap->len && sh_is_ident(ap->s[ap->pos]) &&
               nl + 1 < sizeof(name))
            name[nl++] = ap->s[ap->pos++];
        name[nl] = '\0';
        if (nl == 0)
        {
            ap->err = 1;
            return 0;
        }
        v = lookup_var(name);
        if (v == NULL || v[0] == '\0')
            return 0;
        {
            char *end = NULL;
            long r = strtol(v, &end, 0);

            if (end == v)
                return 0;
            return r;
        }
    }
    ap->err = 1;
    return 0;
}

static long arith_term(arith_parser_t *ap)
{
    long v = arith_factor(ap);

    for (;;)
    {
        char c;

        arith_skip_ws(ap);
        if (ap->pos >= ap->len)
            break;
        c = ap->s[ap->pos];
        if (c == '*' || c == '/' || c == '%')
        {
            long r;

            ap->pos++;
            r = arith_factor(ap);
            if (c == '*')
                v = v * r;
            else if (c == '/')
            {
                if (r == 0)
                {
                    ap->err = 1;
                    return 0;
                }
                v = v / r;
            }
            else
            {
                if (r == 0)
                {
                    ap->err = 1;
                    return 0;
                }
                v = v % r;
            }
        }
        else
        {
            break;
        }
    }
    return v;
}

static long arith_expr(arith_parser_t *ap)
{
    long v = arith_term(ap);

    for (;;)
    {
        char c;

        arith_skip_ws(ap);
        if (ap->pos >= ap->len)
            break;
        c = ap->s[ap->pos];
        if (c == '+' || c == '-')
        {
            long r;

            ap->pos++;
            r = arith_term(ap);
            v = c == '+' ? v + r : v - r;
        }
        else
        {
            break;
        }
    }
    return v;
}

static int expand_dollar(const char *raw, size_t *ip, sbuf_t *out)
{
    size_t i = *ip;
    const char *val;
    char name[128];
    size_t nl = 0;

    if (raw[i] == '(' && raw[i + 1] == '(')
    {
        size_t start = i + 2;
        size_t j = i;
        int depth = 0;
        arith_parser_t ap;
        long v;
        char num[64];

        while (raw[j] != '\0')
        {
            if (raw[j] == '(')
                depth++;
            else if (raw[j] == ')')
            {
                depth--;
                if (depth == 0)
                    break;
            }
            j++;
        }
        if (raw[j] == '\0')
            return -1;
        if (j < start || j - start < 1)
            return -1;
        ap.s = raw + start;
        ap.len = j - 1 - start + 1;
        /* j is the first of the final "))"; expression ends before j-1 */
        ap.len = (j - 1) - start;
        ap.pos = 0;
        ap.err = 0;
        v = arith_expr(&ap);
        arith_skip_ws(&ap);
        if (ap.err || ap.pos != ap.len)
            v = 0;
        snprintf(num, sizeof(num), "%ld", v);
        sbuf_puts(out, num);
        *ip = j + 1;
        return 0;
    }
    if (raw[i] == '{')
    {
        size_t start;
        char op = 0;
        char word[256];
        size_t wl = 0;

        i++;
        start = i;
        while (raw[i] != '\0' && raw[i] != '}' && raw[i] != ':' &&
               raw[i] != '-' && raw[i] != '=' && raw[i] != '+')
            i++;
        nl = i - start;
        if (nl >= sizeof(name))
            nl = sizeof(name) - 1;
        memcpy(name, raw + start, nl);
        name[nl] = '\0';
        if (raw[i] == ':' && raw[i + 1] != '\0')
        {
            op = raw[i + 1];
            i += 2;
        }
        else if (raw[i] == '-' || raw[i] == '=' || raw[i] == '+')
        {
            op = raw[i];
            i++;
        }
        if (op != 0)
        {
            while (raw[i] != '\0' && raw[i] != '}')
            {
                if (wl + 1 < sizeof(word))
                    word[wl] = raw[i];
                wl++;
                i++;
            }
            if (wl >= sizeof(word))
                wl = sizeof(word) - 1;
            word[wl] = '\0';
        }
        if (raw[i] != '}')
            return -1;
        i++;
        val = lookup_var(name);
        if (op == '-')
        {
            if (val[0] == '\0')
                val = word;
        }
        else if (op == '=')
        {
            if (val[0] == '\0')
            {
                val = word;
                if (sh_is_word_ident(name))
                    setenv(name, val, 1);
            }
        }
        else if (op == '+')
        {
            val = val[0] != '\0' ? word : "";
        }
    }
    else if (sh_is_ident_start(raw[i]))
    {
        size_t start = i;

        while (sh_is_ident(raw[i]))
            i++;
        nl = i - start;
        if (nl >= sizeof(name))
            nl = sizeof(name) - 1;
        memcpy(name, raw + start, nl);
        name[nl] = '\0';
        val = lookup_var(name);
    }
    else if (raw[i] == '?' || raw[i] == '$' || raw[i] == '#' ||
             raw[i] == '@' || raw[i] == '*' ||
             (raw[i] >= '0' && raw[i] <= '9'))
    {
        name[0] = raw[i++];
        name[1] = '\0';
        val = lookup_var(name);
    }
    else
    {
        sbuf_putc(out, '$');
        *ip = i;
        return 0;
    }
    sbuf_puts(out, val != NULL ? val : "");
    *ip = i;
    return 0;
}

/* Expand a raw word to a string.  Returns 1 if the resulting field should
 * be kept, 0 if empty/unquoted (field should disappear), -1 on error. */
static int expand_word(const char *raw, sbuf_t *out, int *had_quote)
{
    size_t i = 0;
    int q = 0;

    sbuf_init(out);
    while (raw[i] != '\0')
    {
        char c = raw[i];

        if (c == '\\')
        {
            i++;
            if (raw[i] != '\0')
            {
                sbuf_putc(out, raw[i]);
                i++;
            }
            q = 1;
            continue;
        }
        if (c == '\'')
        {
            q = 1;
            i++;
            while (raw[i] != '\0' && raw[i] != '\'')
            {
                sbuf_putc(out, raw[i]);
                i++;
            }
            if (raw[i] != '\'')
            {
                sbuf_free(out);
                return -1;
            }
            i++;
            continue;
        }
        if (c == '"')
        {
            q = 1;
            i++;
            while (raw[i] != '\0' && raw[i] != '"')
            {
                if (raw[i] == '\\' && raw[i + 1] != '\0')
                {
                    char nxt = raw[i + 1];

                    if (nxt == '"' || nxt == '\\' || nxt == '$')
                    {
                        sbuf_putc(out, nxt);
                        i += 2;
                    }
                    else if (nxt == '\n')
                    {
                        i += 2;
                    }
                    else
                    {
                        sbuf_putc(out, '\\');
                        i++;
                    }
                }
                else if (raw[i] == '$')
                {
                    i++;
                    if (expand_dollar(raw, &i, out) != 0)
                    {
                        sbuf_free(out);
                        return -1;
                    }
                }
                else
                {
                    sbuf_putc(out, raw[i]);
                    i++;
                }
            }
            if (raw[i] != '"')
            {
                sbuf_free(out);
                return -1;
            }
            i++;
            continue;
        }
        if (c == '$' && raw[i + 1] == '\'')
        {
            q = 1;
            i += 2;
            while (raw[i] != '\0' && raw[i] != '\'')
            {
                if (raw[i] == '\\')
                {
                    i++;
                    sh_escape_append(raw, &i, out, SH_ESC_ANSIC, NULL);
                }
                else
                {
                    sbuf_putc(out, raw[i]);
                    i++;
                }
            }
            if (raw[i] != '\'')
            {
                sbuf_free(out);
                return -1;
            }
            i++;
            continue;
        }
        if (c == '$')
        {
            i++;
            if (expand_dollar(raw, &i, out) != 0)
            {
                sbuf_free(out);
                return -1;
            }
            continue;
        }
        sbuf_putc(out, c);
        i++;
    }
    if (out->data == NULL)
        sbuf_puts(out, "");
    if (had_quote != NULL)
        *had_quote = q;
    if (q || out->len > 0)
        return 1;
    return 0;
}

/* ---------------- glob ---------------- */

static int glob_match(const char *p, const char *s)
{
    while (*p != '\0')
    {
        if (*p == '*')
        {
            while (*p == '*')
                p++;
            if (*p == '\0')
                return 1;
            while (*s != '\0')
            {
                if (glob_match(p, s))
                    return 1;
                s++;
            }
            return 0;
        }
        if (*p == '?')
        {
            if (*s == '\0')
                return 0;
            p++;
            s++;
            continue;
        }
        if (*p == '[')
        {
            const char *q = p + 1;
            int neg = 0;
            int matched = 0;

            if (*q == '!' || *q == '^')
            {
                neg = 1;
                q++;
            }
            while (*q != '\0' && *q != ']')
            {
                if (q[1] == '-' && q[2] != '\0' && q[2] != ']')
                {
                    if ((unsigned char)*s >= (unsigned char)q[0] &&
                        (unsigned char)*s <= (unsigned char)q[2])
                        matched = 1;
                    q += 3;
                }
                else
                {
                    if (*s == *q)
                        matched = 1;
                    q++;
                }
            }
            if (*q != ']' || *s == '\0' ||
                (matched != 0) == (neg != 0))
                return 0;
            p = q + 1;
            s++;
            continue;
        }
        if (*p != *s)
            return 0;
        p++;
        s++;
    }
    return *s == '\0';
}

static int has_magic(const char *s)
{
    for (; *s != '\0'; s++)
        if (*s == '*' || *s == '?' || *s == '[')
            return 1;
    return 0;
}

static void add_expanded_word(char ***argv, int *argc, int *cap, char *s)
{
    if (*argc + 1 >= *cap)
    {
        int ncap = *cap ? *cap * 2 : 16;
        char **nv = (char **)realloc(*argv, (size_t)ncap * sizeof(char *));

        if (nv == NULL)
        {
            free(s);
            return;
        }
        *argv = nv;
        *cap = ncap;
    }
    (*argv)[(*argc)++] = s;
    (*argv)[*argc] = NULL;
}

static void glob_expand_word(const char *pat, char ***argv, int *argc,
                             int *cap)
{
    const char *slash = strrchr(pat, '/');
    char dirbuf[512];
    const char *base;
    DIR *d;
    struct dirent *de;
    char **matches = NULL;
    int nmatch = 0, mcap = 0;
    int i, j;

    if (!has_magic(pat))
    {
        add_expanded_word(argv, argc, cap, xstrdup(pat));
        return;
    }
    if (slash != NULL)
    {
        size_t dl = (size_t)(slash - pat);

        if (dl == 0)
        {
            strcpy(dirbuf, "/");
        }
        else
        {
            if (dl >= sizeof(dirbuf))
                dl = sizeof(dirbuf) - 1;
            memcpy(dirbuf, pat, dl);
            dirbuf[dl] = '\0';
        }
        base = slash + 1;
    }
    else
    {
        strcpy(dirbuf, ".");
        base = pat;
    }
    d = opendir(dirbuf);
    if (d != NULL)
    {
        while ((de = readdir(d)) != NULL)
        {
            const char *name = de->d_name;
            char full[768];

            if (name[0] == '.' && base[0] != '.')
                continue;
            if (!glob_match(base, name))
                continue;
            if (slash == NULL)
                snprintf(full, sizeof(full), "%s", name);
            else if (strcmp(dirbuf, "/") == 0)
                snprintf(full, sizeof(full), "/%s", name);
            else
                snprintf(full, sizeof(full), "%s/%s", dirbuf, name);
            if (nmatch >= mcap)
            {
                int ncap = mcap ? mcap * 2 : 16;
                char **nv = (char **)realloc(matches,
                                             (size_t)ncap * sizeof(char *));

                if (nv == NULL)
                    break;
                matches = nv;
                mcap = ncap;
            }
            matches[nmatch++] = xstrdup(full);
        }
        closedir(d);
    }
    if (nmatch == 0)
    {
        add_expanded_word(argv, argc, cap, xstrdup(pat));
        return;
    }
    for (i = 1; i < nmatch; i++)
    {
        char *key = matches[i];

        for (j = i - 1; j >= 0 && strcmp(matches[j], key) > 0; j--)
            matches[j + 1] = matches[j];
        matches[j + 1] = key;
    }
    for (i = 0; i < nmatch; i++)
        add_expanded_word(argv, argc, cap, matches[i]);
    free(matches);
}

static int expand_to_argv(char *const rawv[], int nraw,
                          char ***argv_out, int *argc_out)
{
    char **argv = NULL;
    int argc = 0, cap = 0;
    int i;

    for (i = 0; i < nraw; i++)
    {
        sbuf_t sb;
        int q = 0;
        int keep = expand_word(rawv[i], &sb, &q);

        if (keep < 0)
        {
            sh_err(NULL, "syntax error in expansion");
            for (i = 0; i < argc; i++)
                free(argv[i]);
            free(argv);
            return -1;
        }
        if (keep == 0)
        {
            sbuf_free(&sb);
            continue;
        }
        if (!q && has_magic(sb.data))
        {
            glob_expand_word(sb.data, &argv, &argc, &cap);
            sbuf_free(&sb);
        }
        else
        {
            char *s = sbuf_detach(&sb);

            add_expanded_word(&argv, &argc, &cap, s);
        }
    }
    *argv_out = argv;
    *argc_out = argc;
    return 0;
}

static void free_argv(char **argv, int argc)
{
    int i;

    if (argv == NULL)
        return;
    for (i = 0; i < argc; i++)
        free(argv[i]);
    free(argv);
}

/* ------------------------------------------------------------------ */
/* redirections                                                       */
/* ------------------------------------------------------------------ */

static int open_redirect_file(const char *path, int kind)
{
    int flags;

    if (kind == R_IN)
        flags = O_RDONLY;
    else if (kind == R_OUT)
        flags = O_WRONLY | O_CREAT | O_TRUNC;
    else if (kind == R_APPEND)
        flags = O_WRONLY | O_CREAT | O_APPEND;
    else
        return -1;
    return open(path, flags, 0644);
}

static int apply_redirs_child(redir_t *r)
{
    for (; r != NULL; r = r->next)
    {
        if (r->kind == R_DUPIN || r->kind == R_DUPOUT)
        {
            sbuf_t sb;
            int keep = expand_word(r->target, &sb, NULL);
            int target_fd;
            const char *s;

            if (keep < 0)
                return -1;
            s = sb.data != NULL ? sb.data : "";
            if (strcmp(s, "-") == 0)
            {
                close(r->fd);
                sbuf_free(&sb);
                continue;
            }
            target_fd = atoi(s);
            if (dup2(target_fd, r->fd) < 0)
            {
                sbuf_free(&sb);
                sh_err(NULL, "bad file descriptor");
                return -1;
            }
            sbuf_free(&sb);
        }
        else
        {
            sbuf_t sb;
            int keep = expand_word(r->target, &sb, NULL);
            int fd;
            const char *path;

            if (keep < 0)
                return -1;
            path = sb.data != NULL ? sb.data : "";
            fd = open_redirect_file(path, r->kind);
            if (fd < 0)
            {
                sh_err(path, "cannot open");
                sbuf_free(&sb);
                return -1;
            }
            if (fd != r->fd)
            {
                dup2(fd, r->fd);
                close(fd);
            }
            sbuf_free(&sb);
        }
    }
    return 0;
}

typedef struct saved_fd
{
    int fd;
    int saved;
    int used;
} saved_fd_t;

static int apply_redirs_parent(redir_t *r, saved_fd_t *saves, int *nsaved)
{
    int i;

    *nsaved = 0;
    for (; r != NULL; r = r->next)
    {
        int saved = -2;

        for (i = 0; i < *nsaved; i++)
        {
            if (saves[i].fd == r->fd)
            {
                saved = saves[i].saved;
                goto do_redir;
            }
        }
        saved = dup(r->fd);
        if (*nsaved < 32)
        {
            saves[*nsaved].fd = r->fd;
            saves[*nsaved].saved = saved;
            saves[*nsaved].used = 1;
            (*nsaved)++;
        }
do_redir:
        if (r->kind == R_DUPIN || r->kind == R_DUPOUT)
        {
            sbuf_t sb;
            const char *s;
            int target_fd;

            if (expand_word(r->target, &sb, NULL) < 0)
                goto fail;
            s = sb.data != NULL ? sb.data : "";
            if (strcmp(s, "-") == 0)
            {
                close(r->fd);
                sbuf_free(&sb);
                continue;
            }
            target_fd = atoi(s);
            if (dup2(target_fd, r->fd) < 0)
            {
                sbuf_free(&sb);
                goto fail;
            }
            sbuf_free(&sb);
        }
        else
        {
            sbuf_t sb;
            const char *path;
            int fd;

            if (expand_word(r->target, &sb, NULL) < 0)
                goto fail;
            path = sb.data != NULL ? sb.data : "";
            fd = open_redirect_file(path, r->kind);
            if (fd < 0)
            {
                sh_err(path, "cannot open");
                sbuf_free(&sb);
                goto fail;
            }
            if (fd != r->fd)
            {
                dup2(fd, r->fd);
                close(fd);
            }
            sbuf_free(&sb);
        }
        (void)saved;
    }
    return 0;
fail:
    for (i = 0; i < *nsaved; i++)
    {
        if (saves[i].saved >= 0)
        {
            dup2(saves[i].saved, saves[i].fd);
            close(saves[i].saved);
        }
        else if (saves[i].saved == -1)
        {
            close(saves[i].fd);
        }
    }
    *nsaved = 0;
    return -1;
}

static void restore_redirs(saved_fd_t *saves, int nsaved)
{
    int i;

    for (i = 0; i < nsaved; i++)
    {
        if (saves[i].saved >= 0)
        {
            dup2(saves[i].saved, saves[i].fd);
            close(saves[i].saved);
        }
        else if (saves[i].saved == -1)
        {
            close(saves[i].fd);
        }
    }
}

/* ------------------------------------------------------------------ */
/* builtins                                                           */
/* ------------------------------------------------------------------ */

static int sh_str_to_int(const char *s, long *out)
{
    char *end = NULL;
    long v;

    errno = 0;
    v = strtol(s, &end, 10);
    if (end == s || *end != '\0')
        return -1;
    *out = v;
    return 0;
}

static int builtin_echo(int argc, char **argv)
{
    int i = 1;
    int newline = 1;
    int interpret = 0;
    int printed = 0;
    int stop = 0;

    while (i < argc && argv[i][0] == '-' && argv[i][1] != '\0')
    {
        const char *p = argv[i] + 1;
        int valid = 1;
        int any = 0;

        while (*p != '\0')
        {
            if (*p == 'n')
            {
                newline = 0;
                any = 1;
            }
            else if (*p == 'e')
            {
                interpret = 1;
                any = 1;
            }
            else if (*p == 'E')
            {
                interpret = 0;
                any = 1;
            }
            else
            {
                valid = 0;
                break;
            }
            p++;
        }
        if (!valid || !any)
            break;
        i++;
    }
    for (; i < argc && !stop; i++)
    {
        if (printed)
            sh_write_all(1, " ", 1);
        printed = 1;
        if (!interpret)
        {
            sh_puts_fd(1, argv[i]);
        }
        else
        {
            sbuf_t b;
            const char *s = argv[i];
            size_t pos = 0;

            sbuf_init(&b);
            while (s[pos] != '\0' && !stop)
            {
                if (s[pos] == '\\')
                {
                    pos++;
                    sh_escape_append(s, &pos, &b, SH_ESC_PLAIN, &stop);
                }
                else
                {
                    sbuf_putc(&b, s[pos++]);
                }
            }
            sh_write_all(1, b.data != NULL ? b.data : "", b.len);
            sbuf_free(&b);
        }
    }
    if (newline && !stop)
        sh_write_all(1, "\n", 1);
    return 0;
}

static int builtin_printf(int argc, char **argv)
{
    const char *fmt;
    int argi = 2;
    int stop = 0;
    sbuf_t out;

    if (argc < 2)
        return 0;
    fmt = argv[1];
    sbuf_init(&out);
    while (!stop)
    {
        size_t pos = 0;
        int used = 0;

        while (fmt[pos] != '\0' && !stop)
        {
            if (fmt[pos] == '\\')
            {
                pos++;
                sh_escape_append(fmt, &pos, &out, SH_ESC_PLAIN, &stop);
                continue;
            }
            if (fmt[pos] != '%')
            {
                sbuf_putc(&out, fmt[pos++]);
                continue;
            }
            pos++;
            if (fmt[pos] == '%')
            {
                sbuf_putc(&out, '%');
                pos++;
                continue;
            }
            {
                char spec[64];
                size_t sl = 0;
                char tmp[256];
                const char *a;

                spec[sl++] = '%';
                while (fmt[pos] != '\0' &&
                       strchr("-+ #0", fmt[pos]) != NULL &&
                       sl + 2 < sizeof(spec))
                    spec[sl++] = fmt[pos++];
                while (fmt[pos] >= '0' && fmt[pos] <= '9' &&
                       sl + 2 < sizeof(spec))
                    spec[sl++] = fmt[pos++];
                if (fmt[pos] == '.' && sl + 2 < sizeof(spec))
                {
                    spec[sl++] = fmt[pos++];
                    while (fmt[pos] >= '0' && fmt[pos] <= '9' &&
                           sl + 2 < sizeof(spec))
                        spec[sl++] = fmt[pos++];
                }
                if (fmt[pos] == 'b')
                {
                    const char *s;
                    size_t apos = 0;

                    pos++;
                    s = argi < argc ? argv[argi++] : "";
                    used = 1;
                    while (s[apos] != '\0' && !stop)
                    {
                        if (s[apos] == '\\')
                        {
                            apos++;
                            sh_escape_append(s, &apos, &out, SH_ESC_PLAIN,
                                             &stop);
                        }
                        else
                        {
                            sbuf_putc(&out, s[apos++]);
                        }
                    }
                    continue;
                }
                if (fmt[pos] == 's' || fmt[pos] == 'd' ||
                    fmt[pos] == 'i' || fmt[pos] == 'u' ||
                    fmt[pos] == 'x' || fmt[pos] == 'X' ||
                    fmt[pos] == 'o' || fmt[pos] == 'c')
                {
                    char conv = fmt[pos++];

                    spec[sl++] = conv;
                    spec[sl] = '\0';
                    a = argi < argc ? argv[argi++] : "";
                    used = 1;
                    if (conv == 's')
                    {
                        snprintf(tmp, sizeof(tmp), spec, a);
                    }
                    else if (conv == 'c')
                    {
                        snprintf(tmp, sizeof(tmp), spec,
                                 (int)(unsigned char)a[0]);
                    }
                    else
                    {
                        long v = 0;

                        sh_str_to_int(a, &v);
                        if (conv == 'd' || conv == 'i')
                            snprintf(tmp, sizeof(tmp), spec, (int)v);
                        else
                            snprintf(tmp, sizeof(tmp), spec, (unsigned int)v);
                    }
                    sbuf_puts(&out, tmp);
                }
                else if (fmt[pos] != '\0')
                {
                    pos++;
                }
            }
        }
        if (out.len > 0)
        {
            sh_write_all(1, out.data, out.len);
            out.len = 0;
            if (out.data != NULL)
                out.data[0] = '\0';
        }
        if (stop || !used || argi >= argc)
            break;
    }
    sbuf_free(&out);
    return 0;
}

static int builtin_cd(int argc, char **argv)
{
    const char *dir;
    char old[256];
    char cwd[256];

    if (argc > 1)
        dir = argv[1];
    else
    {
        dir = getenv("HOME");
        if (dir == NULL || dir[0] == '\0')
            dir = "/";
    }
    if (strcmp(dir, "-") == 0)
    {
        const char *op = getenv("OLDPWD");

        if (op == NULL || op[0] == '\0')
        {
            sh_err(NULL, "cd: OLDPWD not set");
            return 1;
        }
        dir = op;
        if (getcwd(old, sizeof(old)) != NULL)
            setenv("OLDPWD", old, 1);
        if (chdir(dir) != 0)
        {
            sh_err(dir, "cd failed");
            return 1;
        }
        if (getcwd(cwd, sizeof(cwd)) != NULL)
            setenv("PWD", cwd, 1);
        sh_puts_fd(1, dir);
        sh_puts_fd(1, "\n");
        return 0;
    }
    if (getcwd(old, sizeof(old)) != NULL)
        setenv("OLDPWD", old, 1);
    if (chdir(dir) != 0)
    {
        sh_err(dir, "cd failed");
        return 1;
    }
    if (getcwd(cwd, sizeof(cwd)) != NULL)
        setenv("PWD", cwd, 1);
    return 0;
}

static int builtin_pwd(void)
{
    char buf[256];

    if (getcwd(buf, sizeof(buf)) == NULL)
    {
        sh_err(NULL, "pwd failed");
        return 1;
    }
    sh_puts_fd(1, buf);
    sh_puts_fd(1, "\n");
    return 0;
}

static int builtin_export(int argc, char **argv)
{
    int i;

    if (argc == 1)
    {
        char **e;

        for (e = environ; e != NULL && *e != NULL; e++)
        {
            sh_puts_fd(1, "export ");
            sh_puts_fd(1, *e);
            sh_puts_fd(1, "\n");
        }
        return 0;
    }
    for (i = 1; i < argc; i++)
    {
        char *eq = strchr(argv[i], '=');

        if (eq != NULL)
        {
            *eq = '\0';
            if (sh_is_word_ident(argv[i]))
                setenv(argv[i], eq + 1, 1);
            else
                sh_err(argv[i], "bad variable name");
            *eq = '=';
        }
        else if (sh_is_word_ident(argv[i]))
        {
            const char *v = getenv(argv[i]);

            if (v == NULL)
                setenv(argv[i], "", 0);
        }
    }
    return 0;
}

static int builtin_unset(int argc, char **argv)
{
    int i;

    for (i = 1; i < argc; i++)
        unsetenv(argv[i]);
    return 0;
}

static int builtin_set(int argc, char **argv)
{
    int i;

    if (argc == 1)
    {
        char **e;

        for (e = environ; e != NULL && *e != NULL; e++)
        {
            sh_puts_fd(1, *e);
            sh_puts_fd(1, "\n");
        }
        return 0;
    }
    if (strcmp(argv[1], "--") == 0)
    {
        g_npos = 0;
        for (i = 2; i < argc && g_npos < SH_MAX_POS; i++)
            g_pos[g_npos++] = xstrdup(argv[i]);
        return 0;
    }
    return 0;
}

static int builtin_read(int argc, char **argv)
{
    int raw = 0;
    int argi = 1;
    int nvars;
    char line[1024];
    size_t len = 0;
    int eof = 0;

    while (argi < argc && strcmp(argv[argi], "-r") == 0)
    {
        raw = 1;
        argi++;
    }
    nvars = argc - argi;
    for (;;)
    {
        char ch;
        long r = read(0, &ch, 1);

        if (r < 0)
        {
            if (errno == EINTR)
            {
                if (g_sigint_received)
                {
                    g_sigint_received = 0;
                    return 1;
                }
                continue;
            }
            break;
        }
        if (r == 0)
        {
            eof = 1;
            break;
        }
        if (!raw && ch == '\\' && len + 1 < sizeof(line))
        {
            char nxt;

            r = read(0, &nxt, 1);
            if (r == 1)
            {
                if (nxt == '\n')
                    continue;
                line[len++] = nxt;
            }
            continue;
        }
        if (ch == '\n')
            break;
        if (len + 1 < sizeof(line))
            line[len++] = ch;
    }
    line[len] = '\0';
    if (eof && len == 0)
        return 1;
    if (nvars <= 0)
    {
        setenv("REPLY", line, 1);
        return 0;
    }
    {
        char *p = line;
        int vi;
        const char *ifs = getenv("IFS");

        if (ifs == NULL)
            ifs = " \t";
        for (vi = 0; vi < nvars; vi++)
        {
            char *start;
            char *end;
            char name[128];
            size_t nl;

            while (*p != '\0' && strchr(ifs, *p) != NULL)
                p++;
            start = p;
            if (vi == nvars - 1)
            {
                end = start + strlen(start);
                while (end > start && strchr(ifs, end[-1]) != NULL)
                    end--;
            }
            else
            {
                while (*p != '\0' && strchr(ifs, *p) == NULL)
                    p++;
                end = p;
            }
            nl = (size_t)(end - start);
            if (nl >= sizeof(name))
                nl = sizeof(name) - 1;
            memcpy(name, start, nl);
            name[nl] = '\0';
            setenv(argv[argi + vi], name, 1);
            if (*p != '\0')
                p++;
        }
    }
    return 0;
}

static int test_expr(int argc, char **argv)
{
    if (argc <= 0)
        return 1;
    if (strcmp(argv[0], "!") == 0)
    {
        int r = test_expr(argc - 1, argv + 1);

        return r == 0 ? 1 : 0;
    }
    if (argc == 1)
        return argv[0][0] != '\0' ? 0 : 1;
    if (argc == 2)
    {
        const char *op = argv[0];
        const char *arg = argv[1];
        struct stat st;

        if (strcmp(op, "-z") == 0)
            return arg[0] == '\0' ? 0 : 1;
        if (strcmp(op, "-n") == 0)
            return arg[0] != '\0' ? 0 : 1;
        if (strcmp(op, "-r") == 0)
            return access(arg, R_OK) == 0 ? 0 : 1;
        if (strcmp(op, "-w") == 0)
            return access(arg, W_OK) == 0 ? 0 : 1;
        if (strcmp(op, "-x") == 0)
            return access(arg, X_OK) == 0 ? 0 : 1;
        if (strcmp(op, "-L") == 0 || strcmp(op, "-h") == 0)
            return (lstat(arg, &st) == 0 && S_ISLNK(st.st_mode)) ? 0 : 1;
        if (strcmp(op, "-e") == 0)
            return stat(arg, &st) == 0 ? 0 : 1;
        if (strcmp(op, "-f") == 0)
            return (stat(arg, &st) == 0 && S_ISREG(st.st_mode)) ? 0 : 1;
        if (strcmp(op, "-d") == 0)
            return (stat(arg, &st) == 0 && S_ISDIR(st.st_mode)) ? 0 : 1;
        if (strcmp(op, "-s") == 0)
            return (stat(arg, &st) == 0 && st.st_size > 0) ? 0 : 1;
        return 1;
    }
    if (strcmp(argv[1], "=") == 0 || strcmp(argv[1], "==") == 0)
        return strcmp(argv[0], argv[2]) == 0 ? 0 : 1;
    if (strcmp(argv[1], "!=") == 0)
        return strcmp(argv[0], argv[2]) != 0 ? 0 : 1;
    if (strcmp(argv[1], "<") == 0)
        return strcmp(argv[0], argv[2]) < 0 ? 0 : 1;
    if (strcmp(argv[1], ">") == 0)
        return strcmp(argv[0], argv[2]) > 0 ? 0 : 1;
    {
        long a, b;

        if (sh_str_to_int(argv[0], &a) != 0 ||
            sh_str_to_int(argv[2], &b) != 0)
            return 2;
        if (strcmp(argv[1], "-eq") == 0)
            return a == b ? 0 : 1;
        if (strcmp(argv[1], "-ne") == 0)
            return a != b ? 0 : 1;
        if (strcmp(argv[1], "-lt") == 0)
            return a < b ? 0 : 1;
        if (strcmp(argv[1], "-le") == 0)
            return a <= b ? 0 : 1;
        if (strcmp(argv[1], "-gt") == 0)
            return a > b ? 0 : 1;
        if (strcmp(argv[1], "-ge") == 0)
            return a >= b ? 0 : 1;
    }
    return 1;
}

static int builtin_test(int argc, char **argv, int bracket)
{
    int n = argc - 1;
    char **expr = argv + 1;

    if (bracket)
    {
        if (argc < 2 || strcmp(argv[argc - 1], "]") != 0)
        {
            sh_err(NULL, "[: missing ]");
            return 2;
        }
        n--;
    }
    return test_expr(n, expr);
}

static int builtin_umask(int argc, char **argv)
{
    mode_t m;
    int v = 0;

    if (argc < 2)
        return 0;
    {
        const char *s = argv[1];

        while (*s >= '0' && *s <= '7')
        {
            v = v * 8 + (*s - '0');
            s++;
        }
    }
    m = umask((mode_t)v);
    (void)m;
    return 0;
}

static int g_eval_depth;

static int eval_string(const char *src);

static int builtin_source(const char *path, int argc, char **argv)
{
    int fd;
    sbuf_t sb;
    char buf[1024];
    long n;
    int saved_npos;
    char *saved_pos[SH_MAX_POS];
    int i;
    int st;

    fd = open(path, O_RDONLY);
    if (fd < 0)
    {
        sh_err(path, "cannot open");
        return 1;
    }
    sbuf_init(&sb);
    for (;;)
    {
        n = read(fd, buf, sizeof(buf));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            break;
        }
        if (n == 0)
            break;
        sbuf_putn(&sb, buf, (size_t)n);
    }
    close(fd);
    saved_npos = g_npos;
    for (i = 0; i < g_npos && i < SH_MAX_POS; i++)
        saved_pos[i] = g_pos[i];
    g_npos = 0;
    for (i = 1; i < argc && g_npos < SH_MAX_POS; i++)
        g_pos[g_npos++] = argv[i];
    st = eval_string(sb.data != NULL ? sb.data : "");
    g_npos = saved_npos;
    for (i = 0; i < g_npos && i < SH_MAX_POS; i++)
        g_pos[i] = saved_pos[i];
    sbuf_free(&sb);
    return st;
}

/* ------------------------------------------------------------------ */
/* execution                                                          */
/* ------------------------------------------------------------------ */

static int exec_node(cmd_t *n);
static int exec_simple(cmd_t *n);

static int wait_status_to_code(int st)
{
    if (WIFEXITED(st))
        return WEXITSTATUS(st);
    if (WIFSIGNALED(st))
        return 128 + WTERMSIG(st);
    if (WIFSTOPPED(st))
        return 128 + WSTOPSIG(st);
    return 1;
}

static pid_t wait_for_pid(pid_t pid, int *code)
{
    int st = 0;
    pid_t r;

    for (;;)
    {
        r = waitpid(pid, &st, 0);
        if (r < 0)
        {
            if (errno == EINTR)
            {
                g_sigint_received = 0;
                continue;
            }
            return -1;
        }
        if (r == pid)
        {
            if (code != NULL)
                *code = wait_status_to_code(st);
            return r;
        }
    }
}

static void reap_bg(void)
{
    int st;

    while (waitpid(-1, &st, WNOHANG) > 0)
        ;
}

static int parse_assignment_raw(const char *raw, char **name_out,
                                const char **val_out)
{
    size_t i = 0;
    char *name;

    if (raw == NULL || !sh_is_ident_start(raw[0]))
        return 0;
    i = 1;
    while (raw[i] != '\0' && sh_is_ident(raw[i]))
        i++;
    if (raw[i] != '=')
        return 0;
    name = (char *)xmalloc(i + 1);
    if (name == NULL)
        return 0;
    memcpy(name, raw, i);
    name[i] = '\0';
    *name_out = name;
    *val_out = raw + i + 1;
    return 1;
}

static int find_func(const char *name)
{
    int i;

    for (i = 0; i < g_nfuncs; i++)
        if (strcmp(g_funcs[i].name, name) == 0)
            return i;
    return -1;
}

static int builtin_dispatch(int argc, char **argv, int *found)
{
    const char *cmd = argv[0];

    *found = 1;
    if (strcmp(cmd, ":") == 0)
        return 0;
    if (strcmp(cmd, "true") == 0)
        return 0;
    if (strcmp(cmd, "false") == 0)
        return 1;
    if (strcmp(cmd, "echo") == 0)
        return builtin_echo(argc, argv);
    if (strcmp(cmd, "printf") == 0)
        return builtin_printf(argc, argv);
    if (strcmp(cmd, "cd") == 0)
        return builtin_cd(argc, argv);
    if (strcmp(cmd, "pwd") == 0)
        return builtin_pwd();
    if (strcmp(cmd, "export") == 0)
        return builtin_export(argc, argv);
    if (strcmp(cmd, "unset") == 0)
        return builtin_unset(argc, argv);
    if (strcmp(cmd, "set") == 0)
        return builtin_set(argc, argv);
    if (strcmp(cmd, "read") == 0)
        return builtin_read(argc, argv);
    if (strcmp(cmd, "test") == 0)
        return builtin_test(argc, argv, 0);
    if (strcmp(cmd, "[") == 0)
        return builtin_test(argc, argv, 1);
    if (strcmp(cmd, "umask") == 0)
        return builtin_umask(argc, argv);
    if (strcmp(cmd, "exit") == 0)
    {
        long v = g_last_status;

        if (argc > 1)
            sh_str_to_int(argv[1], &v);
        g_exit_flag = 1;
        g_exit_code = (int)(v & 0xff);
        return g_exit_code;
    }
    if (strcmp(cmd, "return") == 0)
    {
        long v = g_last_status;

        if (argc > 1)
            sh_str_to_int(argv[1], &v);
        g_return_flag = 1;
        g_return_code = (int)(v & 0xff);
        return g_return_code;
    }
    if (strcmp(cmd, "break") == 0)
    {
        long v = 1;

        if (argc > 1)
            sh_str_to_int(argv[1], &v);
        if (v < 1)
            v = 1;
        g_break_count = (int)v;
        return 0;
    }
    if (strcmp(cmd, "continue") == 0)
    {
        long v = 1;

        if (argc > 1)
            sh_str_to_int(argv[1], &v);
        if (v < 1)
            v = 1;
        g_continue_count = (int)v;
        return 0;
    }
    if (strcmp(cmd, "shift") == 0)
    {
        long v = 1;
        long i;

        if (argc > 1)
            sh_str_to_int(argv[1], &v);
        if (v < 0)
            return 1;
        if (v > g_npos)
            v = g_npos;
        for (i = (long)v; i < g_npos; i++)
            g_pos[i - v] = g_pos[i];
        g_npos -= (int)v;
        return 0;
    }
    if (strcmp(cmd, "exec") == 0)
    {
        if (argc > 1)
        {
            execvp(argv[1], &argv[1]);
            sh_err(argv[1], "exec failed");
            return 127;
        }
        return 0;
    }
    if (strcmp(cmd, "sleep") == 0)
    {
        long sec = 1;

        if (argc > 1)
            sh_str_to_int(argv[1], &sec);
        if (sec > 0)
            sleep((unsigned long)sec * 1000UL);
        return 0;
    }
    if (strcmp(cmd, "kill") == 0)
    {
        int sig = SIGTERM;
        int i = 1;
        long pid;

        if (argc > 1 && argv[1][0] == '-')
        {
            long s;
            const char *sp = argv[1] + 1;

            if (sh_str_to_int(sp, &s) == 0)
                sig = (int)s;
            i = 2;
        }
        if (i >= argc)
            return 1;
        if (sh_str_to_int(argv[i], &pid) != 0)
            return 1;
        if (kill((pid_t)pid, sig) != 0)
        {
            sh_err(argv[i], "kill failed");
            return 1;
        }
        return 0;
    }
    if (strcmp(cmd, "wait") == 0)
    {
        int st = 0;

        while (waitpid(-1, &st, 0) > 0)
            ;
        g_last_bg = -1;
        return 0;
    }
    if (strcmp(cmd, "source") == 0 || strcmp(cmd, ".") == 0)
    {
        if (argc < 2)
            return 1;
        return builtin_source(argv[1], argc, argv);
    }
    if (strcmp(cmd, "env") == 0)
    {
        int i;

        if (argc > 1)
        {
            execvp(argv[1], &argv[1]);
            sh_err(argv[1], "env failed");
            return 127;
        }
        {
            char **e;

            for (e = environ; e != NULL && *e != NULL; e++)
            {
                sh_puts_fd(1, *e);
                sh_puts_fd(1, "\n");
            }
        }
        return 0;
    }
    *found = 0;
    return 1;
}

static int run_function(int idx, int argc, char **argv)
{
    char *old_pos[SH_MAX_POS];
    int old_npos = g_npos;
    int i;
    int st;

    for (i = 0; i < old_npos && i < SH_MAX_POS; i++)
        old_pos[i] = g_pos[i];
    g_npos = 0;
    for (i = 1; i < argc && g_npos < SH_MAX_POS; i++)
        g_pos[g_npos++] = argv[i];
    g_return_flag = 0;
    st = exec_node(g_funcs[idx].body);
    if (g_return_flag)
    {
        st = g_return_code;
        g_return_flag = 0;
    }
    g_npos = old_npos;
    for (i = 0; i < old_npos && i < SH_MAX_POS; i++)
        g_pos[i] = old_pos[i];
    set_status(st);
    return st;
}

static int exec_external(char **argv, int argc, char **env_assign_names,
                         char **env_assign_vals, int nassign, redir_t *redirs)
{
    pid_t pid;
    int code = 1;

    (void)argc;
    pid = fork();
    if (pid < 0)
    {
        sh_err(NULL, "fork failed");
        return 1;
    }
    if (pid == 0)
    {
        int i;

        if (apply_redirs_child(redirs) != 0)
            _exit(1);
        for (i = 0; i < nassign; i++)
            setenv(env_assign_names[i], env_assign_vals[i], 1);
        execvp(argv[0], argv);
        if (errno == ENOENT)
        {
            sh_err(argv[0], "not found");
            _exit(127);
        }
        if (errno == EACCES)
        {
            sh_err(argv[0], "permission denied");
            _exit(126);
        }
        sh_err(argv[0], "cannot execute");
        _exit(126);
    }
    wait_for_pid(pid, &code);
    return code;
}

static int is_builtin_name(const char *s)
{
    static const char *const names[] = {
        ":", "true", "false", "echo", "printf", "cd", "pwd", "export",
        "unset", "set", "read", "test", "[", "umask", "exit", "return",
        "break", "continue", "shift", "exec", "sleep", "kill", "wait",
        "source", ".", "env", NULL
    };
    int i;

    for (i = 0; names[i] != NULL; i++)
        if (strcmp(s, names[i]) == 0)
            return 1;
    return 0;
}

static int exec_simple(cmd_t *n)
{
    char **argv = NULL;
    int argc = 0;
    int first_cmd = 0;
    int i;
    int nassign = 0;
    char *assign_names[SH_MAX_ARGS];
    char **assign_vals = NULL;
    int cap = 0;
    int builtin_found = 0;
    int st = 0;
    saved_fd_t saves[32];
    int nsaved = 0;
    int fidx;

    /* Split leading NAME=value assignments from command words. */
    while (first_cmd < n->nwords)
    {
        char *name = NULL;
        const char *valraw = NULL;

        if (!parse_assignment_raw(n->words[first_cmd], &name, &valraw))
            break;
        if (nassign < SH_MAX_ARGS)
        {
            sbuf_t vb;
            int keep = expand_word(valraw, &vb, NULL);

            if (keep < 0)
            {
                free(name);
                goto out_fail;
            }
            assign_names[nassign] = name;
            if (nassign >= cap)
            {
                int ncap = cap ? cap * 2 : 8;
                char **nv = (char **)realloc(
                    assign_vals, (size_t)ncap * sizeof(char *));

                if (nv == NULL)
                {
                    sbuf_free(&vb);
                    goto out_fail;
                }
                assign_vals = nv;
                cap = ncap;
            }
            {
                char *vs = sbuf_detach(&vb);

                assign_vals[nassign] = vs;
            }
            nassign++;
        }
        first_cmd++;
    }

    if (expand_to_argv(n->words + first_cmd, n->nwords - first_cmd, &argv,
                       &argc) != 0)
        goto out_fail;

    if (argc == 0)
    {
        st = 0;
        if (n->redirs != NULL)
        {
            if (apply_redirs_parent(n->redirs, saves, &nsaved) != 0)
                st = 1;
            else
                restore_redirs(saves, nsaved);
        }
        if (st == 0)
        {
            for (i = 0; i < nassign; i++)
                setenv(assign_names[i], assign_vals[i], 1);
        }
        goto done;
    }

    /* Function call overrides builtins (except maybe special builtins). */
    fidx = find_func(argv[0]);
    if (fidx >= 0)
    {
        if (apply_redirs_parent(n->redirs, saves, &nsaved) != 0)
        {
            st = 1;
            goto done;
        }
        for (i = 0; i < nassign; i++)
            setenv(assign_names[i], assign_vals[i], 1);
        st = run_function(fidx, argc, argv);
        restore_redirs(saves, nsaved);
        goto done;
    }

    if (strchr(argv[0], '/') == NULL && is_builtin_name(argv[0]))
    {
        if (apply_redirs_parent(n->redirs, saves, &nsaved) != 0)
        {
            st = 1;
            goto done;
        }
        for (i = 0; i < nassign; i++)
            setenv(assign_names[i], assign_vals[i], 1);
        st = builtin_dispatch(argc, argv, &builtin_found);
        restore_redirs(saves, nsaved);
        goto done;
    }

    st = exec_external(argv, argc, assign_names, assign_vals, nassign,
                       n->redirs);

done:
    for (i = 0; i < nassign; i++)
        free(assign_names[i]);
    free(assign_vals);
    free_argv(argv, argc);
    set_status(st);
    return st;

out_fail:
    for (i = 0; i < nassign; i++)
        free(assign_names[i]);
    free(assign_vals);
    free_argv(argv, argc);
    set_status(1);
    return 1;
}

static int exec_pipeline(cmd_t *n)
{
    int count = n->nitems;
    pid_t pids[SH_MAX_ARGS];
    int i;
    int prev_read = -1;
    int last_status = 0;

    if (count <= 0)
        return 0;
    if (count == 1)
    {
        int st = exec_node(n->items[0]);

        if (n->op)
            st = st == 0 ? 1 : 0;
        return st;
    }
    for (i = 0; i < count; i++)
    {
        int pfd[2];
        int need_pipe = i < count - 1;

        if (need_pipe && pipe(pfd) != 0)
        {
            sh_err(NULL, "pipe failed");
            if (prev_read >= 0)
                close(prev_read);
            while (--i >= 0)
                waitpid(pids[i], NULL, 0);
            return 1;
        }
        {
            pid_t pid = fork();

            if (pid < 0)
            {
                sh_err(NULL, "fork failed");
                if (prev_read >= 0)
                    close(prev_read);
                if (need_pipe)
                {
                    close(pfd[0]);
                    close(pfd[1]);
                }
                while (--i >= 0)
                    waitpid(pids[i], NULL, 0);
                return 1;
            }
            if (pid == 0)
            {
                int st;

                if (prev_read >= 0)
                {
                    dup2(prev_read, 0);
                    close(prev_read);
                }
                if (need_pipe)
                {
                    close(pfd[0]);
                    dup2(pfd[1], 1);
                    close(pfd[1]);
                }
                st = exec_node(n->items[i]);
                _exit(st & 0xff);
            }
            pids[i] = pid;
        }
        if (prev_read >= 0)
            close(prev_read);
        if (need_pipe)
        {
            close(pfd[1]);
            prev_read = pfd[0];
        }
        else
        {
            prev_read = -1;
        }
    }
    for (i = 0; i < count; i++)
    {
        int code = 1;

        wait_for_pid(pids[i], &code);
        if (i == count - 1)
            last_status = code;
    }
    if (n->op)
        last_status = last_status == 0 ? 1 : 0;
    return last_status;
}

static int exec_node(cmd_t *n)
{
    int st = 0;

    if (n == NULL)
        return 0;
    if (g_exit_flag)
        return g_exit_code;
    switch (n->type)
    {
    case N_SIMPLE:
        st = exec_simple(n);
        break;
    case N_PIPE:
        st = exec_pipeline(n);
        break;
    case N_SEQ:
        exec_node(n->c1);
        if (g_exit_flag || g_return_flag || g_break_count ||
            g_continue_count)
            return g_last_status;
        st = exec_node(n->c2);
        break;
    case N_AND:
        st = exec_node(n->c1);
        if (g_exit_flag || g_return_flag || g_break_count ||
            g_continue_count)
            return g_last_status;
        if (st == 0)
            st = exec_node(n->c2);
        break;
    case N_OR:
        st = exec_node(n->c1);
        if (g_exit_flag || g_return_flag || g_break_count ||
            g_continue_count)
            return g_last_status;
        if (st != 0)
            st = exec_node(n->c2);
        break;
    case N_BG:
    {
        pid_t pid = fork();

        if (pid < 0)
        {
            sh_err(NULL, "fork failed");
            st = 1;
        }
        else if (pid == 0)
        {
            int s = exec_node(n->c1);

            _exit(s & 0xff);
        }
        else
        {
            g_last_bg = pid;
            st = 0;
        }
        break;
    }
    case N_IF:
        st = exec_node(n->c1);
        if (!g_exit_flag && !g_return_flag && !g_break_count &&
            !g_continue_count)
        {
            if (st == 0)
                st = exec_node(n->c2);
            else if (n->c3 != NULL)
                st = exec_node(n->c3);
            else
                st = 0;
        }
        break;
    case N_WHILE:
    {
        int until = n->op;

        for (;;)
        {
            int cond;

            if (g_exit_flag || g_return_flag)
                break;
            cond = exec_node(n->c1);
            if (until)
                cond = cond == 0 ? 1 : 0;
            if (cond != 0)
                break;
            st = exec_node(n->c2);
            if (g_exit_flag || g_return_flag)
                break;
            if (g_break_count)
            {
                g_break_count--;
                break;
            }
            if (g_continue_count)
            {
                g_continue_count--;
                continue;
            }
        }
        break;
    }
    case N_FOR:
    {
        char **items = NULL;
        int nitems = 0, icap = 0;
        int i;

        if (n->op)
        {
            if (expand_to_argv(n->words, n->nwords, &items, &nitems) != 0)
            {
                st = 1;
                break;
            }
        }
        else
        {
            for (i = 0; i < g_npos; i++)
                add_expanded_word(&items, &nitems, &icap,
                                  xstrdup(g_pos[i]));
        }
        for (i = 0; i < nitems; i++)
        {
            if (g_exit_flag || g_return_flag)
                break;
            setenv(n->name, items[i], 1);
            st = exec_node(n->c1);
            if (g_break_count)
            {
                g_break_count--;
                break;
            }
            if (g_continue_count)
            {
                g_continue_count--;
                continue;
            }
        }
        free_argv(items, nitems);
        break;
    }
    case N_GROUP:
        st = exec_node(n->c1);
        break;
    case N_SUBSHELL:
    {
        pid_t pid = fork();
        int code = 1;

        if (pid < 0)
        {
            sh_err(NULL, "fork failed");
            st = 1;
        }
        else if (pid == 0)
        {
            int s = exec_node(n->c1);

            _exit(s & 0xff);
        }
        else
        {
            wait_for_pid(pid, &code);
            st = code;
        }
        break;
    }
    case N_FUNC:
    {
        int idx = find_func(n->name);

        if (idx < 0 && g_nfuncs < SH_MAX_FUNCS)
        {
            idx = g_nfuncs++;
            g_funcs[idx].name = n->name;
        }
        if (idx >= 0)
            g_funcs[idx].body = n->c1;
        st = 0;
        break;
    }
    default:
        st = 1;
        break;
    }
    set_status(st);
    return st;
}

/* ------------------------------------------------------------------ */
/* input handling + main                                              */
/* ------------------------------------------------------------------ */

static int read_line_fd(int fd, sbuf_t *out)
{
    size_t start_len = out->len;

    for (;;)
    {
        char c;
        long r = read(fd, &c, 1);

        if (r < 0)
        {
            if (errno == EINTR)
            {
                if (g_sigint_received)
                    return -2;
                continue;
            }
            return -1;
        }
        if (r == 0)
            return out->len > start_len ? 1 : 0;
        if (c == '\r')
            continue;
        if (c == '\n')
            return 1;
        sbuf_putc(out, c);
    }
}

static void sh_print_prompt(const char *raw)
{
    sbuf_t out;
    size_t i = 0;

    sbuf_init(&out);
    while (raw[i] != '\0')
    {
        if (raw[i] == '\\')
        {
            i++;
            sh_escape_append(raw, &i, &out, SH_ESC_PROMPT, NULL);
        }
        else
        {
            sbuf_putc(&out, raw[i++]);
        }
    }
    sh_write_all(2, out.data != NULL ? out.data : "", out.len);
    sbuf_free(&out);
}

static int sh_is_blank(const char *s)
{
    while (*s != '\0')
    {
        if (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
        {
            s++;
            continue;
        }
        if (*s == '#')
        {
            while (*s != '\0' && *s != '\n')
                s++;
            continue;
        }
        return 0;
    }
    return 1;
}

static int eval_string(const char *src)
{
    toklist_t tl;
    parser_t p;
    cmd_t *root;

    if (src == NULL || sh_is_blank(src))
        return 0;
    if (g_eval_depth > 32)
    {
        sh_err(NULL, "too many nested evals");
        return 2;
    }
    g_eval_depth++;
    root = parse_script(src, &tl, &p);
    if (root == NULL || p.err || p.need_more)
    {
        if (p.need_more && src[strlen(src) ? strlen(src) - 1 : 0] != '\n')
            sh_err(NULL, "syntax error: unexpected end of input");
        else
            sh_err(NULL, "syntax error");
        tok_free_all(&tl);
        g_eval_depth--;
        return 2;
    }
    {
        int st = exec_node(root);

        if (g_return_flag)
            g_return_flag = 0;
        g_eval_depth--;
        tok_free_all(&tl);
        return g_exit_flag ? g_exit_code : st;
    }
}

static int eval_shell_loop(int fd, int interactive)
{
    sbuf_t line;
    int status = 0;

    if (interactive)
        signal(SIGINT, sh_sigint_handler);
    sbuf_init(&line);
    for (;;)
    {
        const char *ps;
        toklist_t tl;
        parser_t p;
        cmd_t *root;
        int r;

        if (interactive)
        {
            reap_bg();
            ps = line.len > 0 ? getenv("PS2") : getenv("PS1");
            if (ps == NULL || ps[0] == '\0')
                ps = line.len > 0 ? "> " : (geteuid() == 0 ? "# " : "$ ");
            sh_print_prompt(ps);
        }
        r = read_line_fd(fd, &line);
        if (r == -2)
        {
            sbuf_free(&line);
            sbuf_init(&line);
            g_sigint_received = 0;
            set_status(130);
            status = 130;
            continue;
        }
        if (r <= 0)
        {
            if (r == 0 && line.len > 0)
            {
                /* EOF with trailing unterminated line: execute it */
            }
            else
            {
                break;
            }
        }
        else
        {
            sbuf_putc(&line, '\n');
        }
        if (sh_is_blank(line.data != NULL ? line.data : ""))
        {
            sbuf_free(&line);
            sbuf_init(&line);
            if (r == 0)
                break;
            continue;
        }
        root = parse_script(line.data != NULL ? line.data : "", &tl, &p);
        if (p.need_more && r > 0)
        {
            tok_free_all(&tl);
            continue;
        }
        if (root == NULL || p.err || p.need_more)
        {
            sh_err(NULL, "syntax error");
            tok_free_all(&tl);
            sbuf_free(&line);
            sbuf_init(&line);
            status = 2;
            if (!interactive)
            {
                set_status(status);
                return status;
            }
            continue;
        }
        status = exec_node(root);
        set_status(status);
        tok_free_all(&tl);
        sbuf_free(&line);
        sbuf_init(&line);
        if (g_exit_flag)
            break;
        if (r == 0)
            break;
    }
    sbuf_free(&line);
    return g_exit_flag ? g_exit_code : status;
}

static int read_file_all(const char *path, sbuf_t *out)
{
    int fd;
    char buf[1024];
    long n;

    fd = open(path, O_RDONLY);
    if (fd < 0)
        return -1;
    sbuf_init(out);
    for (;;)
    {
        n = read(fd, buf, sizeof(buf));
        if (n < 0)
        {
            if (errno == EINTR)
                continue;
            close(fd);
            sbuf_free(out);
            return -1;
        }
        if (n == 0)
            break;
        if (sbuf_putn(out, buf, (size_t)n) != 0)
        {
            close(fd);
            sbuf_free(out);
            return -1;
        }
    }
    close(fd);
    return 0;
}

static void init_shell_env(const char *argv0)
{
    char buf[256];

    if (getenv("PATH") == NULL)
        setenv("PATH", SH_DEFAULT_PATH, 0);
    if (getenv("IFS") == NULL)
        setenv("IFS", " \t\n", 0);
    if (getenv("PWD") == NULL && getcwd(buf, sizeof(buf)) != NULL)
        setenv("PWD", buf, 0);
    if (getenv("HOME") == NULL)
        setenv("HOME", "/", 0);
    setenv("_SH_NAME", argv0 != NULL ? argv0 : "sh", 1);
}

int main(int argc, char *argv[])
{
    const char *argv0 = argc > 0 && argv[0] != NULL ? argv[0] : "sh";
    const char *name = argv0;
    int login = 0;
    int status = 0;
    int i;
    const char *p;
    int argi = 1;
    int force_stdin = 0;

    p = strrchr(argv0, '/');
    if (p != NULL)
        name = p + 1;
    if (name[0] == '-')
    {
        login = 1;
        name++;
    }
    (void)login;
    init_shell_env(name);
    g_argv0 = name;
    g_npos = 0;

    /* find -c */
    if (argi < argc && strcmp(argv[argi], "-c") == 0)
    {
        const char *cmd;
        const char *arg0;

        argi++;
        if (argi >= argc)
        {
            sh_err(NULL, "-c requires an argument");
            return 2;
        }
        cmd = argv[argi++];
        if (argi < argc)
        {
            g_argv0 = argv[argi++];
        }
        for (; argi < argc && g_npos < SH_MAX_POS; argi++)
            g_pos[g_npos++] = argv[argi];
        status = eval_string(cmd);
        return g_exit_flag ? g_exit_code : status;
    }
    if (argi < argc && strcmp(argv[argi], "-s") == 0)
    {
        force_stdin = 1;
        argi++;
    }
    if (!force_stdin && argi < argc && strcmp(argv[argi], "-") != 0)
    {
        const char *script = argv[argi++];
        sbuf_t sb;

        g_argv0 = script;
        for (; argi < argc && g_npos < SH_MAX_POS; argi++)
            g_pos[g_npos++] = argv[argi];
        if (read_file_all(script, &sb) != 0)
        {
            sh_err(script, "cannot open");
            return 127;
        }
        status = eval_string(sb.data != NULL ? sb.data : "");
        if (g_exit_flag)
            status = g_exit_code;
        sbuf_free(&sb);
        (void)i;
        return status;
    }
    if (argi < argc && strcmp(argv[argi], "-") == 0)
        argi++;
    for (; argi < argc && g_npos < SH_MAX_POS; argi++)
        g_pos[g_npos++] = argv[argi];
    status = eval_shell_loop(0, isatty(0) != 0);
    return g_exit_flag ? g_exit_code : status;
}
