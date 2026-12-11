#ifndef CULVERT_LOG_H
#define CULVERT_LOG_H

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum {
    CV_LOG_DEBUG = 0,
    CV_LOG_INFO,
    CV_LOG_NOTICE,
    CV_LOG_WARN,
    CV_LOG_ERROR,
    CV_LOG_FATAL
} cv_log_level_t;

typedef void (*cv_log_sink_fn)(void *user, cv_log_level_t level,
                               const char *module, const char *line);

typedef struct {
    cv_log_sink_fn fn;
    void          *user;
} cv_log_sink_t;

cv_status_t cv_log_init(const cv_log_sink_t *sink, cv_log_level_t level,
                        const char *file, int console);
void        cv_log_fini(void);
void        cv_log_set_level(cv_log_level_t level);
void        cv_log_write(cv_log_level_t level, const char *module,
                         const char *file, const char *func, int line,
                         const char *fmt, ...);

#define CV_LOG_DEBUG(mod, ...) \
    cv_log_write(CV_LOG_DEBUG, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)
#define CV_LOG_INFO(mod, ...) \
    cv_log_write(CV_LOG_INFO, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)
#define CV_LOG_NOTICE(mod, ...) \
    cv_log_write(CV_LOG_NOTICE, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)
#define CV_LOG_WARN(mod, ...) \
    cv_log_write(CV_LOG_WARN, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)
#define CV_LOG_ERROR(mod, ...) \
    cv_log_write(CV_LOG_ERROR, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)
#define CV_LOG_FATAL(mod, ...) \
    cv_log_write(CV_LOG_FATAL, mod, __FILE__, __func__, __LINE__, __VA_ARGS__)

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_LOG_H */
