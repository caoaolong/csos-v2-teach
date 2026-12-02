#include "fm.h"
#include <stdio.h>

/* 导航模型：root=分区表 / dir=getdents 列表；选中 + 滚动 + 路径栈（字符串拼接） */

int g_is_root = 1;
csos_part_t g_parts[FM_MAX_PARTS];
long g_nparts = 0;
csos_dirent_t g_ents[FM_MAX_ENTS];
long g_nents = 0;
char g_path[FM_PATH_MAX];
long g_sel = -1;
long g_top = 0;
char g_status[FM_PATH_MAX];

/* 可见数据行数：工具栏 1 行 + 状态 1 行 + 列头 1 行都不算 */
long fm_visible_rows(void)
{
    if (g_rows < 5)
        return 1;
    return (long)(g_rows - 3);
}

long fm_row_count(void)
{
    return g_is_root ? g_nparts : g_nents;
}

/* 读分区表进 root 视图；失败留空 + 状态 */
void fm_to_root(void)
{
    long n;

    g_is_root = 1;
    g_path[0] = '\0';
    n = listparts(g_parts, FM_MAX_PARTS);
    if (n < 0)
    {
        g_nparts = 0;
        g_status[0] = 'n';
        g_status[1] = 'o';
        g_status[2] = ' ';
        g_status[3] = 'p';
        g_status[4] = 'a';
        g_status[5] = 'r';
        g_status[6] = 't';
        g_status[7] = 's';
        g_status[8] = '\0';
    }
    else
    {
        unsigned long i;

        g_nparts = n;
        for (i = 0; i < FM_PATH_MAX; i++)
            g_status[i] = '\0';
    }
    g_sel = g_nparts > 0 ? 0 : -1;
    g_top = 0;
}

/* 拼接子目录：path + '/' + name；越界返回 -1 */
static int path_join(const char *name)
{
    unsigned long pl = strlen(g_path);
    unsigned long nl = strlen(name);
    unsigned long i;

    if (pl + 1 + nl + 1 > FM_PATH_MAX)
        return -1;
    if (pl == 0 || g_path[pl - 1] != '/')
        g_path[pl++] = '/';
    for (i = 0; i <= nl; i++)
        g_path[pl + i] = name[i];
    return 0;
}

/* 列当前目录；失败返回 -1（调用方留状态，不重连）。
 * "." 与 ".." 不入列表：回退由面包屑/按钮负责，双击 ".." 会拼出
 * "/data/.." 这种畸形路径（教学 FS 不做归一化）。
 * raw 缓冲 ~10KB 必须放 bss：用户栈仅一页，放栈上必溢出
 * （实测 SP 掉出栈页即页错 panic）。 */
static csos_dirent_t raw_ents[FM_MAX_ENTS];

static int list_current(void)
{
    long n = getdents(g_path, raw_ents, FM_MAX_ENTS);
    long i;

    if (n < 0)
        return -1;
    g_nents = 0;
    for (i = 0; i < n && g_nents < FM_MAX_ENTS; i++)
    {
        if (raw_ents[i].name[0] == '.' &&
            (raw_ents[i].name[1] == '\0' ||
             (raw_ents[i].name[1] == '.' && raw_ents[i].name[2] == '\0')))
            continue;
        g_ents[g_nents] = raw_ents[i];
        g_nents++;
    }
    g_sel = g_nents > 0 ? 0 : -1;
    g_top = 0;
    fm_clamp_view();
    return 0;
}

/* 打开选中行；返回 0 正常（视图已切换或状态已更新） */
int fm_open_sel(void)
{
    if (g_sel < 0)
        return 0;
    if (g_is_root)
    {
        csos_part_t *p;

        if (g_sel >= g_nparts)
            return 0;
        p = &g_parts[g_sel];
        if (p->mountpoint[0] == '\0')
        {
            const char *m = "not mounted";
            unsigned long i;

            for (i = 0; i + 1 < FM_PATH_MAX && m[i] != '\0'; i++)
                g_status[i] = m[i];
            g_status[i] = '\0';
            return 0;
        }
        {
            unsigned long i;

            for (i = 0; i + 1 < FM_PATH_MAX && p->mountpoint[i] != '\0'; i++)
                g_path[i] = p->mountpoint[i];
            g_path[i] = '\0';
        }
        g_is_root = 0;
        if (list_current() != 0)
        {
            const char *m = "cannot list dir";
            unsigned long i;

            for (i = 0; i + 1 < FM_PATH_MAX && m[i] != '\0'; i++)
                g_status[i] = m[i];
            g_status[i] = '\0';
            g_nents = 0;
            g_sel = -1;
        }
        printf("fm: entered '%s' (%ld items)\n", g_path, g_nents);
        return 0;
    }
    {
        csos_dirent_t *e;

        if (g_sel >= g_nents)
            return 0;
        e = &g_ents[g_sel];
        if (!e->is_dir)
        {
            const char *m = "not a dir";
            unsigned long i;

            for (i = 0; i + 1 < FM_PATH_MAX && m[i] != '\0'; i++)
                g_status[i] = m[i];
            g_status[i] = '\0';
            return 0;
        }
        if (path_join(e->name) != 0)
            return 0;
        if (list_current() != 0)
        {
            const char *m = "cannot list dir";
            unsigned long i;

            for (i = 0; i + 1 < FM_PATH_MAX && m[i] != '\0'; i++)
                g_status[i] = m[i];
            g_status[i] = '\0';
            g_nents = 0;
            g_sel = -1;
        }
        printf("fm: entered '%s' (%ld items)\n", g_path, g_nents);
        return 0;
    }
}

