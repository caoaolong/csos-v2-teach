#ifndef CSOS_LANG_H
#define CSOS_LANG_H

#ifdef __cplusplus
extern "C" {
#endif

/* 系统语言：与 /etc/system.cfg 的 language=en|zh 对应 */
#define CSOS_LANG_EN 0
#define CSOS_LANG_ZH 1

/* 读取 /etc/system.cfg 的 language 配置；缺失或非法时返回 CSOS_LANG_EN */
int csos_lang_load(void);

#ifdef __cplusplus
}
#endif

#endif
