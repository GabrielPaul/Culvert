#include "server/server.h"
#include "server/slot.h"

#include <ctype.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "culvert/config.h"
#include "culvert/log.h"
#include "culvert/platform.h"
#include "core/proto.h"
#include "core/session.h"

#ifdef _WIN32
#include <windows.h>
#endif

typedef struct {
    char client_id[CV_CLIENT_ID_MAX + 1];
    char password[CV_PASSWORD_MAX + 1];
} cv_credential_t;

struct cv_server {
    cv_sock_t control_listener;
    char      listen_addr[64];
    int       control_port;
    int       max_pairs;

    char client_ids[CV_MAX_PAIRS][CV_CLIENT_ID_MAX + 1];
    size_t client_count;
    cv_credential_t creds[CV_MAX_PAIRS];
    size_t cred_count;

    cv_slot_t *slots;
    size_t     slot_count;
    cv_thread_t *acceptor;
    volatile int stop;
};

typedef struct cv_server cv_server_t;

static volatile sig_atomic_t g_server_stop = 0;

static void on_signal(int sig)
{
    (void)sig;
    g_server_stop = 1;
}

#ifdef _WIN32
static BOOL WINAPI console_handler(DWORD type)
{
    if (type == CTRL_C_EVENT || type == CTRL_BREAK_EVENT ||
        type == CTRL_CLOSE_EVENT) {
        g_server_stop = 1;
        return TRUE;
    }
    return FALSE;
}
#endif

static char *trim(char *s)
{
    char *end;

    while (*s != '\0' && isspace((unsigned char)*s)) {
        ++s;
    }
    end = s + strlen(s);
    while (end > s && isspace((unsigned char)end[-1])) {
        --end;
    }
    *end = '\0';
    return s;
}

static cv_status_t copy_str(char *dst, size_t cap, const char *src)
{
    size_t n;

    if (src == NULL) {
        return CV_ERR_INVALID;
    }
    n = strlen(src);
    if (n + 1 > cap) {
        return CV_ERR_INVALID;
    }
    memcpy(dst, src, n + 1);
    return CV_OK;
}

static int valid_client_id(const char *s)
{
    size_t i, n;

    if (s == NULL) {
        return 0;
    }
    n = strlen(s);
    if (n == 0 || n > CV_CLIENT_ID_MAX) {
        return 0;
    }
    for (i = 0; i < n; ++i) {
        char ch = s[i];
        if (!((ch >= 'a' && ch <= 'z') || (ch >= '0' && ch <= '9') ||
              ch == '_' || ch == '-')) {
            return 0;
        }
    }
    return 1;
}

static int valid_password(const char *s)
{
    size_t i, n;

    if (s == NULL) {
        return 0;
    }
    n = strlen(s);
    if (n == 0 || n > CV_PASSWORD_MAX) {
        return 0;
    }
    for (i = 0; i < n; ++i) {
        unsigned char ch = (unsigned char)s[i];
        if (ch < 0x21 || ch > 0x7e) {
            return 0;
        }
    }
    return 1;
}

static cv_log_level_t parse_level(const char *s, int *ok)
{
    *ok = 1;
    if (s == NULL || strcmp(s, "info") == 0) return CV_LOG_INFO;
    if (strcmp(s, "debug") == 0)  return CV_LOG_DEBUG;
    if (strcmp(s, "notice") == 0) return CV_LOG_NOTICE;
    if (strcmp(s, "warn") == 0)   return CV_LOG_WARN;
    if (strcmp(s, "error") == 0)  return CV_LOG_ERROR;
    if (strcmp(s, "fatal") == 0)  return CV_LOG_FATAL;
    *ok = 0;
    return CV_LOG_INFO;
}

static int cred_find(const cv_server_t *s, const char *id,
                     const cv_credential_t **out)
{
    size_t i;

    for (i = 0; i < s->cred_count; ++i) {
        if (strcmp(s->creds[i].client_id, id) == 0) {
            *out = &s->creds[i];
            return 1;
        }
    }
    return 0;
}

static int ct_equal(const char *a, const char *b)
{
    size_t i, n;
    unsigned diff = 0;

    if (a == NULL || b == NULL) {
        return 0;
    }
    n = strlen(a);
    if (n != strlen(b)) {
        return 0;
    }
    for (i = 0; i < n; ++i) {
        diff |= (unsigned)(a[i] ^ b[i]);
    }
    return diff == 0;
}

