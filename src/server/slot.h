#ifndef CULVERT_SLOT_H
#define CULVERT_SLOT_H

#include "core/proto.h"
#include "core/session.h"
#include "culvert/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

struct cv_server;

typedef struct cv_slot {
    struct cv_server *server;
    char         client_id[CV_CLIENT_ID_MAX + 1];
    uint16_t     public_port;
    cv_sock_t    public_listener;
    cv_thread_t *thread;
    cv_poller_t *poller;

    cv_mutex_t  *lock;
    cv_cond_t   *cond;
    int          stop;

    cv_sock_t    pending_control;
    int          pending_replace;
    int          active;
    cv_session_t session;

    struct cv_slot *next;
} cv_slot_t;

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_SLOT_H */
