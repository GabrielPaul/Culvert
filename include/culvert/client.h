#ifndef CULVERT_CLIENT_H
#define CULVERT_CLIENT_H

#include <stdint.h>

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cv_client cv_client_t;

typedef enum {
    CV_CLIENT_STOPPED = 0,
    CV_CLIENT_CONNECTING,
    CV_CLIENT_AUTHENTICATING,
    CV_CLIENT_READY,
    CV_CLIENT_BACKOFF,
    CV_CLIENT_FATAL
} cv_client_state_t;

typedef struct {
    const char *host;
    uint16_t    port;
} cv_entry_info_t;

typedef void (*cv_client_ready_fn)(void *user, const cv_entry_info_t *entry);
typedef void (*cv_client_error_fn)(void *user, cv_status_t status,
                                   const char *message);
typedef void (*cv_client_stopped_fn)(void *user);

typedef struct {
    const char *server_addr;
    uint16_t    server_port;
    const char *client_id;
    const char *password;
    const char *local_host;
    uint16_t    local_port;
    uint32_t    reconnect_min_ms;
    uint32_t    reconnect_max_ms;

    cv_client_ready_fn   on_ready;
    cv_client_error_fn   on_error;
    cv_client_stopped_fn on_stopped;
    void                *user;
} cv_client_config_t;

cv_status_t       cv_client_start(const cv_client_config_t *cfg,
                                  cv_client_t **out);
cv_status_t       cv_client_wait(cv_client_t *c, int timeout_ms);
cv_client_state_t cv_client_state(const cv_client_t *c);
void              cv_client_request_stop(cv_client_t *c);
cv_status_t       cv_client_destroy(cv_client_t *c);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_CLIENT_H */
