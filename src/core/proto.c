#include "core/proto.h"

#include <string.h>

#include "culvert/platform.h"

void cv_linebuf_reset(cv_linebuf_t *lb)
{
    if (lb != NULL) {
        lb->len = 0;
        lb->buf[0] = '\0';
    }
}

cv_line_result_t cv_linebuf_feed(cv_linebuf_t *lb, const void *data, size_t n,
                                 size_t *consumed,
                                 char **line, size_t *line_len)
{
    size_t i;

    if (consumed != NULL) {
        *consumed = 0;
    }
    if (line != NULL) {
        *line = NULL;
    }
    if (line_len != NULL) {
        *line_len = 0;
    }
    if (lb == NULL || consumed == NULL || line == NULL || line_len == NULL ||
        (data == NULL && n != 0)) {
        return CV_LINE_TOO_LONG;
    }

    for (i = 0; i < n; ++i) {
        char c = ((const char *)data)[i];

        if (lb->len >= CV_PROTO_LINE_MAX && c != '\n') {
            return CV_LINE_TOO_LONG;
        }
        lb->buf[lb->len++] = c;
        if (c == '\n') {
            size_t len = lb->len - 1;
            if (len > 0 && lb->buf[len - 1] == '\r') {
                --len;
            }
            lb->buf[len] = '\0';
            *consumed = i + 1;
            *line = lb->buf;
            *line_len = len;
            lb->len = 0;
            return CV_LINE_COMPLETE;
        }
    }

    *consumed = n;
    return CV_LINE_INCOMPLETE;
}

static cv_msg_type_t command_type(const char *cmd)
{
    if (strcmp(cmd, "AUTH") == 0)     return CV_MSG_AUTH;
    if (strcmp(cmd, "AUTH_OK") == 0)  return CV_MSG_AUTH_OK;
    if (strcmp(cmd, "AUTH_ERR") == 0) return CV_MSG_AUTH_ERR;
    if (strcmp(cmd, "REQ") == 0)      return CV_MSG_REQ;
    if (strcmp(cmd, "PULL") == 0)     return CV_MSG_PULL;
    if (strcmp(cmd, "PAIRED") == 0)   return CV_MSG_PAIRED;
    if (strcmp(cmd, "REJ") == 0)      return CV_MSG_REJ;
    if (strcmp(cmd, "BEAT") == 0)     return CV_MSG_BEAT;
    if (strcmp(cmd, "BEAT_ACK") == 0) return CV_MSG_BEAT_ACK;
    if (strcmp(cmd, "ERR") == 0)      return CV_MSG_ERR;
    if (strcmp(cmd, "BYE") == 0)      return CV_MSG_BYE;
    return CV_MSG_UNKNOWN;
}

static int expected_args(cv_msg_type_t type)
{
    switch (type) {
    case CV_MSG_AUTH:     return 2;
    case CV_MSG_AUTH_OK:  return 3;
    case CV_MSG_AUTH_ERR: return 1;
    case CV_MSG_REQ:      return 1;
    case CV_MSG_PULL:     return 2;
    case CV_MSG_PAIRED:   return 1;
    case CV_MSG_REJ:      return 2;
    case CV_MSG_BEAT:     return 2;
    case CV_MSG_BEAT_ACK: return 1;
    case CV_MSG_ERR:      return 1;
    case CV_MSG_BYE:      return 1;
    default:              return -1;
    }
}

cv_status_t cv_proto_parse(char *line, cv_msg_t *out)
{
    char *tok;
    int   argc = 0;

    if (line == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    memset(out, 0, sizeof(*out));
    tok = strtok(line, " ");
    if (tok == NULL) {
        return CV_ERR_INVALID;
    }
    out->type = command_type(tok);
    if (out->type == CV_MSG_UNKNOWN) {
        return CV_ERR_INVALID;
    }
    strncpy(out->command, tok, sizeof(out->command) - 1);
    while ((tok = strtok(NULL, " ")) != NULL) {
        if (argc >= 4) {
            return CV_ERR_INVALID;
        }
        strncpy(out->arg[argc], tok, CV_PASSWORD_MAX);
        out->arg[argc][CV_PASSWORD_MAX] = '\0';
        ++argc;
    }
    out->argc = argc;
    if (out->type == CV_MSG_ERR) {
        if (argc < 1 || argc > 2) {
            return CV_ERR_INVALID;
        }
    } else if (expected_args(out->type) != argc) {
        return CV_ERR_INVALID;
    }
    return CV_OK;
}

cv_status_t cv_proto_token_make(char out[CV_TOKEN_HEX + 1])
{
    static const char hex[] = "0123456789abcdef";
    unsigned char bytes[CV_TOKEN_HEX / 2];
    size_t i;

    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    if (cv_random_bytes(bytes, sizeof(bytes)) != CV_OK) {
        return CV_ERR_IO;
    }
    for (i = 0; i < sizeof(bytes); ++i) {
        out[i * 2] = hex[bytes[i] >> 4];
        out[i * 2 + 1] = hex[bytes[i] & 0x0f];
    }
    out[CV_TOKEN_HEX] = '\0';
    return CV_OK;
}

int cv_proto_token_equal(const char *a, const char *b)
{
    unsigned diff = 0;
    size_t i;

    if (a == NULL || b == NULL) {
        return 0;
    }
    if (strlen(a) != CV_TOKEN_HEX || strlen(b) != CV_TOKEN_HEX) {
        return 0;
    }
    for (i = 0; i < CV_TOKEN_HEX; ++i) {
        diff |= (unsigned)(a[i] ^ b[i]);
    }
    return diff == 0;
}
