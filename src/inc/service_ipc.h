#ifndef CSOS_SERVICE_IPC_H
#define CSOS_SERVICE_IPC_H

#ifdef __cplusplus
extern "C" {
#endif

#include <stdint.h>

#define SVC_SOCK "/run/service"
#define SVC_IPC_MAGIC 0x53564331u
#define SVC_IPC_VERSION 1u
#define SVC_IPC_NAME_MAX 64
#define SVC_IPC_MSG_MAX 2048

enum
{
    SVC_OP_LIST = 1,
    SVC_OP_STATUS,
    SVC_OP_START,
    SVC_OP_STOP,
    SVC_OP_RESTART,
    SVC_OP_RELOAD,
    SVC_OP_ENABLE,
    SVC_OP_DISABLE
};

enum
{
    SVC_STATE_STOPPED = 0,
    SVC_STATE_RUNNING,
    SVC_STATE_FAILED,
    SVC_STATE_RESTARTING,
    SVC_STATE_STOPPING
};

typedef struct service_req
{
    uint32_t magic;
    uint32_t version;
    uint32_t op;
    char name[SVC_IPC_NAME_MAX];
} service_req_t;

typedef struct service_resp
{
    uint32_t magic;
    uint32_t version;
    int32_t status;
    int32_t state;
    int32_t pid;
    int32_t exit_status;
    uint32_t restart_count;
    char msg[SVC_IPC_MSG_MAX];
} service_resp_t;

#ifdef __cplusplus
}
#endif

#endif
