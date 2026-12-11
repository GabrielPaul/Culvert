#ifndef CULVERT_BUF_H
#define CULVERT_BUF_H

#include <stddef.h>

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef struct cv_buf cv_buf_t;

cv_buf_t  *cv_buf_new(size_t cap);
void       cv_buf_free(cv_buf_t *b);
size_t     cv_buf_len(const cv_buf_t *b);
size_t     cv_buf_space(const cv_buf_t *b);
cv_status_t cv_buf_append(cv_buf_t *b, const void *data, size_t len);
size_t     cv_buf_peek(const cv_buf_t *b, void *out, size_t cap);
size_t     cv_buf_consume(cv_buf_t *b, size_t len);
void       cv_buf_clear(cv_buf_t *b);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_BUF_H */
