#ifndef CSOS_COMP_I18N_H
#define CSOS_COMP_I18N_H

#include <stdint.h>

enum
{
    STR_NONE = 0,
    STR_MENU_VIEW,
    STR_MENU_SORT_BY,
    STR_MENU_REFRESH,
    STR_MENU_NEW,
    STR_MENU_DISPLAY_SETTINGS,
    STR_MENU_PERSONALIZE,
    STR_VIEW_LARGE_ICONS,
    STR_VIEW_MEDIUM_ICONS,
    STR_VIEW_SMALL_ICONS,
    STR_VIEW_AUTO_ARRANGE,
    STR_VIEW_ALIGN_GRID,
    STR_VIEW_SHOW_ICONS,
    STR_SORT_NAME,
    STR_SORT_SIZE,
    STR_SORT_TYPE,
    STR_SORT_DATE,
    STR_NEW_FOLDER,
    STR_NEW_SHORTCUT,
    STR_NEW_DOCUMENT,
    STR_MENU_OPEN,
    STR_MENU_PROPERTIES,
    STR_APP_EXPLORER,
    STR_APP_TERMINAL,
    STR_APP_NOTEPAD,
    STR_APP_SETTINGS,
    STR_MENU_RENAME,
    STR_MENU_DELETE,
    STR_DEFAULT_FOLDER,
    STR_DEFAULT_TEXTFILE,
    STR_COUNT
};

extern int g_lang;

void comp_i18n_init(void);
const char *comp_tr(int id);
const char *comp_window_title(const char *title);
void comp_set_language(int lang);

#endif
