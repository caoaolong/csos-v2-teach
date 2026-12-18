#ifndef CSOS_STDALIGN_H
#define CSOS_STDALIGN_H

#ifdef __cplusplus
extern "C" {
#endif

#define alignas _Alignas
#define alignof _Alignof
#define __alignas_is_defined 1
#define __alignof_is_defined 1

#ifdef __cplusplus
}
#endif

#endif