static int load_credentials(cv_server_t *s, const char *path)
{
    FILE *fp;
    char line[512];

    fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }
    s->cred_count = 0;
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *p = trim(line);
        char *eq;
        char *id;
        char *pass;
        size_t i;

        if (p[0] == '\0' || p[0] == '#' || p[0] == ';') {
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL) {
            fclose(fp);
            return 0;
        }
        *eq = '\0';
        id = trim(p);
        pass = trim(eq + 1);
        if (!valid_client_id(id) || !valid_password(pass) ||
            s->cred_count >= CV_MAX_PAIRS) {
            fclose(fp);
            return 0;
        }
        for (i = 0; i < s->cred_count; ++i) {
            if (strcmp(s->creds[i].client_id, id) == 0 ||
                strcmp(s->creds[i].password, pass) == 0) {
                fclose(fp);
                return 0;
            }
        }
        strcpy(s->creds[s->cred_count].client_id, id);
        strcpy(s->creds[s->cred_count].password, pass);
        s->cred_count++;
    }
    fclose(fp);
    return 1;
}

static int has_duplicate_client_key(const char *path)
{
    FILE *fp;
    char line[512];
    char seen[CV_MAX_PAIRS][CV_CLIENT_ID_MAX + 1];
    size_t seen_count = 0;
    int in_clients = 0;

    fp = fopen(path, "r");
    if (fp == NULL) {
        return 0;
    }
    while (fgets(line, sizeof(line), fp) != NULL) {
        char *p = trim(line);
        char *eq;
        char *key;
        size_t i;

        if (p[0] == '[') {
            in_clients = strncmp(p, "[clients]", 9) == 0;
            continue;
        }
        if (!in_clients || p[0] == '\0' || p[0] == '#' || p[0] == ';') {
            continue;
        }
        eq = strchr(p, '=');
        if (eq == NULL) {
            continue;
        }
        *eq = '\0';
        key = trim(p);
        if (key[0] == '\0' || strlen(key) > CV_CLIENT_ID_MAX) {
            continue;
        }
        for (i = 0; i < seen_count; ++i) {
            if (strcmp(seen[i], key) == 0) {
                fclose(fp);
                return 1;
            }
        }
        if (seen_count < CV_MAX_PAIRS) {
            strcpy(seen[seen_count], key);
            seen_count++;
        }
    }
    fclose(fp);
    return 0;
}

static int load_config(cv_server_t *s, const char *config_path,
                       cv_config_t **out_cfg)
{
    cv_config_t *cfg = NULL;
    const char *value;
    const char *password_file = NULL;
    char resolved[1024];
    int console = 1;
    int level_ok = 1;
    cv_log_level_t level;
    const char *log_file_cfg;
    char log_file[1024];
    int i, n;

    if (has_duplicate_client_key(config_path)) {
        return 0;
    }
    if (cv_config_open(config_path, &cfg) != CV_OK) {
        return 0;
    }
    value = cv_config_get(cfg, "server:listen_addr", "0.0.0.0");
    if (copy_str(s->listen_addr, sizeof(s->listen_addr), value) != CV_OK) {
        cv_config_close(cfg);
        return 0;
    }
    if (cv_config_get_int(cfg, "server:control_port", 9000,
                          &s->control_port) != CV_OK ||
        s->control_port <= 0 || s->control_port > 65535) {
        cv_config_close(cfg);
        return 0;
    }
    if (cv_config_get_int(cfg, "server:max_pairs", 8,
                          &s->max_pairs) != CV_OK ||
        s->max_pairs <= 0 || s->max_pairs > CV_MAX_PAIRS) {
        cv_config_close(cfg);
        return 0;
    }
    n = cv_config_section_count(cfg, "clients");
    if (n <= 0 || n > CV_MAX_PAIRS) {
        cv_config_close(cfg);
        return 0;
    }
    s->client_count = 0;
    for (i = 0; i < n; ++i) {
        const char *key = cv_config_section_key(cfg, "clients", i);
        const char *val = cv_config_section_value(cfg, "clients", i);
        if (key == NULL || val == NULL) {
            cv_config_close(cfg);
            return 0;
        }
        if (strcmp(val, "1") == 0) {
            if (!valid_client_id(key) ||
                s->client_count >= CV_MAX_PAIRS) {
                cv_config_close(cfg);
                return 0;
            }
            strcpy(s->client_ids[s->client_count], key);
            s->client_count++;
        } else if (strcmp(val, "0") != 0) {
            cv_config_close(cfg);
            return 0;
        }
    }
    if (s->client_count == 0) {
        cv_config_close(cfg);
        return 0;
    }
    if (cv_config_require(cfg, "auth:password_file", &password_file) != CV_OK ||
        cv_config_resolve(cfg, password_file, resolved, sizeof(resolved)) != CV_OK ||
        !load_credentials(s, resolved)) {
        cv_config_close(cfg);
        return 0;
    }
    for (i = 0; i < (int)s->client_count; ++i) {
        const cv_credential_t *cred = NULL;
        if (!cred_find(s, s->client_ids[i], &cred) || cred == NULL) {
            cv_config_close(cfg);
            return 0;
        }
    }
    level = parse_level(cv_config_get(cfg, "log:level", "info"), &level_ok);
    if (!level_ok) {
        cv_config_close(cfg);
        return 0;
    }
    if (cv_config_get_bool(cfg, "log:console", 1, &console) != CV_OK) {
        console = 1;
    }
    log_file_cfg = cv_config_get(cfg, "log:file", NULL);
    if (log_file_cfg != NULL && log_file_cfg[0] != '\0') {
        if (cv_config_resolve(cfg, log_file_cfg, log_file,
                              sizeof(log_file)) != CV_OK) {
            cv_config_close(cfg);
            return 0;
        }
    } else {
        log_file[0] = '\0';
    }
    if (cv_log_init(NULL, level, log_file[0] != '\0' ? log_file : NULL,
                    console) != CV_OK && log_file[0] != '\0') {
        /* fall back to console */
    }
    *out_cfg = cfg;
    return 1;
}

