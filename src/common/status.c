#include "culvert/status.h"

const char *cv_strerror(cv_status_t status)
{
    switch (status) {
    case CV_OK:              return "ok";
    case CV_ERR_INVALID:     return "invalid argument";
    case CV_ERR_NOMEM:       return "out of memory";
    case CV_ERR_IO:          return "i/o error";
    case CV_ERR_WOULDBLOCK:  return "would block";
    case CV_ERR_INTR:        return "interrupted";
    case CV_ERR_INPROGRESS:  return "in progress";
    case CV_ERR_CLOSED:      return "closed";
    case CV_ERR_TIMEOUT:     return "timeout";
    case CV_ERR_CONFIG:      return "configuration error";
    case CV_ERR_AUTH:        return "authentication failed";
    case CV_ERR_STATE:       return "invalid state";
    case CV_ERR_TOO_MANY:    return "too many";
    case CV_ERR_NOT_FOUND:   return "not found";
    case CV_ERR_UNSUPPORTED: return "unsupported";
    case CV_ERR_FULL:        return "buffer full";
    default:                 return "unknown error";
    }
}