/* 回退：目录内退一级；已在挂载根则回此电脑 */
void fm_back(void)
{
    unsigned long l;

    if (g_is_root)
        return;
    l = strlen(g_path);
    if (l <= 1)
    {
        fm_to_root();
        return;
    }
    /* 去掉末段：先掐尾斜杠再回溯到上一斜杠 */
    if (g_path[l - 1] == '/')
        g_path[--l] = '\0';
    while (l > 0 && g_path[l - 1] != '/')
        l--;
    if (l == 0)
    {
        fm_to_root();
        return;
    }
    if (l == 1)
        g_path[1] = '\0'; /* 退到 "/" 根 */
    else
        g_path[l - 1] = '\0';
    if (list_current() != 0)
    {
        fm_to_root();
        return;
    }
    printf("fm: back to '%s' (%ld items)\n", g_path, g_nents);
}

void fm_move_sel(long delta)
{
    long n = fm_row_count();

    if (n <= 0)
    {
        g_sel = -1;
        return;
    }
    if (g_sel < 0)
        g_sel = 0;
    g_sel += delta;
    if (g_sel < 0)
        g_sel = 0;
    if (g_sel >= n)
        g_sel = n - 1;
    fm_clamp_view();
}

/* 选中行保持可见：滚动跟随 */
void fm_clamp_view(void)
{
    long vis = fm_visible_rows();

    if (g_sel < 0)
    {
        g_top = 0;
        return;
    }
    if (g_sel < g_top)
        g_top = g_sel;
    if (g_sel >= g_top + vis)
        g_top = g_sel - vis + 1;
    if (g_top < 0)
        g_top = 0;
}

/* 第 k 个已挂载分区在 g_parts 的下标；-1=无 */
int fm_mount_at(int k)
{
    long i;
    int n = 0;

    for (i = 0; i < g_nparts; i++)
    {
        if (g_parts[i].mountpoint[0] == '\0')
            continue;
        if (n == k)
            return (int)i;
        n++;
    }
    return -1;
}

/* 侧栏：直接进第 k 个已挂载分区的挂载点 */
int fm_enter_mount(int k)
{
    int idx = fm_mount_at(k);
    unsigned long i;
    const char *mp;

    if (idx < 0)
        return -1;
    mp = g_parts[idx].mountpoint;
    for (i = 0; i + 1 < FM_PATH_MAX && mp[i] != '\0'; i++)
        g_path[i] = mp[i];
    g_path[i] = '\0';
    g_is_root = 0;
    if (list_current() != 0)
    {
        const char *m = "cannot list dir";
        unsigned long j;

        for (j = 0; j + 1 < FM_PATH_MAX && m[j] != '\0'; j++)
            g_status[j] = m[j];
        g_status[j] = '\0';
        g_nents = 0;
        g_sel = -1;
    }
    printf("fm: entered '%s' (%ld items)\n", g_path, g_nents);
    return 0;
}

/* 面包屑：路径截到 len 字符处重列（len 由 ui 在分量边界上记录） */
int fm_goto_prefix(unsigned long len)
{
    unsigned long l = strlen(g_path);
    unsigned long i;

    if (g_is_root || len == 0 || len > l)
        return -1;
    if (len < l)
    {
        for (i = len; i < l; i++)
            g_path[i] = '\0';
    }
    if (list_current() != 0)
    {
        fm_to_root();
        return -1;
    }
    printf("fm: goto '%s' (%ld items)\n", g_path, g_nents);
    return 0;
}
