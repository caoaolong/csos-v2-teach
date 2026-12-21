#ifndef CSOS_SYSTEM_DEFS_H
#define CSOS_SYSTEM_DEFS_H

#ifdef __cplusplus
extern "C" {
#endif

/* 系统约定：编译期常量，不再通过配置文件读取。
 * 以后新增的固定路径、默认资源、系统级常量统一放这里。 */

/* 中英文默认矢量字体 */
#define CSOS_FONT_MAIN_PATH "/fonts/mono.ttf"
#define CSOS_FONT_CJK_PATH  "/fonts/cjk.ttf"

/* 桌面应用图标资源与映射文件 */
#define CSOS_APP_ICONS_PATH "/etc/icons.cfg"

/* Desktop config (background image path and display mode) */
#define CSOS_DESKTOP_CFG_PATH "/etc/desktop.cfg"

/* 系统设置（当前语言等） */
#define CSOS_SYSTEM_CFG_PATH "/etc/system.cfg"

/* 桌面用户文件目录（新建文件夹/文本文档的持久化位置） */
#define CSOS_DESKTOP_DIR "/Desktop"

#ifdef __cplusplus
}
#endif

#endif
