#ifndef CULVERT_SESSION_H
#define CULVERT_SESSION_H

#include <stdint.h>

#include "common/buf.h"
#include "core/proto.h"
#include "culvert/platform.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CV_SESSION_WAIT_AUTH = 0,
    CV_SESSION_READY,
    CV_SESSION_CLOSING,
    CV_SESSION_CLOSED
} cv_session_state_t;

typedef enum {
    CV_PAIR_EMPTY = 0,
    CV_PAIR_PENDING,
    CV_PAIR_PAIRED,
    CV_PAIR_CLOSING,
    CV_PAIR_CLOSED
} cv_pair_state_t;

typedef struct {
    uint32_t         req_id;
    cv_pair_state_t  state;
    cv_sock_t        visitor_fd;
    cv_sock_t        data_fd;
    cv_buf_t        *to_visitor;
    cv_buf_t        *to_data;
    uint64_t         created_ms;
    int              visitor_eof;
    int              data_eof;
} cv_pair_t;

typedef struct {
    char                client_id[CV_CLIENT_ID_MAX + 1];
    cv_session_state_t  state;
    cv_sock_t           control_fd;
    cv_linebuf_t        control_lb;
    cv_sock_t           public_listener;
    cv_sock_t           data_listener;
    uint16_t            public_port;
    uint16_t            data_port;
    char                token[CV_TOKEN_HEX + 1];
    uint32_t            next_req_id;
    cv_pair_t           pairs[CV_MAX_PAIRS];
    uint64_t            last_rx_ms;
} cv_session_t;

void       cv_session_init(cv_session_t *s);
void       cv_pair_reset(cv_pair_t *p);
cv_pair_t *cv_session_alloc_pair(cv_session_t *s);
uint32_t   cv_session_next_req_id(cv_session_t *s);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_SESSION_H */