static cv_status_t send_all(int fd, const char *buf, size_t len, int timeout_ms)
{
    uint64_t deadline = cv_now_ms() + (uint64_t)timeout_ms;
    size_t off = 0;

    while (off < len) {
        size_t n = 0;
        cv_status_t st = cv_sock_send(fd, buf + off, len - off, &n);
        if (st == CV_OK) {
            off += n;
            continue;
        }
        if (st == CV_ERR_INTR) {
            continue;
        }
        if (st == CV_ERR_WOULDBLOCK) {
            cv_fdset_t w;
            int ready = 0;
            uint64_t now = cv_now_ms();
            if (now >= deadline) {
                return CV_ERR_TIMEOUT;
            }
            cv_fdset_zero(&w);
            cv_fdset_add(&w, fd);
            st = cv_select(NULL, &w, NULL, (int)(deadline - now), &ready);
            if (st == CV_OK && ready > 0) {
                continue;
            }
            return st == CV_OK ? CV_ERR_TIMEOUT : st;
        }
        return st;
    }
    return CV_OK;
}

static cv_status_t read_line(int fd, cv_linebuf_t *lb,
                             char **line, size_t *line_len, int timeout_ms)
{
    uint64_t deadline = cv_now_ms() + (uint64_t)timeout_ms;

    for (;;) {
        char ch;
        size_t n = 0;
        size_t used = 0;
        cv_status_t st;
        cv_line_result_t lr;
        cv_fdset_t r;
        int ready = 0;
        uint64_t now = cv_now_ms();

        if (now >= deadline) {
            return CV_ERR_TIMEOUT;
        }
        cv_fdset_zero(&r);
        cv_fdset_add(&r, fd);
        st = cv_select(&r, NULL, NULL, (int)(deadline - now), &ready);
        if (st != CV_OK || ready <= 0) {
            return st == CV_OK ? CV_ERR_TIMEOUT : st;
        }
        st = cv_sock_recv(fd, &ch, 1, &n);
        if (st != CV_OK) {
            return st;
        }
        lr = cv_linebuf_feed(lb, &ch, 1, &used, line, line_len);
        if (lr == CV_LINE_COMPLETE) {
            return CV_OK;
        }
        if (lr == CV_LINE_TOO_LONG) {
            return CV_ERR_INVALID;
        }
    }
}

static int parse_u32(const char *s, uint32_t *out)
{
    char *end = NULL;
    unsigned long v;

    if (s == NULL || out == NULL) {
        return 0;
    }
    v = strtoul(s, &end, 10);
    if (end == s || *end != '\0' || v == 0 || v > 0xfffffffful) {
        return 0;
    }
    *out = (uint32_t)v;
    return 1;
}

static cv_slot_t *find_slot(cv_server_t *s, const char *client_id){
    cv_slot_t *slot = s->slots;

    while (slot != NULL) {
        if (strcmp(slot->client_id, client_id) == 0) {
            return slot;
        }
        slot = slot->next;
    }
    return NULL;
}

static void queue_control(cv_slot_t *slot, cv_sock_t fd)
{
    cv_mutex_lock(slot->lock);
    if (slot->pending_control != CV_SOCK_INVALID) {
        cv_sock_close(slot->pending_control);
    }
    slot->pending_control = fd;
    slot->pending_replace = slot->active ? 1 : 0;
    cv_cond_signal(slot->cond);
    cv_mutex_unlock(slot->lock);
}

