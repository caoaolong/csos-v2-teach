#include "settings.h"
#include <stdio.h>
#include <errno.h>
#include <netcfg.h>
#include <system_defs.h>
#include <lang.h>
#include <timezone.h>
#include <widgets/utf8.h>


uint32_t g_wx;
uint32_t g_wy;
uint32_t g_ww;
uint32_t g_wh;
uint32_t g_cols;
uint32_t g_rows;
uint32_t g_cw = COMP_FONT_W;
uint32_t g_ch = COMP_FONT_H;

long g_sel = 0;
long g_section = 0;
long g_side_cols = -1; /* 分隔条拖动后的侧栏列数；<0=自动 */
char g_status[128];
int g_nrows = 0;

/* ---- 语言与文本 ---- */
enum
{
    STR_DISPLAY = 0,
    STR_NETWORK,
    STR_LANGUAGE,
    STR_CURRENT,
    STR_APPLY,
    STR_SAVE,
    STR_DHCP_AUTO,
    STR_STATIC_IP,
    STR_IP,
    STR_MASK,
    STR_GATEWAY,
    STR_DNS1,
    STR_DNS2,
    STR_APPLY_OK,
    STR_ERR_ENOMEM,
    STR_ERR_ENODEV,
    STR_ERR_EIO,
    STR_ERR_BADMODE,
    STR_NET_BAD_ADDR,
    STR_NET_BAD_MASK,
    STR_NET_BAD_GW,
    STR_NET_BAD_DNS,
    STR_NET_SAVE_FAILED,
    STR_NET_SAVED_DHCP,
    STR_NET_SAVED,
    STR_NET_SAVED_DHCP_FAIL,
    STR_NET_SAVED_APPLY_FAIL,
    STR_LANG_HINT,
    STR_LANG_EN,
    STR_LANG_ZH,
    STR_LANG_SAVED,
    STR_LANG_SAVE_FAILED,
    STR_TIME,
    STR_TZ_HINT,
    STR_TZ_LABEL,
    STR_TZ_BAD,
    STR_TZ_SAVED,
    STR_TZ_SAVE_FAILED
};

/* 每项：{English, 简体中文} */
static const char *const g_i18n[][2] = {
    {"Display", "显示"},
    {"Network", "网络"},
    {"Language", "语言"},
    {"(current)", "(当前)"},
    {"Apply", "应用"},
    {"Save", "保存"},
    {"DHCP (auto)", "DHCP (自动)"},
    {"Static IP", "静态 IP"},
    {"IP", "IP"},
    {"Mask", "子网掩码"},
    {"Gateway", "网关"},
    {"DNS 1", "DNS 1"},
    {"DNS 2", "DNS 2"},
    {"ok, rebuilding...", "成功，正在重建..."},
    {"too big for video memory", "分辨率过大，显存不足"},
    {"no modeset backend", "无显示模式切换后端"},
    {"hardware refused", "硬件拒绝切换"},
    {"bad mode", "不支持的模式"},
    {"bad IP/mask/gw", "IP/掩码/网关格式错误"},
    {"bad mask", "子网掩码无效"},
    {"gw not in subnet", "网关不在子网内"},
    {"bad DNS", "DNS 格式错误"},
    {"save failed", "保存失败"},
    {"saved & DHCP applied", "已保存，DHCP 已应用"},
    {"saved & applied", "已保存并应用"},
    {"saved (DHCP failed)", "已保存（DHCP 失败）"},
    {"saved (apply failed)", "已保存（应用失败）"},
    {"Choose language. Changes apply immediately.", "选择界面语言，更改立即生效并自动保存。"},
    {"English", "English"},
    {"简体中文", "简体中文"},
    {"Language saved", "语言设置已保存"},
    {"Failed to save language", "语言设置保存失败"},
    {"Time", "时间"},
    {"Enter UTC offset, e.g. +8, -5, +5:30", "输入 UTC 偏移量，例如 +8、-5、+5:30"},
    {"UTC offset", "UTC 偏移"},
    {"Invalid timezone offset", "时区偏移格式错误"},
    {"Timezone saved", "时区设置已保存"},
    {"Failed to save timezone", "时区设置保存失败"},
};

int g_lang = 0; /* 0=English 1=简体中文 */
static int g_tz_minutes = CSOS_TZ_DEFAULT_MINUTES;
static char g_tz_buf[16] = "+08:00";
static cw_input_t g_tz_in;
static int g_tz_inited = 0;

static const char *tr(int id)
{
    if (id < 0 || (unsigned long)id >= sizeof(g_i18n) / sizeof(g_i18n[0]))
        return "";
    return g_i18n[id][g_lang ? 1 : 0];
}

static const char *const g_sections_en[SET_NSECTIONS] = {
    "Display",
    "Network",
    "Language",
    "Time",
};
static const char *const g_sections_zh[SET_NSECTIONS] = {
    "显示",
    "网络",
    "语言",
    "时间",
};
static const char *const *g_sections = g_sections_en;
static const uint8_t g_sec_icons[SET_NSECTIONS] = {
    CW_ICON_PC,
    CW_ICON_NONE,
    CW_ICON_NONE,
    CW_ICON_NONE,
};

static void lang_apply(void)
{
    g_sections = g_lang ? g_sections_zh : g_sections_en;
}

static uint32_t g_apply_x0;
static uint32_t g_apply_y0;
static uint32_t g_apply_x1;
static uint32_t g_apply_y1;

/* 侧栏布局：默认宽取窗口的三分之一，夹在 [12,24] 列之间，并保证主面板
   至少剩 16 列；分隔条拖动后用 g_side_cols（列数）覆盖，下限 8 列；
   行列都按当前字号折算。 */
