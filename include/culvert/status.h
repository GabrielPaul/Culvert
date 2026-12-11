#ifndef CULVERT_STATUS_H
#define CULVERT_STATUS_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CV_OK              = 0,
    CV_ERR_INVALID     = -1,
    CV_ERR_NOMEM       = -2,
    CV_ERR_IO          = -3,
    CV_ERR_WOULDBLOCK  = -4,
    CV_ERR_INTR        = -5,
    CV_ERR_INPROGRESS  = -6,
    CV_ERR_CLOSED      = -7,
    CV_ERR_TIMEOUT     = -8,
    CV_ERR_CONFIG      = -9,
    CV_ERR_AUTH        = -10,
    CV_ERR_STATE       = -11,
    CV_ERR_TOO_MANY    = -12,
    CV_ERR_NOT_FOUND   = -13,
    CV_ERR_UNSUPPORTED = -14,
    CV_ERR_FULL        = -15
} cv_status_t;

const char *cv_strerror(cv_status_t status);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_STATUS_H */
