#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

#include "culvert/client.h"
#include "culvert/config.h"
#include "culvert/log.h"
#include "culvert/platform.h"
#include "core/proto.h"
#include "server/server.h"

#ifdef _WIN32
#include <windows.h>
#endif

#ifndef CULVERT_VERSION
#define CULVERT_VERSION "0.1.0"
#endif

#if defined(CULVERT_WITH_CLIENT)
static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

#ifdef _WIN32
static BOOL WINAPI console_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT ||
        type == CTRL_CLOSE_EVENT) {
        g_stop = 1;
        return TRUE;
    }
    return FALSE;
}
#endif
#endif /* CULVERT_WITH_CLIENT */

static void usage(FILE *out)
{
    fprintf(out,
            "culvert %s\n"
            "usage:\n"
            "  culvert -V\n"
            "  culvert -h\n"
            "  culvert client -c <config>\n"
            "  culvert client -h\n"
            "  culvert server -h\n",
            CULVERT_VERSION);
}

#if defined(CULVERT_WITH_CLIENT)
static cv_log_level_t parse_level(const char *s, int *ok)
{
    *ok = 1;
    if (s == NULL) {
        return CV_LOG_INFO;
    }
    if (strcmp(s, "debug") == 0)  return CV_LOG_DEBUG;
    if (strcmp(s, "info") == 0)   return CV_LOG_INFO;
    if (strcmp(s, "notice") == 0) return CV_LOG_NOTICE;
    if (strcmp(s, "warn") == 0)   return CV_LOG_WARN;
    if (strcmp(s, "error") == 0)  return CV_LOG_ERROR;
    if (strcmp(s, "fatal") == 0)  return CV_LOG_FATAL;
    *ok = 0;
    return CV_LOG_INFO;
}

static int read_password_file(const char *path, char *out, size_t cap)
{
    FILE *fp;
    size_t n;

    if (path == NULL || out == NULL || cap < 2) {
        return 0;
    }
    fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }
    if (fgets(out, (int)cap, fp) == NULL) {
        fclose(fp);
        return 0;
    }
    fclose(fp);
    n = strlen(out);
    while (n > 0 && (out[n - 1] == '\n' || out[n - 1] == '\r')) {
        out[--n] = '\0';
    }
    return n > 0 ? 1 : 0;
}

static int load_password(const cv_config_t *cfg, const char *path,
                         const char *key, char *out, size_t cap)
{
    const char *method;

    (void)path;
    (void)key;
    method = cv_config_get(cfg, "auth:password_env", NULL);
    if (method != NULL && method[0] != '\0') {
        const char *value = getenv(method);
        if (value == NULL || value[0] == '\0' ||
            strlen(value) + 1 > cap) {
            return 0;
        }
        memcpy(out, value, strlen(value) + 1);
        return 1;
    }
    method = cv_config_get(cfg, "auth:password_file", NULL);
    if (method == NULL || method[0] == '\0') {
        return 0;
    }
    {
        char resolved[1024];
        if (cv_config_resolve(cfg, method, resolved, sizeof(resolved)) != CV_OK) {
            return 0;
        }
        return read_password_file(resolved, out, cap);
    }
}

static void on_ready(void *user, const cv_entry_info_t *entry)
{
    (void)user;
    printf("CULVERT READY %s:%u\n", entry->host, (unsigned)entry->port);
    fflush(stdout);
}

static void on_error(void *user, cv_status_t status, const char *message)
{
    (void)user;
    fprintf(stderr, "culvert client error: %s (%s)\n",
            message != NULL ? message : "error", cv_strerror(status));
}