static int send_auth_err(cv_sock_t fd, const char *code)
{
    char line[96];
    int n = snprintf(line, sizeof(line), "AUTH_ERR %s\n", code);

    if (n < 0 || (size_t)n >= sizeof(line)) {
        return 0;
    }
    return send_all(fd, line, (size_t)n, 1000) == CV_OK;
}

static void *acceptor_thread(void *arg)
{
    cv_server_t *s = (cv_server_t *)arg;
    cv_poller_t *p = NULL;
    cv_poller_event_t ev;
    cv_linebuf_t lb;

    if (cv_poller_create(&p) != CV_OK ||
        cv_poller_add(p, s->control_listener, CV_EV_READ, NULL) != CV_OK) {
        cv_poller_destroy(p);
        return NULL;
    }
    while (!s->stop && !g_server_stop) {
        size_t n = 0;
        size_t i;
        cv_status_t st = cv_poller_wait(p, &ev, 1, 200, &n);
        if (st == CV_ERR_INTR) {
            continue;
        }
        if (st != CV_OK || n == 0) {
            continue;
        }
        for (i = 0; i < n; ++i) {
            cv_sock_t fd;
            char *line = NULL;
            size_t line_len = 0;
            cv_msg_t msg;
            cv_slot_t *slot;
            const cv_credential_t *cred = NULL;

            if (cv_sock_accept(s->control_listener, &fd, NULL, 0) != CV_OK) {
                continue;
            }
            cv_linebuf_reset(&lb);
            if (read_line(fd, &lb, &line, &line_len, 5000) != CV_OK ||
                cv_proto_parse(line, &msg) != CV_OK ||
                msg.type != CV_MSG_AUTH || msg.argc != 2) {
                CV_LOG_WARN("server", "rejected malformed AUTH");
                send_auth_err(fd, "INTERNAL");
                cv_sock_close(fd);
                continue;
            }
            slot = find_slot(s, msg.arg[0]);
            if (slot == NULL) {
                send_auth_err(fd, "UNKNOWN_CLIENT");
                cv_sock_close(fd);
                continue;
            }
            if (!cred_find(s, msg.arg[0], &cred) || cred == NULL ||
                !ct_equal(cred->password, msg.arg[1])) {
                send_auth_err(fd, "BAD_PASSWORD");
                cv_sock_close(fd);
                continue;
            }
            queue_control(slot, fd);
        }
    }
    cv_poller_destroy(p);
    return NULL;
}

static void pair_close(cv_slot_t *slot, cv_pair_t *pair)
{
    if (pair == NULL) {
        return;
    }
    if (pair->visitor_fd != CV_SOCK_INVALID) {
        if (slot->poller != NULL) {
            cv_poller_del(slot->poller, pair->visitor_fd);
        }
        cv_sock_close(pair->visitor_fd);
    }
    if (pair->data_fd != CV_SOCK_INVALID) {
        if (slot->poller != NULL) {
            cv_poller_del(slot->poller, pair->data_fd);
        }
        cv_sock_close(pair->data_fd);
    }
    cv_pair_reset(pair);
}

static cv_pair_t *pair_find(cv_slot_t *slot, cv_sock_t fd)
{
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        cv_pair_t *p = &slot->session.pairs[i];
        if (p->state != CV_PAIR_EMPTY &&
            (p->visitor_fd == fd || p->data_fd == fd)) {
            return p;
        }
    }
    return NULL;
}

static void session_close(cv_slot_t *slot)
{
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        pair_close(slot, &slot->session.pairs[i]);
    }
    if (slot->session.control_fd != CV_SOCK_INVALID) {
        if (slot->poller != NULL) {
            cv_poller_del(slot->poller, slot->session.control_fd);
        }
        cv_sock_close(slot->session.control_fd);
    }
    if (slot->session.data_listener != CV_SOCK_INVALID) {
        if (slot->poller != NULL) {
            cv_poller_del(slot->poller, slot->session.data_listener);
        }
        cv_sock_close(slot->session.data_listener);
    }
    cv_session_init(&slot->session);
    slot->active = 0;
}

