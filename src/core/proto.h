#ifndef CULVERT_PROTO_H
#define CULVERT_PROTO_H

#include <stddef.h>
#include <stdint.h>

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#define CV_PROTO_LINE_MAX 512
#define CV_CLIENT_ID_MAX  64
#define CV_PASSWORD_MAX   128
#define CV_TOKEN_HEX      32
#define CV_REQ_ID_MAX     0xFFFFFFFFu
#define CV_MAX_PAIRS      8

typedef struct {
    char   buf[CV_PROTO_LINE_MAX + 1];
    size_t len;
} cv_linebuf_t;

typedef enum {
    CV_LINE_INCOMPLETE = 0,
    CV_LINE_COMPLETE   = 1,
    CV_LINE_TOO_LONG   = -1
} cv_line_result_t;

typedef enum {
    CV_MSG_UNKNOWN = 0,
    CV_MSG_AUTH,
    CV_MSG_AUTH_OK,
    CV_MSG_AUTH_ERR,
    CV_MSG_REQ,
    CV_MSG_PULL,
    CV_MSG_PAIRED,
    CV_MSG_REJ,
    CV_MSG_BEAT,
    CV_MSG_BEAT_ACK,
    CV_MSG_ERR,
    CV_MSG_BYE
} cv_msg_type_t;

typedef struct {
    cv_msg_type_t type;
    char          command[8];
    char          arg[4][CV_PASSWORD_MAX + 1];
    int           argc;
} cv_msg_t;

void cv_linebuf_reset(cv_linebuf_t *lb);

cv_line_result_t cv_linebuf_feed(cv_linebuf_t *lb, const void *data, size_t n,
                                 size_t *consumed,
                                 char **line, size_t *line_len);

cv_status_t cv_proto_parse(char *line, cv_msg_t *out);

cv_status_t cv_proto_token_make(char out[CV_TOKEN_HEX + 1]);
int         cv_proto_token_equal(const char *a, const char *b);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_PROTO_H */
