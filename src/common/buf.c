#include "common/buf.h"

#include <stdlib.h>
#include <string.h>

struct cv_buf {
    size_t cap;
    size_t len;
    size_t off;
    char  *data;
};

cv_buf_t *cv_buf_new(size_t cap)
{
    cv_buf_t *b;

    if (cap == 0) {
        return NULL;
    }
    b = (cv_buf_t *)calloc(1, sizeof(*b));
    if (b == NULL) {
        return NULL;
    }
    b->data = (char *)malloc(cap);
    if (b->data == NULL) {
        free(b);
        return NULL;
    }
    b->cap = cap;
    return b;
}

void cv_buf_free(cv_buf_t *b)
{
    if (b == NULL) {
        return;
    }
    free(b->data);
    free(b);
}

size_t cv_buf_len(const cv_buf_t *b)
{
    return b != NULL ? b->len : 0;
}

size_t cv_buf_space(const cv_buf_t *b)
{
    return b != NULL ? b->cap - b->len : 0;
}

cv_status_t cv_buf_append(cv_buf_t *b, const void *data, size_t len)
{
    const char *src = (const char *)data;
    size_t i;

    if (b == NULL || (data == NULL && len != 0)) {
        return CV_ERR_INVALID;
    }
    if (len > cv_buf_space(b)) {
        return CV_ERR_FULL;
    }
    for (i = 0; i < len; ++i) {
        b->data[(b->off + b->len + i) % b->cap] = src[i];
    }
    b->len += len;
    return CV_OK;
}

size_t cv_buf_peek(const cv_buf_t *b, void *out, size_t cap)
{
    char  *dst = (char *)out;
    size_t n;
    size_t i;

    if (b == NULL || out == NULL) {
        return 0;
    }
    n = b->len < cap ? b->len : cap;
    for (i = 0; i < n; ++i) {
        dst[i] = b->data[(b->off + i) % b->cap];
    }
    return n;
}

size_t cv_buf_consume(cv_buf_t *b, size_t len)
{
    size_t n;

    if (b == NULL) {
        return 0;
    }
    n = len < b->len ? len : b->len;
    b->off = (b->off + n) % b->cap;
    b->len -= n;
    return n;
}

void cv_buf_clear(cv_buf_t *b)
{
    if (b == NULL) {
        return;
    }
    b->len = 0;
    b->off = 0;
}