static int slot_start_session(cv_slot_t *slot, cv_sock_t control)
{
    char auth_ok[128];
    int n;

    cv_session_init(&slot->session);
    slot->session.control_fd = control;
    slot->session.public_listener = slot->public_listener;
    slot->session.public_port = slot->public_port;
    if (cv_sock_open(&slot->session.data_listener) != CV_OK ||
        cv_sock_set_nonblock(slot->session.data_listener) != CV_OK ||
        cv_sock_bind_listen(slot->session.data_listener, "0.0.0.0", 0,
                            &slot->session.data_port) != CV_OK) {
        session_close(slot);
        return 0;
    }
    if (cv_proto_token_make(slot->session.token) != CV_OK) {
        session_close(slot);
        return 0;
    }
    n = snprintf(auth_ok, sizeof(auth_ok), "AUTH_OK %u %u %s\n",
                 (unsigned)slot->session.public_port,
                 (unsigned)slot->session.data_port, slot->session.token);
    if (n < 0 || (size_t)n >= sizeof(auth_ok) ||
        send_all(control, auth_ok, (size_t)n, 1000) != CV_OK) {
        session_close(slot);
        return 0;
    }
    if (slot->poller != NULL) {
        if (cv_poller_add(slot->poller, control, CV_EV_READ, NULL) != CV_OK ||
            cv_poller_add(slot->poller, slot->session.data_listener,
                           CV_EV_READ, NULL) != CV_OK) {
            session_close(slot);
            return 0;
        }
    }
    slot->session.state = CV_SESSION_READY;
    slot->session.last_rx_ms = cv_now_ms();
    slot->active = 1;
    return 1;
}

static void pair_update_interest(cv_slot_t *slot, cv_pair_t *pair)
{
    uint32_t vev = 0;
    uint32_t dev = 0;

    if (pair->visitor_fd != CV_SOCK_INVALID) {
        if (!pair->visitor_eof && pair->to_data != NULL &&
            cv_buf_space(pair->to_data) >= 65536) {
            vev |= CV_EV_READ;
        }
        if (pair->to_visitor != NULL && cv_buf_len(pair->to_visitor) > 0) {
            vev |= CV_EV_WRITE;
        }
        if (slot->poller != NULL) {
            cv_poller_mod(slot->poller, pair->visitor_fd, vev, NULL);
        }
    }
    if (pair->data_fd != CV_SOCK_INVALID) {
        if (!pair->data_eof && pair->to_visitor != NULL &&
            cv_buf_space(pair->to_visitor) >= 65536) {
            dev |= CV_EV_READ;
        }
        if (pair->to_data != NULL && cv_buf_len(pair->to_data) > 0) {
            dev |= CV_EV_WRITE;
        }
        if (slot->poller != NULL) {
            cv_poller_mod(slot->poller, pair->data_fd, dev, NULL);
        }
    }
}

static int pair_flush(cv_slot_t *slot, cv_pair_t *pair, cv_sock_t fd,
                      cv_buf_t *buf)
{
    while (cv_buf_len(buf) > 0) {
        char out[65536];
        size_t n = cv_buf_peek(buf, out, sizeof(out));
        size_t sent = 0;
        cv_status_t st = cv_sock_send(fd, out, n, &sent);
        if (st == CV_OK) {
            cv_buf_consume(buf, sent);
            continue;
        }
        if (st == CV_ERR_WOULDBLOCK || st == CV_ERR_INTR) {
            break;
        }
        return -1;
    }
    pair_update_interest(slot, pair);
    return 0;
}

static int pair_read_to(cv_slot_t *slot, cv_pair_t *pair,
                        cv_sock_t from, cv_sock_t to, cv_buf_t *buf,
                        int *eof)
{
    char tmp[65536];
    size_t n = 0;
    cv_status_t st = cv_sock_recv(from, tmp, sizeof(tmp), &n);
    if (st == CV_ERR_WOULDBLOCK || st == CV_ERR_INTR) {
        return 0;
    }
    if (st == CV_ERR_CLOSED) {
        *eof = 1;
        pair_update_interest(slot, pair);
        return 0;
    }
    if (st != CV_OK) {
        return -1;
    }
    if (cv_buf_append(buf, tmp, n) != CV_OK) {
        return -1;
    }
    return pair_flush(slot, pair, to, buf);
}

static void slot_timeouts(cv_slot_t *slot)
{
    uint64_t now = cv_now_ms();
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        cv_pair_t *p = &slot->session.pairs[i];
        if (p->state == CV_PAIR_PENDING &&
            now - p->created_ms >= 10000) {
            pair_close(slot, p);
        }
    }
    if (slot->active && now - slot->session.last_rx_ms >= 120000) {
        session_close(slot);
    }
}

