#ifndef CULVERT_CLIENT_INTERNAL_H
#define CULVERT_CLIENT_INTERNAL_H

#include <stdint.h>

#include "core/session.h"
#include "culvert/client.h"
#include "culvert/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cv_client {
    cv_thread_t *thread;
    cv_mutex_t  *lock;
    cv_cond_t   *cond;

    cv_client_state_t state;
    int               stop_requested;
    cv_status_t       fatal_status;

    char     server_addr[64];
    uint16_t server_port;
    char     client_id[CV_CLIENT_ID_MAX + 1];
    char     password[CV_PASSWORD_MAX + 1];
    char     local_host[64];
    uint16_t local_port;

    uint32_t reconnect_min_ms;
    uint32_t reconnect_max_ms;

    cv_client_ready_fn   on_ready;
    cv_client_error_fn   on_error;
    cv_client_stopped_fn on_stopped;
    void                *user;

    cv_entry_info_t entry;
    char            entry_host[64];
    uint16_t        public_port;
    uint16_t        data_port;
    char            token[CV_TOKEN_HEX + 1];

    cv_sock_t    control_fd;
    cv_linebuf_t control_lb;
    cv_pair_t    pairs[CV_MAX_PAIRS];

    uint64_t last_beat_ms;
    uint64_t last_ack_ms;
    uint64_t next_retry_ms;
    uint32_t backoff_ms;
    int      auth_failures;
};

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_CLIENT_INTERNAL_H */