static void layout_sidebar(cw_sidebar_t *sb)
{
    uint32_t cols = g_cols;
    uint32_t req;
    uint32_t side_w;

    if (g_side_cols >= 0)
        req = (uint32_t)g_side_cols;
    else
    {
        req = cols / 3;
        if (req < 12)
            req = 12;
        if (req > 24)
            req = 24;
    }
    if (req < 8)
        req = 8;
    side_w = req * g_cw;
    while (side_w + 16 * g_cw > g_ww && side_w > 8 * g_cw)
        side_w -= g_cw;
    cw_sidebar_init(sb, 0, 0, g_ww, g_wh, side_w, (uint8_t)g_cw,
                    (uint8_t)g_ch);
    sb->items = g_sections;
    sb->icons = g_sec_icons;
    sb->nitems = SET_NSECTIONS;
    if (g_section < 0 || (unsigned long)g_section >= sb->nitems)
        g_section = 0;
    sb->sel = g_section;
    sb->hover = -1;
}

long ui_sidebar_hit(uint32_t x, uint32_t y)
{
    cw_sidebar_t sb;

    layout_sidebar(&sb);
    return cw_sidebar_hit(&sb, x, y);
}

int ui_div_hit(uint32_t x, uint32_t y)
{
    cw_sidebar_t sb;

    layout_sidebar(&sb);
    return cw_sidebar_div_hit(&sb, x, y, g_cw);
}

/* 拖动分隔条：x 为窗口内横坐标；按列吸附，变化才回 1（需重绘） */
int ui_drag_to(uint32_t x)
{
    long cols = (long)((x + g_cw / 2) / g_cw);
    long lo = 8;
    long hi = (long)g_cols - 16;

    if (hi < lo)
        hi = lo;
    if (cols < lo)
        cols = lo;
    if (cols > hi)
        cols = hi;
    if (cols == g_side_cols)
        return 0;
    g_side_cols = cols;
    return 1;
}

static const uint32_t g_modes[][2] = {
    {1920, 1080},
    {1600, 900},
    {1280, 1024},
    {1280, 720},
    {1024, 768},
    {800, 600},
};
#define SET_NMODES_ARR (sizeof(g_modes) / sizeof(g_modes[0]))
typedef char set_nmodes_check[(SET_NMODES_ARR == SET_NMODES) ? 1 : -1];

void cw_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    (void)send_fill(x, y, w, h, color);
}

void cw_text(uint32_t x, uint32_t y, uint32_t color,
             const char *s, unsigned long n)
{
    (void)send_text(x, y, color, s, n);
}

int send_fill(uint32_t x, uint32_t y, uint32_t w, uint32_t h, uint32_t color)
{
    uint8_t p[20];

    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)w;
    p[9] = (uint8_t)(w >> 8);
    p[10] = (uint8_t)(w >> 16);
    p[11] = (uint8_t)(w >> 24);
    p[12] = (uint8_t)h;
    p[13] = (uint8_t)(h >> 8);
    p[14] = (uint8_t)(h >> 16);
    p[15] = (uint8_t)(h >> 24);
    p[16] = (uint8_t)color;
    p[17] = (uint8_t)(color >> 8);
    p[18] = (uint8_t)(color >> 16);
    p[19] = (uint8_t)(color >> 24);
    return (int)comp_send(g_cmdfd, COMP_MSG_FILL, p, sizeof(p));
}

int send_text(uint32_t x, uint32_t y, uint32_t color,
              const char *s, unsigned long n)
{
    uint8_t p[14 + 64];
    unsigned long i;

    if (n > 64)
        n = 64;
    p[0] = (uint8_t)x;
    p[1] = (uint8_t)(x >> 8);
    p[2] = (uint8_t)(x >> 16);
    p[3] = (uint8_t)(x >> 24);
    p[4] = (uint8_t)y;
    p[5] = (uint8_t)(y >> 8);
    p[6] = (uint8_t)(y >> 16);
    p[7] = (uint8_t)(y >> 24);
    p[8] = (uint8_t)color;
    p[9] = (uint8_t)(color >> 8);
    p[10] = (uint8_t)(color >> 16);
    p[11] = (uint8_t)(color >> 24);
    p[12] = (uint8_t)n;
    p[13] = (uint8_t)(n >> 8);
    for (i = 0; i < n; i++)
        p[14 + i] = (uint8_t)s[i];
    return (int)comp_send(g_cmdfd, COMP_MSG_TEXT, p, 14 + n);
}

static unsigned long put_dec(char *out, uint32_t v)
{
    char rev[10];
    unsigned long n = 0;
    int ni = 0;

    if (v == 0)
        rev[ni++] = '0';
    while (v > 0)
    {
        rev[ni++] = (char)('0' + v % 10);
        v /= 10;
    }
    while (ni > 0)
        out[n++] = rev[--ni];
    return n;
}

static int draw_title(uint32_t x0, uint32_t y0)
{
    unsigned long n = 0;
    const char *t;

    if (g_section < 0 || (unsigned long)g_section >= SET_NSECTIONS)
        return 0;
    t = g_sections[g_section];
    while (t[n] != '\0')
        n++;
    if (x0 >= g_ww || y0 >= g_wh)
        return 0;
    return send_text(x0, y0, 0x00FFFFFFu, t, n);
}