static void slot_accept_visitor(cv_slot_t *slot)
{
    for (;;) {
        cv_sock_t v = CV_SOCK_INVALID;
        cv_status_t st = cv_sock_accept(slot->public_listener, &v, NULL, 0);
        size_t k;
        cv_pair_t *pair = NULL;
        char req[64];
        int rn;

        if (st != CV_OK) {
            return;
        }
        if (!slot->active) {
            cv_sock_close(v);
            continue;
        }
        for (k = 0; k < CV_MAX_PAIRS; ++k) {
            if (slot->session.pairs[k].state == CV_PAIR_EMPTY ||
                slot->session.pairs[k].state == CV_PAIR_CLOSED) {
                pair = &slot->session.pairs[k];
                break;
            }
        }
        if (pair == NULL) {
            cv_sock_close(v);
            continue;
        }
        cv_pair_reset(pair);
        pair->req_id = cv_session_next_req_id(&slot->session);
        if (pair->req_id == 0) {
            cv_sock_close(v);
            continue;
        }
        pair->state = CV_PAIR_PENDING;
        pair->visitor_fd = v;
        pair->created_ms = cv_now_ms();
        rn = snprintf(req, sizeof(req), "REQ %u\n", pair->req_id);
        if (rn < 0 || (size_t)rn >= sizeof(req) ||
            send_all(slot->session.control_fd, req, (size_t)rn, 1000) != CV_OK) {
            cv_sock_close(v);
            cv_pair_reset(pair);
        }
    }
}

static void slot_accept_data(cv_slot_t *slot)
{
    for (;;) {
        cv_sock_t d = CV_SOCK_INVALID;
        cv_status_t st = cv_sock_accept(slot->session.data_listener, &d, NULL, 0);
        cv_linebuf_t lb;
        char *line = NULL;
        size_t line_len = 0;
        cv_msg_t msg;
        uint32_t id = 0;
        size_t i;
        cv_pair_t *pair = NULL;

        if (st != CV_OK) {
            return;
        }
        cv_linebuf_reset(&lb);
        if (read_line(d, &lb, &line, &line_len, 5000) != CV_OK ||
            cv_proto_parse(line, &msg) != CV_OK ||
            msg.type != CV_MSG_PULL || msg.argc != 2 ||
            !cv_proto_token_equal(msg.arg[0], slot->session.token) ||
            !parse_u32(msg.arg[1], &id)) {
            cv_sock_close(d);
            continue;
        }
        for (i = 0; i < CV_MAX_PAIRS; ++i) {
            if (slot->session.pairs[i].state == CV_PAIR_PENDING &&
                slot->session.pairs[i].req_id == id) {
                pair = &slot->session.pairs[i];
                break;
            }
        }
        if (pair == NULL || pair->data_fd != CV_SOCK_INVALID) {
            cv_sock_close(d);
            continue;
        }
        {
            char paired[32];
            int pn = snprintf(paired, sizeof(paired), "PAIRED %u\n", id);
            if (pn < 0 || (size_t)pn >= sizeof(paired) ||
                send_all(d, paired, (size_t)pn, 1000) != CV_OK) {
                cv_sock_close(d);
                continue;
            }
        }
        pair->data_fd = d;
        pair->state = CV_PAIR_PAIRED;
        pair->visitor_eof = 0;
        pair->data_eof = 0;
        pair->to_visitor = cv_buf_new(1024 * 1024);
        pair->to_data = cv_buf_new(1024 * 1024);
        if (pair->to_visitor == NULL || pair->to_data == NULL) {
            pair_close(slot, pair);
            continue;
        }
        if (slot->poller != NULL) {
            if (cv_poller_add(slot->poller, pair->visitor_fd, CV_EV_READ, NULL)
                    != CV_OK ||
                cv_poller_add(slot->poller, pair->data_fd, CV_EV_READ, NULL)
                    != CV_OK) {
                pair_close(slot, pair);
                continue;
            }
            pair_update_interest(slot, pair);
        }
        slot->session.last_rx_ms = cv_now_ms();
    }
}

static void slot_control_read(cv_slot_t *slot)
{
    char buf[1024];
    size_t n = 0;
    cv_status_t st = cv_sock_recv(slot->session.control_fd, buf, sizeof(buf), &n);

    if (st == CV_ERR_CLOSED) {
        session_close(slot);
        return;
    }
    if (st != CV_OK) {
        return;
    }
    {
        size_t off = 0;
        while (off < n) {
            size_t used = 0;
            char *line = NULL;
            size_t line_len = 0;
            cv_line_result_t lr = cv_linebuf_feed(
                &slot->session.control_lb, buf + off, n - off,
                &used, &line, &line_len);
            cv_msg_t msg;
            off += used;
            if (lr == CV_LINE_TOO_LONG) {
                session_close(slot);
                return;
            }
            if (lr != CV_LINE_COMPLETE) {
                break;
            }
            if (cv_proto_parse(line, &msg) != CV_OK) {
                session_close(slot);
                return;
            }
            if (msg.type == CV_MSG_BEAT && msg.argc == 2 &&
                cv_proto_token_equal(msg.arg[0], slot->session.token)) {
                char ack[64];
                int an = snprintf(ack, sizeof(ack), "BEAT_ACK %s\n", msg.arg[1]);
                if (an < 0 || send_all(slot->session.control_fd, ack,
                                       (size_t)an, 1000) != CV_OK) {
                    session_close(slot);
                    return;
                }
                slot->session.last_rx_ms = cv_now_ms();
            } else if (msg.type == CV_MSG_BYE || msg.type == CV_MSG_ERR) {
                session_close(slot);
                return;
            } else {
                session_close(slot);
                return;
            }
        }
    }
}

