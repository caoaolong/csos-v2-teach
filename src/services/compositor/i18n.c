#include "comp.h"
#include "i18n.h"
#include "menu.h"
#include <stdio.h>
#include <string.h>
#include <lang.h>

int g_lang;

/* 每项：{English, 简体中文}，索引与 i18n.h 的 STR_* 一一对应 */
static const char *const g_i18n[][2] = {
    {"", ""},
    {"View", "查看"},
    {"Sort by", "排序方式"},
    {"Refresh", "刷新"},
    {"New", "新建"},
    {"Display settings", "显示设置"},
    {"Personalize", "个性化"},
    {"Large icons", "大图标"},
    {"Medium icons", "中等图标"},
    {"Small icons", "小图标"},
    {"Auto arrange icons", "自动排列图标"},
    {"Align icons to grid", "将图标与网格对齐"},
    {"Show desktop icons", "显示桌面图标"},
    {"Name", "名称"},
    {"Size", "大小"},
    {"Item type", "项目类型"},
    {"Date modified", "修改日期"},
    {"Folder", "文件夹"},
    {"Shortcut", "快捷方式"},
    {"Text Document", "文本文档"},
    {"Open", "打开"},
    {"Properties", "属性"},
    {"Explorer", "资源管理器"},
    {"Terminal", "终端"},
    {"Notepad", "记事本"},
    {"Settings", "设置"},
    {"Rename", "重命名"},
    {"Delete", "删除"},
    {"New folder", "新建文件夹"},
    {"New Text Document.txt", "新建文本文档.txt"},
    {"Taskbar settings", "任务栏设置"},
    {"Show the desktop", "显示桌面"},
    {"Search apps", "搜索应用"},
    {"No matching results", "没有匹配的结果"},
    {"Shut down", "关机"},
    {"Restart", "重启"},
    {"No match", "无匹配"},
    {"Lock", "锁屏"},
    {"Sign out", "注销"},
    {"Welcome", "欢迎登录"},
    {"Users", "用户"},
    {"Password", "密码"},
    {"Sign in", "登录"},
    {"Locked", "已锁定"},
    {"Please enter the password", "请输入密码"},
    {"Incorrect password", "密码错误"},
    {"Choose a user to sign in", "选择用户登录"},
};

void comp_i18n_init()
{
    int lang = csos_lang_load();

    g_lang = (lang == CSOS_LANG_ZH) ? 1 : 0;
}

const char *comp_tr(int id)
{
    if (id < 0 || id >= STR_COUNT)
        return "";
    return g_i18n[id][g_lang ? 1 : 0];
}

const char *comp_window_title(const char *title)
{
    if (title == NULL)
        return "";
    if (strcmp(title, "explorer") == 0)
        return comp_tr(STR_APP_EXPLORER);
    if (strcmp(title, "terminal") == 0)
        return comp_tr(STR_APP_TERMINAL);
    if (strcmp(title, "notepad") == 0)
        return comp_tr(STR_APP_NOTEPAD);
    if (strcmp(title, "settings") == 0)
        return comp_tr(STR_APP_SETTINGS);
    return title;
}

void comp_set_language(int lang)
{
    if (lang < 0)
        lang = 0;
    if (lang > 1)
        lang = 1;
    if (lang == g_lang)
        return;
    g_lang = lang;
    menu_close();
    g_compositor.login.layer_valid = 0;
    g_compositor.renderer.repaint_all_composite(&g_compositor.renderer);
    g_compositor.ipc.broadcast_locale(&g_compositor.ipc, (uint8_t)g_lang);
    log_success("COMP", "language switched to %s\n",
                g_lang ? "zh" : "en");
}
