#include "desk_icon.h"
#include "comp.h"
#include "i18n.h"
#include <stdio.h>
#include <string.h>

static const char *desk_icon_impl_app(const cs_desk_icon_t *self)
{
    return self != NULL ? self->app : NULL;
}

static uint16_t desk_icon_impl_label_id(const cs_desk_icon_t *self)
{
    return self != NULL ? self->label_id : 0;
}

/* 统一处理启动闸门与日志，具体应用由调用方传入 */
static void desk_icon_impl_launch(const cs_desk_icon_t *self, int slot,
                                  const char *path, const char *name)
{
    if (self == NULL || path == NULL || name == NULL)
        return;
    if (g_compositor.ipc.spawn_busy(&g_compositor.ipc, slot,
                                    g_compositor.desktop.now_ms))
    {
        log_failure("COMP", "desktop icon %d still launching, click ignored\n",
                    self->index);
        return;
    }
    log_success("COMP", "desktop open %s\n",
                desk_icon_app(self) != NULL ? desk_icon_app(self) : "?");
    g_compositor.ipc.spawn_prog(&g_compositor.ipc, path, name, slot);
}

static void desk_icon_open_explorer(const cs_desk_icon_t *self)
{
    desk_icon_impl_launch(self, SPAWN_SLOT_EXPLORER, "/bin/explorer",
                          "explorer");
}

static void desk_icon_open_terminal(const cs_desk_icon_t *self)
{
    desk_icon_impl_launch(self, SPAWN_SLOT_TERMINAL, "/bin/terminal",
                          "terminal");
}

static void desk_icon_open_notepad(const cs_desk_icon_t *self)
{
    desk_icon_impl_launch(self, SPAWN_SLOT_NOTEPAD, "/bin/notepad",
                          "notepad");
}

static const cs_desk_icon_ops_t g_explorer_ops = {
    .app = desk_icon_impl_app,
    .label_id = desk_icon_impl_label_id,
    .open = desk_icon_open_explorer,
};

static const cs_desk_icon_ops_t g_terminal_ops = {
    .app = desk_icon_impl_app,
    .label_id = desk_icon_impl_label_id,
    .open = desk_icon_open_terminal,
};

static const cs_desk_icon_ops_t g_notepad_ops = {
    .app = desk_icon_impl_app,
    .label_id = desk_icon_impl_label_id,
    .open = desk_icon_open_notepad,
};

static const cs_desk_icon_t g_desk_icons[DESK_ICON_COUNT] = {
    {.index = DESK_ICON_EXPLORER,
     .app = "explorer",
     .label_id = STR_APP_EXPLORER,
     .ops = &g_explorer_ops},
    {.index = DESK_ICON_TERMINAL,
     .app = "terminal",
     .label_id = STR_APP_TERMINAL,
     .ops = &g_terminal_ops},
    {.index = DESK_ICON_NOTEPAD,
     .app = "notepad",
     .label_id = STR_APP_NOTEPAD,
     .ops = &g_notepad_ops},
};

int desk_icon_count(void)
{
    return DESK_ICON_COUNT;
}

const cs_desk_icon_t *desk_icon_get(int index)
{
    if (index < 0 || index >= DESK_ICON_COUNT)
        return NULL;
    return &g_desk_icons[index];
}

const cs_desk_icon_t *desk_icon_find(const char *app)
{
    int i;

    if (app == NULL)
        return NULL;
    for (i = 0; i < DESK_ICON_COUNT; i++)
    {
        const char *name = desk_icon_app(&g_desk_icons[i]);

        if (name != NULL && strcmp(name, app) == 0)
            return &g_desk_icons[i];
    }
    return NULL;
}

const char *desk_icon_app(const cs_desk_icon_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->app == NULL)
        return NULL;
    return self->ops->app(self);
}

uint16_t desk_icon_label_id(const cs_desk_icon_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->label_id == NULL)
        return 0;
    return self->ops->label_id(self);
}

void desk_icon_open(const cs_desk_icon_t *self)
{
    if (self == NULL || self->ops == NULL || self->ops->open == NULL)
        return;
    self->ops->open(self);
}

void desk_icon_open_at(int index)
{
    desk_icon_open(desk_icon_get(index));
}