static void slot_pair_event(cv_slot_t *slot, cv_pair_t *pair,
                            cv_sock_t fd, uint32_t events)
{
    if (pair == NULL) {
        return;
    }
    if ((events & CV_EV_ERR) != 0) {
        pair_close(slot, pair);
        return;
    }
    if ((events & CV_EV_HUP) != 0) {
        events |= CV_EV_READ;
    }
    if (fd == pair->visitor_fd) {
        if ((events & CV_EV_READ) != 0 && !pair->visitor_eof) {
            if (pair_read_to(slot, pair, pair->visitor_fd, pair->data_fd,
                             pair->to_data, &pair->visitor_eof) < 0) {
                pair_close(slot, pair);
                return;
            }
        }
        if ((events & CV_EV_WRITE) != 0 &&
            cv_buf_len(pair->to_visitor) > 0) {
            if (pair_flush(slot, pair, pair->visitor_fd,
                           pair->to_visitor) < 0) {
                pair_close(slot, pair);
                return;
            }
        }
    } else if (fd == pair->data_fd) {
        if ((events & CV_EV_READ) != 0 && !pair->data_eof) {
            if (pair_read_to(slot, pair, pair->data_fd, pair->visitor_fd,
                             pair->to_visitor, &pair->data_eof) < 0) {
                pair_close(slot, pair);
                return;
            }
        }
        if ((events & CV_EV_WRITE) != 0 &&
            cv_buf_len(pair->to_data) > 0) {
            if (pair_flush(slot, pair, pair->data_fd,
                           pair->to_data) < 0) {
                pair_close(slot, pair);
                return;
            }
        }
    } else {
        return;
    }
    if (pair->visitor_eof && cv_buf_len(pair->to_data) == 0) {
        cv_sock_shutdown(pair->data_fd);
    }
    if (pair->data_eof && cv_buf_len(pair->to_visitor) == 0) {
        cv_sock_shutdown(pair->visitor_fd);
    }
    slot->session.last_rx_ms = cv_now_ms();
    if (pair->visitor_eof && pair->data_eof &&
        cv_buf_len(pair->to_visitor) == 0 &&
        cv_buf_len(pair->to_data) == 0) {
        pair_close(slot, pair);
    }
}

static void *slot_thread(void *arg)
{
    cv_slot_t *slot = (cv_slot_t *)arg;
    cv_server_t *s = slot->server;
    cv_poller_t *p = NULL;
    cv_poller_event_t events[32];
    cv_sock_t control = CV_SOCK_INVALID;

    if (cv_poller_create(&p) != CV_OK ||
        cv_poller_add(p, slot->public_listener, CV_EV_READ, NULL) != CV_OK) {
        cv_poller_destroy(p);
        return NULL;
    }
    slot->poller = p;
    while (!s->stop && !slot->stop && !g_server_stop) {
        size_t n = 0;
        size_t i;
        cv_status_t st;

        control = CV_SOCK_INVALID;
        cv_mutex_lock(slot->lock);
        if (slot->pending_control != CV_SOCK_INVALID) {
            control = slot->pending_control;
            slot->pending_control = CV_SOCK_INVALID;
            slot->pending_replace = 0;
        }
        cv_mutex_unlock(slot->lock);

        if (control != CV_SOCK_INVALID) {
            if (slot->active) {
                session_close(slot);
            }
            if (!slot_start_session(slot, control)) {
                /* slot_start_session already closed the control fd. */
            }
        }

        st = cv_poller_wait(p, events, 32, 200, &n);
        if (st == CV_ERR_INTR) {
            continue;
        }
        if (st != CV_OK) {
            break;
        }
        for (i = 0; i < n; ++i) {
            cv_sock_t fd = events[i].fd;
            if (fd == slot->public_listener) {
                slot_accept_visitor(slot);
            } else if (slot->active && fd == slot->session.control_fd) {
                slot_control_read(slot);
            } else if (slot->active && fd == slot->session.data_listener) {
                slot_accept_data(slot);
            } else if (slot->active) {
                cv_pair_t *pair = pair_find(slot, fd);
                if (pair != NULL) {
                    slot_pair_event(slot, pair, fd, events[i].events);
                }
            }
        }
        slot_timeouts(slot);
    }
    session_close(slot);
    slot->poller = NULL;
    cv_poller_destroy(p);
    return NULL;
}
static void server_free(cv_server_t *s)
{
    cv_slot_t *slot = s->slots;

    s->stop = 1;
    while (slot != NULL) {
        slot->stop = 1;
        if (slot->lock != NULL) {
            cv_mutex_lock(slot->lock);
            cv_cond_broadcast(slot->cond);
            cv_mutex_unlock(slot->lock);
        }
        slot = slot->next;
    }
    slot = s->slots;
    while (slot != NULL) {
        cv_slot_t *next = slot->next;
        if (slot->thread != NULL) {
            cv_thread_join(slot->thread);
        }
        if (slot->pending_control != CV_SOCK_INVALID) {
            cv_sock_close(slot->pending_control);
        }
        if (slot->public_listener != CV_SOCK_INVALID) {
            cv_sock_close(slot->public_listener);
        }
        if (slot->lock != NULL) {
            cv_mutex_destroy(slot->lock);
        }
        if (slot->cond != NULL) {
            cv_cond_destroy(slot->cond);
        }
        free(slot);
        slot = next;
    }
    if (s->acceptor != NULL) {
        cv_thread_join(s->acceptor);
        s->acceptor = NULL;
    }
    if (s->control_listener != CV_SOCK_INVALID) {
        cv_sock_close(s->control_listener);
        s->control_listener = CV_SOCK_INVALID;
    }
}