static int draw_modes(uint32_t x0, uint32_t y0, uint32_t w)
{
    unsigned long i;

    for (i = 0; i < SET_NMODES; i++)
    {
        cw_row_t r;
        char label[32];
        unsigned long n = 0;
        int cur;

        cw_row_init(&r, x0, y0 + (uint32_t)i * g_ch, w, g_ch,
                    (uint8_t)g_cw, (uint8_t)g_ch);
        r.icon_bg = SET_BG;
        label[n++] = (i == (unsigned long)g_sel) ? '*' : ' ';
        label[n++] = ' ';
        n += put_dec(label + n, g_modes[i][0]);
        label[n++] = 'x';
        n += put_dec(label + n, g_modes[i][1]);
        cur = (g_modes[i][0] == g_ww && g_modes[i][1] == g_wh);
        label[n] = '\0';
        r.text = label;
        r.sub = cur ? tr(STR_CURRENT) : NULL;
        r.fg = cur ? 0x0066CCFFu : 0x00E8E8E8u;
        r.state = (i == (unsigned long)g_sel) ? CW_ROW_SELECTED
                                              : CW_ROW_IDLE;
        cw_row_paint(&r);
        (void)cur;
    }
    return 0;
}

/* ---- 网络配置（/etc/network.conf 落盘 + 内核 netcfg 运行时应用） ---- */
#define NET_CONF_PATH "/etc/network.conf"
#define NET_NFIELDS 5
#define NET_FOCUS_SAVE (2 + NET_NFIELDS)

bool g_net_dhcp = 1;
static char g_net_bufs[NET_NFIELDS][16] = {
    "192.168.70.2",
    "255.255.255.0",
    "192.168.70.1",
    "",
    "",
};
static const int g_net_label_ids[NET_NFIELDS] = {
    STR_IP,
    STR_MASK,
    STR_GATEWAY,
    STR_DNS1,
    STR_DNS2,
};
static cw_input_t g_net_in[NET_NFIELDS];
static bool g_net_inited = 0;
long g_net_focus = 0; /* 0=DHCP 1=Static 2..6=输入 7=Save */
static uint32_t g_save_x0;
static uint32_t g_save_y0;
static uint32_t g_save_x1;
static uint32_t g_save_y1;

static void net_inputs_ensure(void)
{
    unsigned long i;

    if (g_net_inited)
        return;
    g_net_inited = 1;
    for (i = 0; i < NET_NFIELDS; i++)
        cw_input_init(&g_net_in[i], 0, 0, 0, 0, g_net_bufs[i],
                      sizeof(g_net_bufs[i]), (uint8_t)g_cw, (uint8_t)g_ch);
}

static int net_is_digit_dot(char c)
{
    return (c >= '0' && c <= '9') || c == '.';
}

static int net_is_dnschar(char c)
{
    return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') ||
           (c >= 'A' && c <= 'Z') || c == '.' || c == '-';
}

/* 喂字符给当前聚焦的输入框（按字段过滤）；返回 1=吃掉了 */
int ui_net_type(uint16_t code)
{
    int fi = (int)g_net_focus - 2;
    char ch;

    if (fi < 0 || fi >= (int)NET_NFIELDS)
        return 0;
    /* DHCP 模式下所有字段都由租约决定，禁止手改，避免保存后又被租约覆盖 */
    if (g_net_dhcp)
        return 0;
    if (code == INPUT_KEY_BACKSPACE)
    {
        cw_input_backspace(&g_net_in[fi]);
        return 1;
    }
    if (code == INPUT_KEY_DELETE)
    {
        cw_input_delete(&g_net_in[fi]);
        return 1;
    }
    if (code == INPUT_KEY_LEFT)
    {
        cw_input_move_left(&g_net_in[fi]);
        return 1;
    }
    if (code == INPUT_KEY_RIGHT)
    {
        cw_input_move_right(&g_net_in[fi]);
        return 1;
    }
    ch = input_key_to_ascii(code);
    if (ch == 0)
        return 0;
    if (fi < 3)
    {
        if (!net_is_digit_dot(ch))
            return 0;
    }
    else if (!net_is_dnschar(ch))
    {
        return 0;
    }
    if (cw_input_putc(&g_net_in[fi], ch) == 0)
        return 0;
    return 1;
}

/* 输入法提交的 Unicode 字符：当前字段均为 IP/DNS，只接受 ASCII 合法字符 */
int ui_net_text_cp(uint32_t cp)
{
    int fi = (int)g_net_focus - 2;
    char ch;

    if (fi < 0 || fi >= (int)NET_NFIELDS)
        return 0;
    if (g_net_dhcp)
        return 0;
    if (cp < 0x20u || cp >= 0x80u || cp == 0x7Fu)
        return 0;
    ch = (char)cp;
    if (fi < 3)
    {
        if (!net_is_digit_dot(ch))
            return 0;
    }
    else if (!net_is_dnschar(ch))
    {
        return 0;
    }
    if (cw_input_putc(&g_net_in[fi], ch) == 0)
        return 0;
    return 1;
}

/* dotted quad 校验：1=合法 */
static int net_is_quad(const char *s)
{
    int parts = 0;
    int digits = 0;
    unsigned long v = 0;
    int i = 0;

    if (s == NULL || s[0] == '\0')
        return 0;
    for (;;)
    {
        char c = s[i];

        if (c >= '0' && c <= '9')
        {
            v = v * 10 + (unsigned long)(c - '0');
            if (v > 255 || ++digits > 3)
                return 0;
            i++;
            continue;
        }
        if (c != '.' && c != '\0')
            return 0;
        if (digits == 0)
            return 0;
        parts++;
        digits = 0;
        v = 0;
        if (c == '\0')
            break;
        i++;
    }
    return parts == 4;
}

