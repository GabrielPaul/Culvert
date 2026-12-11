#include "culvert/log.h"
#include "culvert/platform.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

static cv_log_level_t g_level = CV_LOG_INFO;
static cv_log_sink_t  g_sink;
static int            g_has_sink;
static FILE          *g_file;
static int            g_console;
static cv_mutex_t    *g_lock;

static const char *level_name(cv_log_level_t level)
{
    switch (level) {
    case CV_LOG_DEBUG:  return "DEBUG";
    case CV_LOG_INFO:   return "INFO";
    case CV_LOG_NOTICE: return "NOTICE";
    case CV_LOG_WARN:   return "WARN";
    case CV_LOG_ERROR:  return "ERROR";
    case CV_LOG_FATAL:  return "FATAL";
    default:            return "UNKNOWN";
    }
}

cv_status_t cv_log_init(const cv_log_sink_t *sink, cv_log_level_t level,
                        const char *file, int console)
{
    if (g_lock == NULL && cv_mutex_init(&g_lock) != CV_OK) {
        return CV_ERR_NOMEM;
    }
    if (sink != NULL) {
        if (file != NULL || console != 0) {
            return CV_ERR_INVALID;
        }
        g_sink = *sink;
        g_has_sink = 1;
        g_level = level;
        return CV_OK;
    }
    if (file == NULL && console == 0) {
        return CV_ERR_INVALID;
    }
    if (file != NULL) {
        g_file = fopen(file, "a");
        if (g_file == NULL) {
            g_console = 1;
            g_level = level;
            return CV_ERR_IO;
        }
    }
    g_console = console;
    g_level = level;
    return CV_OK;
}

void cv_log_fini(void)
{
    if (g_file != NULL) {
        fclose(g_file);
        g_file = NULL;
    }
    g_console = 0;
    g_has_sink = 0;
    if (g_lock != NULL) {
        cv_mutex_destroy(g_lock);
        g_lock = NULL;
    }
}

void cv_log_set_level(cv_log_level_t level)
{
    if (g_lock != NULL) {
        cv_mutex_lock(g_lock);
    }
    g_level = level;
    if (g_lock != NULL) {
        cv_mutex_unlock(g_lock);
    }
}

void cv_log_write(cv_log_level_t level, const char *module,
                  const char *file, const char *func, int line,
                  const char *fmt, ...)
{
    char        message[4096];
    char        stamp[32];
    char        out[4352];
    time_t      now;
    struct tm   tm_now;
    va_list     ap;
    int         n;

    if (g_lock != NULL) {
        cv_mutex_lock(g_lock);
    }
    if (level < g_level) {
        if (g_lock != NULL) {
            cv_mutex_unlock(g_lock);
        }
        return;
    }
    va_start(ap, fmt);
    vsnprintf(message, sizeof(message), fmt, ap);
    va_end(ap);

    now = time(NULL);
#ifdef _WIN32
    localtime_s(&tm_now, &now);
#else
    localtime_r(&now, &tm_now);
#endif
    strftime(stamp, sizeof(stamp), "%Y-%m-%dT%H:%M:%S", &tm_now);

    if (level == CV_LOG_DEBUG) {
        n = snprintf(out, sizeof(out), "%s.%03u %s %s:%s$%d %s %s",
                     stamp, (unsigned)(cv_now_ms() % 1000u),
                     level_name(level), file != NULL ? file : "?",
                     func != NULL ? func : "?", line,
                     module != NULL ? module : "-", message);
    } else {
        n = snprintf(out, sizeof(out), "%s.%03u %s %s %s",
                     stamp, (unsigned)(cv_now_ms() % 1000u),
                     level_name(level), module != NULL ? module : "-", message);
    }
    if (n < 0) {
        if (g_lock != NULL) {
            cv_mutex_unlock(g_lock);
        }
        return;
    }
    if (g_has_sink && g_sink.fn != NULL) {
        g_sink.fn(g_sink.user, level, module, out);
        if (g_lock != NULL) {
            cv_mutex_unlock(g_lock);
        }
        return;
    }
    if (g_console) {
        fprintf(stderr, "%s\n", out);
        fflush(stderr);
    }
    if (g_file != NULL) {
        fprintf(g_file, "%s\n", out);
        if (level >= CV_LOG_ERROR) {
            fflush(g_file);
        }
    }
    if (g_lock != NULL) {
        cv_mutex_unlock(g_lock);
    }
}
