#include "core/session.h"

#include <string.h>

void cv_pair_reset(cv_pair_t *p)
{
    if (p == NULL) {
        return;
    }
    if (p->to_visitor != NULL) {
        cv_buf_free(p->to_visitor);
    }
    if (p->to_data != NULL) {
        cv_buf_free(p->to_data);
    }
    memset(p, 0, sizeof(*p));
    p->state = CV_PAIR_EMPTY;
    p->visitor_fd = CV_SOCK_INVALID;
    p->data_fd = CV_SOCK_INVALID;
}

void cv_session_init(cv_session_t *s)
{
    size_t i;

    if (s == NULL) {
        return;
    }
    memset(s, 0, sizeof(*s));
    s->state = CV_SESSION_WAIT_AUTH;
    s->control_fd = CV_SOCK_INVALID;
    s->public_listener = CV_SOCK_INVALID;
    s->data_listener = CV_SOCK_INVALID;
    cv_linebuf_reset(&s->control_lb);
    s->next_req_id = 1;
    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        cv_pair_reset(&s->pairs[i]);
    }
}

cv_pair_t *cv_session_alloc_pair(cv_session_t *s)
{
    size_t i;

    if (s == NULL) {
        return NULL;
    }
    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        if (s->pairs[i].state == CV_PAIR_EMPTY ||
            s->pairs[i].state == CV_PAIR_CLOSED) {
            cv_pair_reset(&s->pairs[i]);
            s->pairs[i].state = CV_PAIR_PENDING;
            return &s->pairs[i];
        }
    }
    return NULL;
}

static int pair_uses_id(const cv_session_t *s, uint32_t id)
{
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        if (s->pairs[i].state != CV_PAIR_EMPTY &&
            s->pairs[i].state != CV_PAIR_CLOSED &&
            s->pairs[i].req_id == id) {
            return 1;
        }
    }
    return 0;
}

uint32_t cv_session_next_req_id(cv_session_t *s)
{
    uint32_t id;
    uint32_t tries;

    if (s == NULL) {
        return 0;
    }
    id = s->next_req_id;
    if (id == 0) {
        id = 1;
    }
    for (tries = 0; tries < CV_REQ_ID_MAX; ++tries) {
        if (!pair_uses_id(s, id)) {
            s->next_req_id = id == CV_REQ_ID_MAX ? 1 : id + 1;
            return id;
        }
        id = id == CV_REQ_ID_MAX ? 1 : id + 1;
    }
    return 0;
}