static int run_client(const char *config_path)
{
    cv_config_t *cfg = NULL;
    cv_client_t *client = NULL;
    cv_client_config_t cc;
    cv_status_t st;
    char password[CV_PASSWORD_MAX + 1];
    char log_file[1024];
    const char *server_addr = NULL;
    const char *client_id = NULL;
    const char *local_host = NULL;
    const char *log_file_cfg = NULL;
    int server_port = 0;
    int local_port = 80;
    int console = 1;
    int level_ok = 1;
    cv_log_level_t level;
    int exit_code = 0;

    memset(password, 0, sizeof(password));
    memset(&cc, 0, sizeof(cc));

    st = cv_config_open(config_path, &cfg);
    if (st != CV_OK) {
        fprintf(stderr, "culvert: cannot load config: %s\n", config_path);
        return 2;
    }
    if (cv_config_require(cfg, "server:addr", &server_addr) != CV_OK ||
        cv_config_require(cfg, "server:client_id", &client_id) != CV_OK ||
        cv_config_get_int(cfg, "server:port", 0, &server_port) != CV_OK ||
        server_port <= 0 || server_port > 65535) {
        fprintf(stderr, "culvert: invalid server config\n");
        cv_config_close(cfg);
        return 2;
    }
    (void)cv_config_get(cfg, "local:host", NULL);
    local_host = cv_config_get(cfg, "local:host", "127.0.0.1");    if (cv_config_get_int(cfg, "local:port", 80, &local_port) != CV_OK ||
        local_port <= 0 || local_port > 65535) {
        fprintf(stderr, "culvert: invalid local port\n");
        cv_config_close(cfg);
        return 2;
    }
    if (!load_password(cfg, config_path, "auth", password, sizeof(password))) {
        fprintf(stderr, "culvert: missing/invalid client password\n");
        cv_config_close(cfg);
        return 2;
    }
    level = parse_level(cv_config_get(cfg, "log:level", "info"), &level_ok);
    if (!level_ok) {
        fprintf(stderr, "culvert: invalid log level\n");
        cv_config_close(cfg);
        return 2;
    }
    if (cv_config_get_bool(cfg, "log:console", 1, &console) != CV_OK) {
        console = 1;
    }
    log_file_cfg = cv_config_get(cfg, "log:file", NULL);
    if (log_file_cfg != NULL && log_file_cfg[0] != '\0') {
        if (cv_config_resolve(cfg, log_file_cfg, log_file,
                              sizeof(log_file)) != CV_OK) {
            fprintf(stderr, "culvert: invalid log path\n");
            cv_config_close(cfg);
            return 2;
        }
    } else {
        log_file[0] = '\0';
    }
    if (cv_log_init(NULL, level, log_file[0] != '\0' ? log_file : NULL,
                    console) != CV_OK && log_file[0] != '\0') {
        /* fall back to console */
    }

    cc.server_addr = server_addr;
    cc.server_port = (uint16_t)server_port;
    cc.client_id = client_id;
    cc.password = password;
    cc.local_host = local_host;
    cc.local_port = (uint16_t)local_port;
    cc.on_ready = on_ready;
    cc.on_error = on_error;

    st = cv_client_start(&cc, &client);
    memset(password, 0, sizeof(password));
    cv_config_close(cfg);
    if (st != CV_OK) {
        fprintf(stderr, "culvert: client start failed: %s\n", cv_strerror(st));
        cv_log_fini();
        return 5;
    }

    for (;;) {
        if (g_stop) {
            cv_client_request_stop(client);
        }
        st = cv_client_wait(client, 200);
        if (st == CV_ERR_TIMEOUT) {
            continue;
        }
        if (st == CV_OK) {
            break;
        }
        exit_code = st == CV_ERR_AUTH ? 4 : 5;
        break;
    }

    cv_client_request_stop(client);
    (void)cv_client_wait(client, 3000);
    (void)cv_client_destroy(client);
    cv_log_fini();
    return exit_code;
}
#endif /* CULVERT_WITH_CLIENT */

int main(int argc, char **argv)
{
    cv_plat_init();
    cv_console_init();

    if (argc < 2) {
        usage(stdout);
        return 0;
    }
    if (strcmp(argv[1], "-V") == 0 || strcmp(argv[1], "--version") == 0) {
        printf("culvert %s\n", CULVERT_VERSION);
        return 0;
    }
    if (strcmp(argv[1], "-h") == 0 || strcmp(argv[1], "--help") == 0) {
        usage(stdout);
        return 0;
    }
    if (strcmp(argv[1], "client") == 0) {
#if defined(CULVERT_WITH_CLIENT)
        if (argc >= 3 && (strcmp(argv[2], "-h") == 0 ||
                          strcmp(argv[2], "--help") == 0)) {
            fprintf(stdout, "usage: culvert client -c <config>\n");
            return 0;
        }
        if (argc != 4 || strcmp(argv[2], "-c") != 0) {
            fprintf(stderr, "usage: culvert client -c <config>\n");
            return 2;
        }
        signal(SIGINT, on_signal);
#ifdef SIGTERM
        signal(SIGTERM, on_signal);
#endif
#ifdef _WIN32
        SetConsoleCtrlHandler(console_handler, TRUE);
#endif
        return run_client(argv[3]);
#else
        fprintf(stderr, "culvert: client support is not built\n");
        return 2;
#endif
    }
    if (strcmp(argv[1], "server") == 0) {
#if defined(CULVERT_WITH_SERVER)
        if (argc >= 3 && (strcmp(argv[2], "-h") == 0 ||
                          strcmp(argv[2], "--help") == 0)) {
            fprintf(stdout, "usage: culvert server -c <config>\n");
            return 0;
        }
        if (argc != 4 || strcmp(argv[2], "-c") != 0) {
            fprintf(stderr, "usage: culvert server -c <config>\n");
            return 2;
        }
        return cv_server_run(argv[3]);
#else
        fprintf(stderr, "culvert: server support is not built\n");
        return 2;
#endif
    }
    usage(stderr);
    return 2;
}
