#ifndef CSOS_INIT_SERVICE_H
#define CSOS_INIT_SERVICE_H

#include <sys/types.h>
#include <stdint.h>
#include <service_ipc.h>

#define SVC_MAX 32
#define SVC_ENV_MAX 8
#define SVC_NAME_MAX 64
#define SVC_DESC_MAX 128
#define SVC_EXEC_MAX 256
#define SVC_PATH_MAX 160
#define SVC_ENV_MAX_LEN 128
#define SVC_DEP_MAX 8
#define SVC_USER_MAX 32
#define SVC_GROUP_MAX 32
#define SVC_SERVICE_DIR "/etc/services"

#define SVC_RESTART_WINDOW_MS 60000ULL
#define SVC_RESTART_MAX_BURST 5
#define SVC_STOP_TIMEOUT_MS 5000ULL

enum
{
    SVC_TYPE_SIMPLE = 0,
    SVC_TYPE_ONESHOT
};

enum
{
    SVC_RESTART_NO = 0,
    SVC_RESTART_ON_FAILURE,
    SVC_RESTART_ALWAYS
};

typedef struct service_unit
{
    char name[SVC_NAME_MAX];
    char description[SVC_DESC_MAX];
    char exec_raw[SVC_EXEC_MAX];
    char cwd[SVC_PATH_MAX];
    char env[SVC_ENV_MAX][SVC_ENV_MAX_LEN];
    int nenv;
    int type;
    int restart;
    int restart_sec;
    int enabled;
    char user[SVC_USER_MAX];
    char group[SVC_GROUP_MAX];
    char after[SVC_DEP_MAX][SVC_NAME_MAX];
    int nafter;
    char requires[SVC_DEP_MAX][SVC_NAME_MAX];
    int nrequires;
    char wants[SVC_DEP_MAX][SVC_NAME_MAX];
    int nwants;
    char out_path[SVC_PATH_MAX]; /* empty = inherit console */
    char err_path[SVC_PATH_MAX];
    int state;
    pid_t pid;
    int last_status;
    uint64_t start_ms;
    uint64_t restart_at_ms;
    uint64_t stop_deadline_ms;
    uint64_t restart_window_ms;
    int restart_burst;
    int restart_count;
    int stop_requested;
    int restart_after_stop;
} service_unit_t;

void service_init(void);
int service_load_all(void);
int service_start_all(void);
int service_on_child_exit(pid_t pid, int wait_status);
int service_tick(void);
int service_ipc_init(void);
int service_poll(void);
int service_count(void);
service_unit_t *service_get(int index);

#endif
