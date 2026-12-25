#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <dns.h>
#include <netdb.h>

int h_errno;

static struct hostent g_hostent;
static char g_host_name[DNS_NAME_MAX];
static struct in_addr g_host_addrs[DNS_MAX_ADDRS];
static char *g_host_addr_list[DNS_MAX_ADDRS + 1];
static char *g_host_aliases[1] = {NULL};

static void dns_copy_str(char *dst, size_t cap, const char *src)
{
    size_t i = 0;

    if (dst == NULL || cap == 0)
        return;
    if (src != NULL)
    {
        while (src[i] != '\0' && i + 1 < cap)
        {
            dst[i] = src[i];
            i++;
        }
    }
    dst[i] = '\0';
}

struct hostent *gethostbyname(const char *name)
{
    csos_dns_result_t res;
    uint32_t i;
    int e;

    if (name == NULL || name[0] == '\0')
    {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    if (dns_resolve_ex(name, &res) != 0)
    {
        e = errno;
        if (e == ENOENT)
            h_errno = HOST_NOT_FOUND;
        else if (e == ETIMEDOUT || e == EAGAIN || e == ENOMEM)
            h_errno = TRY_AGAIN;
        else
            h_errno = NO_RECOVERY;
        return NULL;
    }
    if (res.addr_count == 0)
    {
        h_errno = NO_DATA;
        return NULL;
    }
    if (res.addr_count > DNS_MAX_ADDRS)
        i = DNS_MAX_ADDRS;
    else
        i = res.addr_count;

    dns_copy_str(g_host_name, sizeof(g_host_name), name);
    for (uint32_t k = 0; k < i; k++)
    {
        g_host_addrs[k].s_addr = htonl(res.addrs[k].ip_be);
        g_host_addr_list[k] = (char *)&g_host_addrs[k];
    }
    g_host_addr_list[i] = NULL;
    g_hostent.h_name = g_host_name;
    g_hostent.h_aliases = g_host_aliases;
    g_hostent.h_addrtype = AF_INET;
    g_hostent.h_length = 4;
    g_hostent.h_addr_list = g_host_addr_list;
    h_errno = 0;
    return &g_hostent;
}

struct servent *getservbyname(const char *name, const char *proto)
{
    static struct servent se;
    static char sname[16];
    static char sproto[8];
    static char *aliases[1] = { NULL };
    static const struct { const char *name; int port; const char *proto; } table[] = {
        { "ssh", 22, "tcp" }, { "http", 80, "tcp" }, { "https", 443, "tcp" },
        { "domain", 53, "tcp" }, { "ftp", 21, "tcp" }, { "smtp", 25, "tcp" },
        { "ntp", 123, "udp" }, { "syslog", 514, "udp" }, { "x11", 6000, "tcp" },
        { NULL, 0, NULL }
    };
    int i;
    if (name == NULL)
        return NULL;
    for (i = 0; table[i].name != NULL; i++)
    {
        if (strcmp(table[i].name, name) == 0 &&
            (proto == NULL || strcmp(table[i].proto, proto) == 0))
        {
            memset(&se, 0, sizeof(se));
            strncpy(sname, table[i].name, sizeof(sname) - 1);
            sname[sizeof(sname) - 1] = '\0';
            strncpy(sproto, table[i].proto, sizeof(sproto) - 1);
            sproto[sizeof(sproto) - 1] = '\0';
            se.s_name = sname;
            se.s_aliases = aliases;
            se.s_port = htons((uint16_t)table[i].port);
            se.s_proto = sproto;
            return &se;
        }
    }
    return NULL;
}

struct hostent *gethostbyaddr(const void *addr, socklen_t len, int type)
{
    static struct in_addr a;
    static char name[16];
    const unsigned char *p = (const unsigned char *)addr;
    if (addr == NULL || len != 4 || type != AF_INET)
    {
        h_errno = HOST_NOT_FOUND;
        return NULL;
    }
    memcpy(&a, p, 4);
    snprintf(name, sizeof(name), "%u.%u.%u.%u", p[0], p[1], p[2], p[3]);
    g_host_addrs[0] = a;
    g_host_addr_list[0] = (char *)&g_host_addrs[0];
    g_host_addr_list[1] = NULL;
    dns_copy_str(g_host_name, sizeof(g_host_name), name);
    g_hostent.h_name = g_host_name;
    g_hostent.h_aliases = g_host_aliases;
    g_hostent.h_addrtype = AF_INET;
    g_hostent.h_length = 4;
    g_hostent.h_addr_list = g_host_addr_list;
    h_errno = 0;
    return &g_hostent;
}

static int dns_parse_service(const char *service, uint16_t *port,
                             int numeric_only)
{
    unsigned long v = 0;
    const char *p = service;

    if (port == NULL)
        return EAI_FAIL;
    if (service == NULL || service[0] == '\0')
    {
        *port = 0;
        return 0;
    }
    if (!numeric_only)
    {
        if (strcmp(service, "http") == 0)
        {
            *port = 80;
            return 0;
        }
        if (strcmp(service, "https") == 0)
        {
            *port = 443;
            return 0;
        }
        if (strcmp(service, "domain") == 0)
        {
            *port = 53;
            return 0;
        }
    }
    while (*p != '\0')
    {
        if (*p < '0' || *p > '9')
            return numeric_only ? EAI_NONAME : EAI_SERVICE;
        v = v * 10u + (unsigned long)(*p - '0');
        if (v > 65535u)
            return EAI_SERVICE;
        p++;
    }
    *port = (uint16_t)v;
    return 0;
}

static int dns_err_to_eai(int e)
{
    switch (e)
    {
    case ENOENT:
        return EAI_NONAME;
    case ETIMEDOUT:
    case EAGAIN:
        return EAI_AGAIN;
    case ENOMEM:
        return EAI_MEMORY;
    case EINVAL:
    case EBADMSG:
    case EMSGSIZE:
        return EAI_FAIL;
    default:
        return EAI_FAIL;
    }
}

static void dns_free_addrinfo_list(struct addrinfo *head)
{
    while (head != NULL)
    {
        struct addrinfo *next = head->ai_next;

        if (head->ai_addr != NULL)
            free(head->ai_addr);
        if (head->ai_canonname != NULL)
            free(head->ai_canonname);
        free(head);
        head = next;
    }
}

void freeaddrinfo(struct addrinfo *res)
{
    dns_free_addrinfo_list(res);
}

int getaddrinfo(const char *node, const char *service,
                const struct addrinfo *hints, struct addrinfo **res)
{
    csos_dns_result_t result;
    struct addrinfo *head = NULL;
    struct addrinfo *tail = NULL;
    uint16_t port = 0;
    int flags = 0;
    int family = AF_UNSPEC;
    int socktype = 0;
    int protocol = 0;
    uint32_t count;
    uint32_t i;
    int rc;
    uint32_t numeric_ip = 0;

    if (res == NULL)
        return EAI_FAIL;
    *res = NULL;
    if (hints != NULL)
    {
        flags = hints->ai_flags;
        family = hints->ai_family;
        socktype = hints->ai_socktype;
        protocol = hints->ai_protocol;
    }
    if (family != AF_UNSPEC && family != AF_INET)
        return EAI_FAMILY;
    if ((flags & AI_NUMERICHOST) && node == NULL)
        return EAI_NONAME;

    rc = dns_parse_service(service, &port,
                           (flags & AI_NUMERICSERV) != 0);
    if (rc != 0)
        return rc;

    memset(&result, 0, sizeof(result));
    if (node == NULL)
    {
        result.addr_count = 1;
        result.addrs[0].ip_be = (flags & AI_PASSIVE) ? 0u : 0x7F000001u;
        result.addrs[0].ttl_sec = 0;
    }
    else if (dns_parse_ipv4(node, &numeric_ip) == 0)
    {
        result.addr_count = 1;
        result.addrs[0].ip_be = numeric_ip;
        result.addrs[0].ttl_sec = 0;
        dns_copy_str(result.addrs[0].name, DNS_NAME_MAX, node);
    }
    else if ((flags & AI_NUMERICHOST) != 0)
    {
        return EAI_NONAME;
    }
    else
    {
        if (node[0] == '\0')
            return EAI_NONAME;
        if (dns_resolve_ex(node, &result) != 0)
            return dns_err_to_eai(errno);
    }

    count = result.addr_count;
    if (count > DNS_MAX_ADDRS)
        count = DNS_MAX_ADDRS;
    if (count == 0)
        return EAI_NODATA;

    for (i = 0; i < count; i++)
    {
        struct addrinfo *ai;
        struct sockaddr_in *sa;

        ai = (struct addrinfo *)calloc(1, sizeof(*ai));
        sa = (struct sockaddr_in *)calloc(1, sizeof(*sa));
        if (ai == NULL || sa == NULL)
        {
            free(ai);
            free(sa);
            dns_free_addrinfo_list(head);
            return EAI_MEMORY;
        }
        sa->sin_family = AF_INET;
        sa->sin_port = htons(port);
        sa->sin_addr.s_addr = htonl(result.addrs[i].ip_be);
        ai->ai_flags = flags;
        ai->ai_family = AF_INET;
        ai->ai_socktype = socktype;
        ai->ai_protocol = protocol;
        ai->ai_addrlen = (socklen_t)sizeof(*sa);
        ai->ai_addr = (struct sockaddr *)sa;
        if (i == 0 && (flags & AI_CANONNAME) != 0 && node != NULL)
        {
            size_t n = strlen(node) + 1;
            ai->ai_canonname = (char *)malloc(n);
            if (ai->ai_canonname == NULL)
            {
                free(ai->ai_addr);
                free(ai);
                dns_free_addrinfo_list(head);
                return EAI_MEMORY;
            }
            memcpy(ai->ai_canonname, node, n);
        }
        if (tail != NULL)
            tail->ai_next = ai;
        else
            head = ai;
        tail = ai;
    }
    *res = head;
    return 0;
}

const char *gai_strerror(int errcode)
{
    switch (errcode)
    {
    case 0:
        return "Success";
    case EAI_BADFLAGS:
        return "Bad value for ai_flags";
    case EAI_NONAME:
        return "Name or service not known";
    case EAI_AGAIN:
        return "Temporary failure in name resolution";
    case EAI_FAIL:
        return "Non-recoverable failure in name resolution";
    case EAI_NODATA:
        return "No address associated with hostname";
    case EAI_FAMILY:
        return "ai_family not supported";
    case EAI_SOCKTYPE:
        return "ai_socktype not supported";
    case EAI_SERVICE:
        return "Servname not supported for ai_socktype";
    case EAI_ADDRFAMILY:
        return "Address family for hostname not supported";
    case EAI_MEMORY:
        return "Memory allocation failure";
    case EAI_SYSTEM:
        return "System error";
    case EAI_OVERFLOW:
        return "Argument buffer overflow";
    default:
        return "Unknown error";
    }
}