int cv_server_run(const char *config_path)
{
    cv_server_t s;
    cv_config_t *cfg = NULL;
    int i;

    memset(&s, 0, sizeof(s));
    s.control_listener = CV_SOCK_INVALID;
    g_server_stop = 0;

    if (!load_config(&s, config_path, &cfg)) {
        fprintf(stderr, "culvert: invalid server config\n");
        return 2;
    }
    if (cv_sock_open(&s.control_listener) != CV_OK ||
        cv_sock_set_nonblock(s.control_listener) != CV_OK ||
        cv_sock_bind_listen(s.control_listener, s.listen_addr,
                            (uint16_t)s.control_port, NULL) != CV_OK) {
        fprintf(stderr, "culvert: cannot bind control port\n");
        cv_config_close(cfg);
        cv_log_fini();
        return 3;
    }
    for (i = 0; i < (int)s.client_count; ++i) {
        cv_slot_t *slot = (cv_slot_t *)calloc(1, sizeof(*slot));
        cv_status_t st;

        if (slot == NULL) {
            cv_config_close(cfg);
            cv_log_fini();
            server_free(&s);
            return 3;
        }
        slot->server = &s;
        slot->public_listener = CV_SOCK_INVALID;
        slot->pending_control = CV_SOCK_INVALID;
        strcpy(slot->client_id, s.client_ids[i]);
        slot->next = s.slots;
        s.slots = slot;
        s.slot_count++;
        if (cv_sock_open(&slot->public_listener) != CV_OK ||
            cv_sock_set_nonblock(slot->public_listener) != CV_OK ||
            cv_sock_bind_listen(slot->public_listener, "0.0.0.0", 0,
                                &slot->public_port) != CV_OK ||
            cv_mutex_init(&slot->lock) != CV_OK ||
            cv_cond_init(&slot->cond) != CV_OK) {
            cv_config_close(cfg);
            cv_log_fini();
            server_free(&s);
            return 3;
        }
        st = cv_thread_start(&slot->thread, slot_thread, slot, 256 * 1024);
        if (st != CV_OK) {
            cv_config_close(cfg);
            cv_log_fini();
            server_free(&s);
            return 3;
        }
        printf("CLIENT %s PUBLIC %u\n", slot->client_id,
               (unsigned)slot->public_port);
        fflush(stdout);
        CV_LOG_INFO("server", "client %s public %u", slot->client_id,
                    (unsigned)slot->public_port);
    }
    cv_config_close(cfg);

    if (cv_thread_start(&s.acceptor, acceptor_thread, &s, 256 * 1024)
            != CV_OK) {
        s.stop = 1;
        cv_log_fini();
        server_free(&s);
        return 3;
    }

    signal(SIGINT, on_signal);
#ifdef SIGTERM
    signal(SIGTERM, on_signal);
#endif
#ifdef _WIN32
    SetConsoleCtrlHandler(console_handler, TRUE);
#endif

    while (!g_server_stop) {
        cv_sleep_ms(200);
    }
    s.stop = 1;
    server_free(&s);
    cv_log_fini();
    return 0;
}
