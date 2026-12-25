#ifndef CSOS_COMPOSITOR_DESK_ICON_H
#define CSOS_COMPOSITOR_DESK_ICON_H

#include <stdint.h>

/* 桌面内置应用图标对象。
 *
 * 采用 C 语言面向对象风格：cs_desk_icon_t 保存对象数据，ops 提供虚函数表；
 * 外部只通过 desk_icon_* 方法访问，不在调用点按图标编号写分支。 */

typedef struct cs_desk_icon cs_desk_icon_t;

typedef struct cs_desk_icon_ops
{
    /* 应用名：用于按应用名查找图标资源（app_icons_lookup） */
    const char *(*app)(const cs_desk_icon_t *self);
    /* 标签文本编号：对应 i18n.h 的 STR_APP_* */
    uint16_t (*label_id)(const cs_desk_icon_t *self);
    /* 打开/启动该图标对应的应用 */
    void (*open)(const cs_desk_icon_t *self);
} cs_desk_icon_ops_t;

struct cs_desk_icon
{
    int index;                  /* 桌面内置图标序号 */
    const char *app;            /* 应用名 */
    uint16_t label_id;          /* 标签 i18n 编号 */
    const cs_desk_icon_ops_t *ops;
};

/* 内置桌面应用图标序号 */
#define DESK_ICON_EXPLORER 0
#define DESK_ICON_TERMINAL 1
#define DESK_ICON_NOTEPAD 2
#define DESK_ICON_COUNT 3

/* 对象表查询 */
int desk_icon_count(void);
const cs_desk_icon_t *desk_icon_get(int index);
const cs_desk_icon_t *desk_icon_find(const char *app);

/* 对象方法：内部通过 self->ops 分派 */
const char *desk_icon_app(const cs_desk_icon_t *self);
uint16_t desk_icon_label_id(const cs_desk_icon_t *self);
void desk_icon_open(const cs_desk_icon_t *self);
void desk_icon_open_at(int index);

#endif