static int net_is_dnsname(const char *s)
{
    int i = 0;

    if (s == NULL)
        return 0;
    while (s[i] != '\0')
    {
        if (!net_is_dnschar(s[i]))
            return 0;
        i++;
    }
    return 1;
}

static void net_status(const char *m)
{
    unsigned long i = 0;

    while (m[i] != '\0' && i + 1 < sizeof(g_status))
    {
        g_status[i] = m[i];
        i++;
    }
    g_status[i] = '\0';
}

static int net_write_all(int fd, const char *s)
{
    unsigned long n = 0;
    unsigned long i;

    while (s[n] != '\0')
        n++;
    for (i = 0; i < n;)
    {
        long r = write(fd, s + i, n - i);

        if (r <= 0)
            return -1;
        i += (unsigned long)r;
    }
    return 0;
}

/* ---- 系统配置：/etc/system.cfg 同时保存 language 与 timezone ---- */
static int system_cfg_save(int lang, int tz_minutes)
{
    char line[32];
    char tz[16];
    unsigned long n = 0;
    int fd;

    (void)mkdir("/etc", 0755);
    fd = open(CSOS_SYSTEM_CFG_PATH, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
        return -1;
    line[n++] = 'l';
    line[n++] = 'a';
    line[n++] = 'n';
    line[n++] = 'g';
    line[n++] = 'u';
    line[n++] = 'a';
    line[n++] = 'g';
    line[n++] = 'e';
    line[n++] = '=';
    line[n++] = lang ? 'z' : 'e';
    line[n++] = lang ? 'h' : 'n';
    line[n++] = '\n';
    line[n] = '\0';
    if (net_write_all(fd, line) != 0)
    {
        close(fd);
        return -1;
    }
    csos_timezone_format(tz_minutes, tz, sizeof(tz));
    n = 0;
    {
        static const char prefix[] = "timezone=";
        unsigned long k = 0;

        while (prefix[k] != '\0')
            line[n++] = prefix[k++];
    }
    {
        unsigned long k = 0;

        while (tz[k] != '\0' && n + 1 < sizeof(line))
            line[n++] = tz[k++];
    }
    line[n++] = '\n';
    line[n] = '\0';
    if (net_write_all(fd, line) != 0)
    {
        close(fd);
        return -1;
    }
    close(fd);
    return 0;
}

void ui_lang_load(void)
{
    g_lang = csos_lang_load();
    lang_apply();
}

void ui_lang_set_remote(int lang)
{
    if (lang < 0)
        lang = 0;
    if (lang > 1)
        lang = 1;
    if (lang == g_lang)
        return;
    g_lang = lang;
    lang_apply();
    g_status[0] = '\0';
}

int ui_lang_select(int lang)
{
    uint8_t lv;

    if (lang < 0)
        lang = 0;
    if (lang > 1)
        lang = 1;
    if (lang == g_lang)
        return 0;
    g_lang = lang;
    lang_apply();
    if (system_cfg_save(g_lang, g_tz_minutes) == 0)
        net_status(tr(STR_LANG_SAVED));
    else
        net_status(tr(STR_LANG_SAVE_FAILED));
    lv = (uint8_t)g_lang;
    (void)comp_send(g_cmdfd, COMP_MSG_SET_LOCALE, &lv, 1);
    return 1;
}

long ui_lang_at(int cy)
{
    uint32_t y0;
    long r;

    if (cy < 0 || g_ch == 0)
        return -1;
    y0 = 4 * g_ch;
    if ((uint32_t)cy < y0)
        return -1;
    r = (long)(((uint32_t)cy - y0) / g_ch);
    if (r < 0 || r > 1)
        return -1;
    return r;
}

/* ---- 时区设置 ---- */
static void tz_input_ensure(void)
{
    if (g_tz_inited)
        return;
    g_tz_inited = 1;
    cw_input_init(&g_tz_in, 0, 0, 0, 0, g_tz_buf, sizeof(g_tz_buf),
                  (uint8_t)g_cw, (uint8_t)g_ch);
    g_tz_in.focused = 1;
}

static int tz_char_ok(char c)
{
    return (c >= '0' && c <= '9') || c == ':' || c == '+' || c == '-';
}

int ui_tz_type(uint16_t code)
{
    char ch;

    if (g_section != 3)
        return 0;
    tz_input_ensure();
    if (code == INPUT_KEY_BACKSPACE)
    {
        cw_input_backspace(&g_tz_in);
        return 1;
    }
    if (code == INPUT_KEY_DELETE)
    {
        cw_input_delete(&g_tz_in);
        return 1;
    }
    if (code == INPUT_KEY_LEFT)
    {
        cw_input_move_left(&g_tz_in);
        return 1;
    }
    if (code == INPUT_KEY_RIGHT)
    {
        cw_input_move_right(&g_tz_in);
        return 1;
    }
    ch = input_key_to_ascii(code);
    if (ch == 0 || !tz_char_ok(ch))
        return 0;
    return cw_input_putc(&g_tz_in, ch) != 0;
}

int ui_tz_text_cp(uint32_t cp)
{
    if (g_section != 3 || cp >= 0x80u || !tz_char_ok((char)cp))
        return 0;
    tz_input_ensure();
    return cw_input_putc(&g_tz_in, (char)cp) != 0;
}

int ui_tz_input_at(int cx, int cy)
{
    if (cx < 0 || cy < 0)
        return 0;
    tz_input_ensure();
    return cw_input_hit(&g_tz_in, (uint32_t)cx, (uint32_t)cy);
}

void ui_tz_load(void)
{
    g_tz_minutes = csos_timezone_load();
    if (g_tz_minutes < CSOS_TZ_MIN_MINUTES)
        g_tz_minutes = CSOS_TZ_MIN_MINUTES;
    if (g_tz_minutes > CSOS_TZ_MAX_MINUTES)
        g_tz_minutes = CSOS_TZ_MAX_MINUTES;
    csos_timezone_format(g_tz_minutes, g_tz_buf, sizeof(g_tz_buf));
    g_tz_inited = 0;
    tz_input_ensure();
}

int ui_tz_do_save(void)
{
    int parsed;

    if (csos_timezone_parse(g_tz_buf, &parsed) != 0)
    {
        net_status(tr(STR_TZ_BAD));
        return 0;
    }
    if (system_cfg_save(g_lang, parsed) != 0)
    {
        net_status(tr(STR_TZ_SAVE_FAILED));
        return 0;
    }
    g_tz_minutes = parsed;
    csos_timezone_format(g_tz_minutes, g_tz_buf, sizeof(g_tz_buf));
    g_tz_inited = 0;
    tz_input_ensure();
    net_status(tr(STR_TZ_SAVED));
    (void)comp_send_timezone(g_cmdfd, g_tz_minutes);
    return 0;
}

/* 大端序 IPv4 <-> "a.b.c.d"；quad 已由 net_is_quad 校验 */
static uint32_t net_quad_be(const char *s)
{
    uint32_t v = 0;
    unsigned long part = 0;
    int i = 0;

    for (;;)
    {
        char c = s[i++];

        if (c >= '0' && c <= '9')
        {
            part = part * 10u + (unsigned long)(c - '0');
            continue;
        }
        v = (v << 8) | (uint32_t)part;
        part = 0;
        if (c == '\0')
            break;
    }
    return v;
}

static void net_quad_text(uint32_t be, char *out)
{
    unsigned long o = 0;
    int shift;

    for (shift = 24; shift >= 0; shift -= 8)
    {
        unsigned int v = (unsigned int)((be >> shift) & 0xFFu);

        if (v >= 100)
            out[o++] = (char)('0' + v / 100);
        if (v >= 10)
            out[o++] = (char)('0' + (v / 10) % 10);
        out[o++] = (char)('0' + v % 10);
        if (shift != 0)
            out[o++] = '.';
    }
    out[o] = '\0';
}

static void net_show_runtime(void);

/* 静态配置立即生效；DHCP 模式由内核重新执行发现/请求并应用租约。
 * 成功 1，失败 0。 */
static int net_apply_runtime(void)
{
    csos_netcfg_t c;

    if (g_net_dhcp)
    {
        if (netcfg_get(&c) != 0)
            return 0;
        c.dhcp = 1;
        c._pad[0] = 0;
        c._pad[1] = 0;
        c._pad[2] = 0;
        return netcfg_set(&c) == 0;
    }
    c.ip = net_quad_be(g_net_bufs[0]);
    c.mask = net_quad_be(g_net_bufs[1]);
    c.gw = net_quad_be(g_net_bufs[2]);
    c.dns1 = net_is_quad(g_net_bufs[3]) ? net_quad_be(g_net_bufs[3]) : 0;
    c.dns2 = net_is_quad(g_net_bufs[4]) ? net_quad_be(g_net_bufs[4]) : 0;
    c.dhcp = 0;
    c._pad[0] = 0;
    c._pad[1] = 0;
    c._pad[2] = 0;
    return netcfg_set(&c) == 0;
}

int ui_net_do_save(void)
{
    int fd;
    unsigned long i;
    static const char *const keys[2 + NET_NFIELDS] = {
        "dhcp", "mode", "ip", "mask", "gw", "dns1", "dns2",
    };
    char line[32];
    unsigned long n;

    if (!g_net_dhcp)
    {
        if (!net_is_quad(g_net_bufs[0]) || !net_is_quad(g_net_bufs[1]) ||
            !net_is_quad(g_net_bufs[2]))
        {
            net_status(tr(STR_NET_BAD_ADDR));
            return 0;
        }
        {
            uint32_t ip = net_quad_be(g_net_bufs[0]);
            uint32_t mask = net_quad_be(g_net_bufs[1]);
            uint32_t gw = net_quad_be(g_net_bufs[2]);

            if (mask == 0)
            {
                net_status(tr(STR_NET_BAD_MASK));
                return 0;
            }
            if ((gw & mask) != (ip & mask))
            {
                net_status(tr(STR_NET_BAD_GW));
                return 0;
            }
        }
    }
    for (i = 3; i < NET_NFIELDS; i++)
    {
        if (g_net_bufs[i][0] != '\0' && !net_is_dnsname(g_net_bufs[i]))
        {
            net_status(tr(STR_NET_BAD_DNS));
            return 0;
        }
    }
    (void)mkdir("/etc", 0755);
    fd = open(NET_CONF_PATH, O_WRONLY | O_CREAT | O_TRUNC);
    if (fd < 0)
    {
        net_status(tr(STR_NET_SAVE_FAILED));
        return 0;
    }
    n = 0;
    line[n++] = 'd';
    line[n++] = 'h';
    line[n++] = 'c';
    line[n++] = 'p';
    line[n++] = '=';
    line[n++] = (char)('0' + (g_net_dhcp ? 1 : 0));
    line[n++] = '\n';
    line[n] = '\0';
    if (net_write_all(fd, line) != 0)
    {
        close(fd);
        net_status(tr(STR_NET_SAVE_FAILED));
        return 0;
    }
    {
        static const char *vals[NET_NFIELDS];

        for (i = 0; i < NET_NFIELDS; i++)
            vals[i] = g_net_bufs[i];
        for (i = 0; i < NET_NFIELDS; i++)
        {
            unsigned long k = 0;
            const char *key = keys[2 + i];
            const char *val = vals[i];

            while (*key != '\0' && k + 1 < sizeof(line))
                line[k++] = *key++;
            if (k + 1 < sizeof(line))
                line[k++] = '=';
            while (*val != '\0' && k + 1 < sizeof(line))
                line[k++] = *val++;
            if (k + 1 < sizeof(line))
                line[k++] = '\n';
            line[k] = '\0';
            if (net_write_all(fd, line) != 0)
            {
                close(fd);
                net_status(tr(STR_NET_SAVE_FAILED));
                return 0;
            }
        }
    }
    close(fd);
    if (net_apply_runtime())
    {
        if (g_net_dhcp)
            net_show_runtime();
        net_status(tr(g_net_dhcp ? STR_NET_SAVED_DHCP : STR_NET_SAVED));
    }
    else
    {
        net_status(tr(g_net_dhcp ? STR_NET_SAVED_DHCP_FAIL
                                 : STR_NET_SAVED_APPLY_FAIL));
    }
    return 0;
}

/* 显示内核实际生效的 IP/掩码/网关（文件缺失或非法时尤其有用）。
 * DNS 仍以文件文本为准，因为内核只接受 IPv4。 */
static void net_show_runtime(void)
{
    csos_netcfg_t c;

    if (netcfg_get(&c) != 0 || c.ip == 0)
        return;
    net_quad_text(c.ip, g_net_bufs[0]);
    net_quad_text(c.mask, g_net_bufs[1]);
    net_quad_text(c.gw, g_net_bufs[2]);
    if (c.dns1 != 0)
        net_quad_text(c.dns1, g_net_bufs[3]);
    else
        g_net_bufs[3][0] = '\0';
    if (c.dns2 != 0)
        net_quad_text(c.dns2, g_net_bufs[4]);
    else
        g_net_bufs[4][0] = '\0';
    g_net_dhcp = c.dhcp ? 1 : 0;
}

void ui_net_load(void)
{
    int fd;
    char buf[256];
    unsigned long n = 0;
    unsigned long i = 0;

    fd = open(NET_CONF_PATH, O_RDONLY);
    if (fd < 0)
    {
        net_show_runtime();
        return;
    }
    for (;;)
    {
        long r = read(fd, buf + n, sizeof(buf) - 1 - n);

        if (r <= 0)
            break;
        n += (unsigned long)r;
        if (n + 1 >= sizeof(buf))
            break;
    }
    close(fd);
    buf[n] = '\0';
    if (n == 0)
    {
        net_show_runtime();
        return;
    }
    /* 逐行 k=v 解析；只认已知键 */
    while (i < n)
    {
        unsigned long ls = i;
        unsigned long le = i;

        while (le < n && buf[le] != '\n')
            le++;
        {
            unsigned long eq = ls;

            while (eq < le && buf[eq] != '=')
                eq++;
            if (eq < le)
            {
                buf[le] = '\0';
                if (eq - ls == 4 && buf[ls] == 'd' && buf[ls + 1] == 'h' &&
                    buf[ls + 2] == 'c' && buf[ls + 3] == 'p')
                {
                    g_net_dhcp = buf[eq + 1] == '1' ? 1 : 0;
                }
                else
                {
                    static const char *const fkeys[NET_NFIELDS] = {
                        "ip", "mask", "gw", "dns1", "dns2",
                    };
                    unsigned long f;

                    for (f = 0; f < NET_NFIELDS; f++)
                    {
                        unsigned long kl = 0;
                        const char *fk = fkeys[f];

                        while (fk[kl] != '\0')
                            kl++;
                        if (eq - ls == kl)
                        {
                            unsigned long k;

                            for (k = 0; k < kl; k++)
                            {
                                if (buf[ls + k] != fk[k])
                                    break;
                            }
                            if (k == kl)
                            {
                                unsigned long v = 0;
                                const char *vs = buf + eq + 1;

                                while (*vs != '\0' &&
                                       v + 1 < sizeof(g_net_bufs[f]))
                                    g_net_bufs[f][v++] = *vs++;
                                g_net_bufs[f][v] = '\0';
                            }
                        }
                    }
                }
                buf[le] = '\n';
            }
        }
        i = le + 1;
    }
    /* DHCP 模式下显示内核实际获得的租约信息（含 DNS） */
    if (g_net_dhcp)
        net_show_runtime();
}

static int draw_save(uint32_t x0, uint32_t y0, uint32_t w)
{
    cw_panel_t p;
    uint32_t bw = 12 * g_cw;
    uint32_t bh = g_ch;

    if (x0 + bw > g_ww)
        bw = g_ww > x0 ? g_ww - x0 : 0;
    if (bw < 2 || bh < 2)
        return 0;
    cw_panel_init(&p, x0, y0, bw, bh, (uint8_t)g_cw);
    p.base = 0x00303030u;
    p.border = 0x003A3A3Au;
    p.hi = 0x002F2F2Fu;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    g_save_x0 = x0;
    g_save_y0 = y0;
    g_save_x1 = x0 + bw;
    g_save_y1 = y0 + bh;
    {
        const char *t = tr(STR_SAVE);
        unsigned long n = cw_strlen(t);
        uint32_t tw = cw_disp_cells(t, n) * g_cw;
        uint32_t tx = x0 + (bw > tw ? (bw - tw) / 2 : 0);

        cw_text(tx, y0, 0x00FFFFFFu, t, n);
    }
    return 0;
}

static int draw_network(uint32_t x0, uint32_t y0, uint32_t w)
{
    unsigned long i;
    uint32_t y;
    cw_radio_t rr;

    net_inputs_ensure();
    y = y0 + 2 * g_ch;
    cw_radio_init(&rr, x0, y, w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
    rr.text = tr(STR_DHCP_AUTO);
    rr.checked = g_net_dhcp ? 1 : 0;
    rr.focused = g_net_focus == 0 ? 1 : 0;
    rr.bg = SET_BG;
    cw_radio_paint(&rr);
    y += g_ch;
    cw_radio_init(&rr, x0, y, w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
    rr.text = tr(STR_STATIC_IP);
    rr.checked = g_net_dhcp ? 0 : 1;
    rr.focused = g_net_focus == 1 ? 1 : 0;
    rr.bg = SET_BG;
    cw_radio_paint(&rr);
    y += 2 * g_ch;
    for (i = 0; i < NET_NFIELDS; i++)
    {
        unsigned long ln = 0;
        uint32_t ix;
        uint32_t iw;

        const char *lab = tr(g_net_label_ids[i]);

        while (lab[ln] != '\0')
            ln++;
        cw_text(x0, y, 0x00E8E8E8u, lab, ln);
        ix = x0 + 9 * g_cw;
        iw = x0 + w > ix + 4 * g_cw ? x0 + w - ix : 4 * g_cw;
        cw_input_init(&g_net_in[i], ix, y, iw, g_ch, g_net_bufs[i],
                      sizeof(g_net_bufs[i]), (uint8_t)g_cw, (uint8_t)g_ch);
        /* init 会重读 buf 内容；保留光标 */
        g_net_in[i].focused = g_net_focus == (long)(2 + i) ? 1 : 0;
        g_net_in[i].muted = g_net_dhcp ? 1 : 0;
        cw_input_paint(&g_net_in[i]);
        y += g_ch;
    }
    y += g_ch;
    if (draw_save(x0, y, w) != 0)
        return -1;
    return 0;
}

static int draw_language(uint32_t x0, uint32_t y0, uint32_t w)
{
    const char *hint = tr(STR_LANG_HINT);
    unsigned long hn = cw_strlen(hint);
    uint32_t y = y0 + 2 * g_ch;
    int i;

    cw_text(x0, y, 0x00888888u, hint, hn);
    y += 2 * g_ch;
    for (i = 0; i < 2; i++)
    {
        cw_radio_t rr;

        cw_radio_init(&rr, x0, y, w, g_ch, (uint8_t)g_cw, (uint8_t)g_ch);
        rr.text = tr(i == 0 ? STR_LANG_EN : STR_LANG_ZH);
        rr.checked = g_lang == i ? 1 : 0;
        rr.focused = g_lang == i ? 1 : 0;
        rr.bg = SET_BG;
        cw_radio_paint(&rr);
        y += g_ch;
    }
    return 0;
}

static int draw_timezone(uint32_t x0, uint32_t y0, uint32_t w)
{
    const char *hint = tr(STR_TZ_HINT);
    const char *lab = tr(STR_TZ_LABEL);
    uint32_t y = y0 + 2 * g_ch;
    uint32_t ix;
    uint32_t iw;

    cw_text(x0, y, 0x00888888u, hint, cw_strlen(hint));
    y += 2 * g_ch;
    cw_text(x0, y, 0x00E8E8E8u, lab, cw_strlen(lab));
    ix = x0 + 14 * g_cw;
    if (ix + 4 * g_cw > x0 + w)
        ix = x0 + 9 * g_cw;
    if (ix + 4 * g_cw > x0 + w)
        ix = x0;
    iw = x0 + w > ix + 4 * g_cw ? x0 + w - ix : 4 * g_cw;
    tz_input_ensure();
    cw_input_init(&g_tz_in, ix, y, iw, g_ch, g_tz_buf, sizeof(g_tz_buf),
                  (uint8_t)g_cw, (uint8_t)g_ch);
    g_tz_in.focused = 1;
    cw_input_paint(&g_tz_in);
    y += 2 * g_ch;
    if (draw_save(x0, y, w) != 0)
        return -1;
    return 0;
}

static int draw_apply(uint32_t x0, uint32_t y0)
{
    cw_panel_t p;
    uint32_t bw = 12 * g_cw;
    uint32_t bh = g_ch;
    uint32_t bx = x0;

    if (bx + bw > g_ww)
        bw = g_ww > bx ? g_ww - bx : 0;
    cw_panel_init(&p, bx, y0, bw, bh, (uint8_t)g_cw);
    p.base = 0x00303030u;
    p.border = 0x003A3A3Au;
    p.hi = 0x002F2F2Fu;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    g_apply_x0 = bx;
    g_apply_y0 = y0;
    g_apply_x1 = bx + bw;
    g_apply_y1 = y0 + bh;
    {
        const char *t = tr(STR_APPLY);
        unsigned long n = cw_strlen(t);
        uint32_t tw = cw_disp_cells(t, n) * g_cw;
        uint32_t tx = bx + (bw > tw ? (bw - tw) / 2 : 0);

        cw_text(tx, y0, 0x00FFFFFFu, t, n);
    }
    return 0;
}

static int draw_status(uint32_t y0)
{
    cw_panel_t p;
    unsigned long n = 0;

    cw_panel_init(&p, 0, y0, g_ww, g_ch, (uint8_t)g_cw);
    p.base = 0x002B2B2Bu;
    p.surround = SET_BG;
    cw_panel_paint(&p);
    while (g_status[n] != '\0' && n + 1 < sizeof(g_status))
        n++;
    if (n == 0)
        return 0;
    return send_text(4, y0, 0x00888888u, g_status, n);
}

long ui_net_row_at(int cy)
{
    cw_sidebar_t sb;
    uint32_t y0;
    long r;

    if (cy < 0 || g_ch == 0)
        return -1;
    layout_sidebar(&sb);
    y0 = sb.pane_y;
    if ((uint32_t)cy < y0 + 2 * g_ch)
        return -1;
    r = (long)(((uint32_t)cy - y0 - 2 * g_ch) / g_ch);
    if (r < 0 || r > 9)
        return -1;
    if (r <= 1)
        return r;
    if (r >= 3 && r <= 7)
        return r - 1;
    if (r == 9)
        return 7;
    return -1;
}

int ui_save_at(int cx, int cy)
{
    uint32_t ux = (uint32_t)(cx < 0 ? 0 : cx);
    uint32_t uy = (uint32_t)(cy < 0 ? 0 : cy);

    return ux >= g_save_x0 && ux < g_save_x1 && uy >= g_save_y0 &&
           uy < g_save_y1;
}

/* hit test：返回命中的网络输入框序号，未命中 -1（坐标相对客户区） */
int ui_net_input_at(int cx, int cy)
{
    unsigned long i;

    if (cx < 0 || cy < 0)
        return -1;
    net_inputs_ensure();
    for (i = 0; i < NET_NFIELDS; i++)
    {
        if (cw_input_hit(&g_net_in[i], (uint32_t)cx, (uint32_t)cy))
            return (int)i;
    }
    return -1;
}

long ui_row_at(int cy)
{
    long r;
    uint32_t modes_y0;

    if (cy < 0 || g_ch == 0)
        return -1;
    /* 与 full_redraw 一致：标题占 2 行，模式列表从此起 */
    modes_y0 = 2 * g_ch;
    if ((uint32_t)cy < modes_y0)
        return -1;
    r = (long)(((uint32_t)cy - modes_y0) / g_ch) + 1;
    if (r < 1 || r > (long)SET_NMODES)
        return -1;
    return r;
}

int ui_apply_at(int cx, int cy)
{
    uint32_t ux = (uint32_t)(cx < 0 ? 0 : cx);
    uint32_t uy = (uint32_t)(cy < 0 ? 0 : cy);

    return ux >= g_apply_x0 && ux < g_apply_x1 && uy >= g_apply_y0 &&
           uy < g_apply_y1;
}

int ui_do_apply(void)
{
    long r;

    if (g_sel < 0 || g_sel >= (long)SET_NMODES)
        return -1;
    r = modeset(g_modes[g_sel][0], g_modes[g_sel][1]);
    if (r == 0)
    {
        const char *m = tr(STR_APPLY_OK);
        unsigned long i = 0;

        while (m[i] != '\0' && i + 1 < sizeof(g_status))
        {
            g_status[i] = m[i];
            i++;
        }
        g_status[i] = '\0';
        return 0;
    }
    {
        const char *m;

        if (errno == ENOMEM)
            m = tr(STR_ERR_ENOMEM);
        else if (errno == ENODEV)
            m = tr(STR_ERR_ENODEV);
        else if (errno == EIO)
            m = tr(STR_ERR_EIO);
        else
            m = tr(STR_ERR_BADMODE);
        {
            unsigned long i = 0;

            while (m[i] != '\0' && i + 1 < sizeof(g_status))
            {
                g_status[i] = m[i];
                i++;
            }
            g_status[i] = '\0';
        }
        return 0;
    }
}

int full_redraw(void)
{
    cw_sidebar_t sb;
    uint32_t pad;
    uint32_t x0;
    uint32_t w;
    uint32_t modes_y0;
    uint32_t apply_y;
    int rc = 0;

    if (g_rows < 4)
        return -1;
    if (comp_begin_frame(g_cmdfd) != 0)
        return -1;
    if (send_fill(0, 0, g_ww, g_wh, SET_BG) != 0)
    {
        rc = -1;
        goto done;
    }
    layout_sidebar(&sb);
    cw_sidebar_paint(&sb);
    pad = g_cw;
    x0 = sb.pane_x + pad;
    if (x0 >= g_ww)
        goto done;
    w = g_ww > x0 + pad ? g_ww - x0 - pad : g_ww - x0;
    if (draw_title(x0, sb.pane_y) != 0)
    {
        rc = -1;
        goto done;
    }
    if (g_section == 0)
    {
        g_nrows = (int)SET_NMODES + 1;
        modes_y0 = sb.pane_y + 2 * g_ch;
        if (draw_modes(x0, modes_y0, w) != 0)
        {
            rc = -1;
            goto done;
        }
        apply_y = modes_y0 + (uint32_t)SET_NMODES * g_ch + g_ch / 2;
        if (draw_apply(x0, apply_y) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    else if (g_section == 1)
    {
        g_nrows = 2 + NET_NFIELDS + 1;
        if (draw_network(x0, sb.pane_y, w) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    else if (g_section == 2)
    {
        g_nrows = 6;
        if (draw_language(x0, sb.pane_y, w) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    else
    {
        g_nrows = 7;
        if (draw_timezone(x0, sb.pane_y, w) != 0)
        {
            rc = -1;
            goto done;
        }
    }
    if (draw_status((g_rows - 1) * g_ch) != 0)
    {
        rc = -1;
        goto done;
    }
done:
    if (rc == 0 && comp_end_frame(g_cmdfd) != 0)
        rc = -1;
    return rc;
}
