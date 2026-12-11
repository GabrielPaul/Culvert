#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "culvert/client.h"
#include "culvert/platform.h"

static volatile sig_atomic_t g_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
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
    fprintf(stderr, "api client error: %s (%s)\n",
            message != NULL ? message : "error", cv_strerror(status));
}

static int parse_port(const char *s, uint16_t *out)
{
    char *end = NULL;
    long v = strtol(s, &end, 10);

    if (end == s || *end != '\0' || v <= 0 || v > 65535) {
        return 0;
    }
    *out = (uint16_t)v;
    return 1;
}

int main(int argc, char **argv)
{
    cv_client_config_t cfg;
    cv_client_t *client = NULL;
    cv_status_t st;
    int code = 0;

    if (argc != 7) {
        fprintf(stderr,
                "usage: %s <server_addr> <server_port> <client_id> "
                "<password> <local_host> <local_port>\n", argv[0]);
        return 2;
    }
    memset(&cfg, 0, sizeof(cfg));
    cfg.server_addr = argv[1];
    if (!parse_port(argv[2], &cfg.server_port)) {
        return 2;
    }
    cfg.client_id = argv[3];
    cfg.password = argv[4];
    cfg.local_host = argv[5];
    if (!parse_port(argv[6], &cfg.local_port)) {
        return 2;
    }
    cfg.on_ready = on_ready;
    cfg.on_error = on_error;

    signal(SIGINT, on_signal);
#ifdef SIGTERM
    signal(SIGTERM, on_signal);
#endif
    cv_plat_init();
    cv_console_init();

    st = cv_client_start(&cfg, &client);
    if (st != CV_OK) {
        fprintf(stderr, "client start failed: %s\n", cv_strerror(st));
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
        if (st != CV_OK) {
            code = st == CV_ERR_AUTH ? 4 : 5;
        }
        break;
    }
    cv_client_request_stop(client);
    (void)cv_client_wait(client, 3000);
    (void)cv_client_destroy(client);
    cv_plat_fini();
    return code;
}
