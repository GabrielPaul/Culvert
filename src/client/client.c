#include "client/client_internal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "culvert/log.h"

#define CONNECT_TIMEOUT_MS  5000
#define AUTH_TIMEOUT_MS     5000
#define PAIR_TIMEOUT_MS     5000
#define HEARTBEAT_MS        30000
#define ACK_TIMEOUT_MS      90000
#define IO_CHUNK            65536
#define PAIR_BUF_CAP        (1024 * 1024)

static void set_state(cv_client_t *c, cv_client_state_t state)
{
    cv_mutex_lock(c->lock);
    c->state = state;
    cv_cond_broadcast(c->cond);
    cv_mutex_unlock(c->lock);
}

static int stop_requested(cv_client_t *c)
{
    int stop;

    cv_mutex_lock(c->lock);
    stop = c->stop_requested;
    cv_mutex_unlock(c->lock);
    return stop;
}

static void close_pair(cv_pair_t *p)
{
    if (p == NULL) {
        return;
    }
    if (p->req_id != 0) {
    }
    if (p->visitor_fd != CV_SOCK_INVALID) {
        cv_sock_close(p->visitor_fd);
    }
    if (p->data_fd != CV_SOCK_INVALID) {
        cv_sock_close(p->data_fd);
    }
    cv_pair_reset(p);
}

static void close_all_pairs(cv_client_t *c)
{
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        close_pair(&c->pairs[i]);
    }
}

static void close_control(cv_client_t *c)
{
    if (c->control_fd != CV_SOCK_INVALID) {
        cv_sock_close(c->control_fd);
        c->control_fd = CV_SOCK_INVALID;
    }
    cv_linebuf_reset(&c->control_lb);
}

static cv_status_t wait_fd(cv_client_t *c, cv_sock_t fd, int for_write,
                           int timeout_ms)
{
    uint64_t deadline = cv_now_ms() + (uint64_t)timeout_ms;

    for (;;) {
        cv_fdset_t set;
        int ready = 0;
        uint64_t now;
        int wait;
        cv_status_t st;

        if (stop_requested(c)) {
            return CV_ERR_CLOSED;
        }
        now = cv_now_ms();
        if (now >= deadline) {
            return CV_ERR_TIMEOUT;
        }
        wait = (int)(deadline - now);
        if (wait > 200) {
            wait = 200;
        }
        cv_fdset_zero(&set);
        if (cv_fdset_add(&set, fd) != CV_OK) {
            return CV_ERR_INVALID;
        }
        st = for_write
                 ? cv_select(NULL, &set, NULL, wait, &ready)
                 : cv_select(&set, NULL, NULL, wait, &ready);
        if (st == CV_ERR_INTR) {
            continue;
        }
        if (st != CV_OK) {
            return st;
        }
        if (ready > 0) {
            return CV_OK;
        }
    }
}

static cv_status_t connect_tcp(cv_client_t *c, const char *host, uint16_t port,
                               int timeout_ms, cv_sock_t *out)
{
    cv_sock_t fd = CV_SOCK_INVALID;
    cv_status_t st;

    if (cv_sock_open(&fd) != CV_OK) {
        return CV_ERR_IO;
    }
    if (cv_sock_set_nonblock(fd) != CV_OK) {
        cv_sock_close(fd);
        return CV_ERR_IO;
    }
    st = cv_sock_connect(fd, host, port);
    if (st == CV_ERR_INPROGRESS) {
        st = wait_fd(c, fd, 1, timeout_ms);
        if (st == CV_OK) {
            st = cv_sock_connect_done(fd);
        }
    }
    if (st != CV_OK) {
        cv_sock_close(fd);
        return st;
    }
    *out = fd;
    return CV_OK;
}

static cv_status_t send_all(cv_client_t *c, cv_sock_t fd,
                            const char *buf, size_t len, int timeout_ms)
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
            uint64_t now = cv_now_ms();
            if (now >= deadline) {
                return CV_ERR_TIMEOUT;
            }
            st = wait_fd(c, fd, 1, (int)(deadline - now));
            if (st != CV_OK) {
                return st;
            }
            continue;
        }
        return st;
    }
    return CV_OK;
}

static cv_status_t read_line(cv_client_t *c, cv_sock_t fd, cv_linebuf_t *lb,
                             char **line, size_t *line_len, int timeout_ms)
{
    uint64_t deadline = cv_now_ms() + (uint64_t)timeout_ms;

    for (;;) {
        char ch;
        size_t n = 0;
        size_t used = 0;
        cv_status_t st;
        cv_line_result_t r;

        st = wait_fd(c, fd, 0, (int)(deadline > cv_now_ms()
                                         ? deadline - cv_now_ms()
                                         : 0));
        if (st != CV_OK) {
            return st;
        }
        st = cv_sock_recv(fd, &ch, 1, &n);
        if (st == CV_ERR_WOULDBLOCK || st == CV_ERR_INTR) {
            continue;
        }
        if (st != CV_OK) {
            return st;
        }
        (void)n;
        r = cv_linebuf_feed(lb, &ch, 1, &used, line, line_len);
        if (r == CV_LINE_COMPLETE) {
            return CV_OK;
        }
        if (r == CV_LINE_TOO_LONG) {
            return CV_ERR_INVALID;
        }
        if (cv_now_ms() >= deadline) {
            return CV_ERR_TIMEOUT;
        }
    }
}

static int parse_u16(const char *s, uint16_t *out)
{
    char *end = NULL;
    unsigned long v;

    if (s == NULL || out == NULL) {
        return 0;
    }
    v = strtoul(s, &end, 10);
    if (end == s || *end != '\0' || v == 0 || v > 65535ul) {
        return 0;
    }
    *out = (uint16_t)v;
    return 1;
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

static cv_status_t send_rej(cv_client_t *c, uint32_t id, const char *code)
{
    char line[64];
    int n = snprintf(line, sizeof(line), "REJ %u %s\n", id, code);

    if (n < 0 || (size_t)n >= sizeof(line)) {
        return CV_ERR_INVALID;
    }
    return send_all(c, c->control_fd, line, (size_t)n, 1000);
}

static int find_free_pair(cv_client_t *c)
{
    size_t i;

    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        if (c->pairs[i].state == CV_PAIR_EMPTY ||
            c->pairs[i].state == CV_PAIR_CLOSED) {
            return (int)i;
        }
    }
    return -1;
}

static int handle_req(cv_client_t *c, uint32_t id)
{
    int slot = find_free_pair(c);
    cv_pair_t *p;
    cv_linebuf_t lb;
    char *line = NULL;
    size_t line_len = 0;
    cv_msg_t msg;
    cv_status_t st;
    char pull[96];
    int n;

    if (slot < 0) {
        return send_rej(c, id, "BUSY") == CV_OK ? 0 : -1;
    }
    p = &c->pairs[slot];
    cv_pair_reset(p);
    p->req_id = id;
    p->state = CV_PAIR_PENDING;
    p->created_ms = cv_now_ms();
    p->to_visitor = cv_buf_new(PAIR_BUF_CAP);
    p->to_data = cv_buf_new(PAIR_BUF_CAP);
    if (p->to_visitor == NULL || p->to_data == NULL) {
        close_pair(p);
        return send_rej(c, id, "LOCAL_FAIL") == CV_OK ? 0 : -1;
    }

    st = connect_tcp(c, c->local_host, c->local_port,
                     PAIR_TIMEOUT_MS, &p->visitor_fd);
    if (st != CV_OK) {
        close_pair(p);
        return send_rej(c, id, "LOCAL_FAIL") == CV_OK ? 0 : -1;
    }

    st = connect_tcp(c, c->server_addr, c->data_port,
                     PAIR_TIMEOUT_MS, &p->data_fd);
    if (st != CV_OK) {
        close_pair(p);
        return send_rej(c, id, "LOCAL_FAIL") == CV_OK ? 0 : -1;
    }

    n = snprintf(pull, sizeof(pull), "PULL %s %u\n", c->token, id);
    if (n < 0 || (size_t)n >= sizeof(pull) ||
        send_all(c, p->data_fd, pull, (size_t)n, 1000) != CV_OK) {
        close_pair(p);
        return send_rej(c, id, "LOCAL_FAIL") == CV_OK ? 0 : -1;
    }

    cv_linebuf_reset(&lb);
    st = read_line(c, p->data_fd, &lb, &line, &line_len, PAIR_TIMEOUT_MS);
    if (st != CV_OK || cv_proto_parse(line, &msg) != CV_OK ||
        msg.type != CV_MSG_PAIRED || msg.argc != 1) {
        close_pair(p);
        return 0;
    }
    {
        uint32_t paired = 0;
        if (!parse_u32(msg.arg[0], &paired) || paired != id) {
            close_pair(p);
            return 0;
        }
    }
    p->state = CV_PAIR_PAIRED;
    p->visitor_eof = 0;
    p->data_eof = 0;
    return 0;
}

static cv_status_t handle_control_line(cv_client_t *c, char *line)
{
    cv_msg_t msg;
    uint32_t id;

    if (cv_proto_parse(line, &msg) != CV_OK) {
        return CV_ERR_INVALID;
    }
    switch (msg.type) {
    case CV_MSG_REQ:
        if (!parse_u32(msg.arg[0], &id)) {
            return CV_ERR_INVALID;
        }
        if (handle_req(c, id) != 0) {
            return CV_ERR_IO;
        }
        return CV_OK;
    case CV_MSG_BEAT_ACK:
        c->last_ack_ms = cv_now_ms();
        return CV_OK;
    case CV_MSG_ERR:
    case CV_MSG_BYE:
        return CV_ERR_CLOSED;
    default:
        return CV_ERR_INVALID;
    }
}

static void pair_io(cv_client_t *c, cv_pair_t *p, int visitor_read,
                    int data_read, int visitor_write, int data_write)
{
    char tmp[IO_CHUNK];

    (void)c;

    if (visitor_read) {
        size_t n = 0;
        cv_status_t st = cv_sock_recv(p->visitor_fd, tmp, sizeof(tmp), &n);
        if (st == CV_OK) {
            if (cv_buf_append(p->to_data, tmp, n) != CV_OK) {
                close_pair(p);
                return;
            }
        } else if (st == CV_ERR_CLOSED) {
            p->visitor_eof = 1;
        } else if (st != CV_ERR_WOULDBLOCK && st != CV_ERR_INTR) {
            close_pair(p);
            return;
        }
    }
    if (data_read) {
        size_t n = 0;
        cv_status_t st = cv_sock_recv(p->data_fd, tmp, sizeof(tmp), &n);
        if (st == CV_OK) {
            if (cv_buf_append(p->to_visitor, tmp, n) != CV_OK) {
                close_pair(p);
                return;
            }
        } else if (st == CV_ERR_CLOSED) {
            p->data_eof = 1;
        } else if (st != CV_ERR_WOULDBLOCK && st != CV_ERR_INTR) {
            close_pair(p);
            return;
        }
    }
    if (visitor_write && cv_buf_len(p->to_visitor) > 0) {
        char out[IO_CHUNK];
        size_t n = cv_buf_peek(p->to_visitor, out, sizeof(out));
        size_t sent = 0;
        cv_status_t st = cv_sock_send(p->visitor_fd, out, n, &sent);
        if (st == CV_OK) {
            cv_buf_consume(p->to_visitor, sent);
        } else if (st == CV_ERR_CLOSED) {
            close_pair(p);
            return;
        } else if (st != CV_ERR_WOULDBLOCK && st != CV_ERR_INTR) {
            close_pair(p);
            return;
        }
    }
    if (data_write && cv_buf_len(p->to_data) > 0) {
        char out[IO_CHUNK];
        size_t n = cv_buf_peek(p->to_data, out, sizeof(out));
        size_t sent = 0;
        cv_status_t st = cv_sock_send(p->data_fd, out, n, &sent);
        if (st == CV_OK) {
            cv_buf_consume(p->to_data, sent);
        } else if (st == CV_ERR_CLOSED) {
            close_pair(p);
            return;
        } else if (st != CV_ERR_WOULDBLOCK && st != CV_ERR_INTR) {
            close_pair(p);
            return;
        }
    }
    if (p->visitor_eof && cv_buf_len(p->to_data) == 0) {
        cv_sock_shutdown(p->data_fd);
    }
    if (p->data_eof && cv_buf_len(p->to_visitor) == 0) {
        cv_sock_shutdown(p->visitor_fd);
    }
    if (p->visitor_eof && p->data_eof &&
        cv_buf_len(p->to_visitor) == 0 && cv_buf_len(p->to_data) == 0) {
        close_pair(p);
    }
}

static cv_status_t client_session_loop(cv_client_t *c)
{
    c->last_beat_ms = cv_now_ms();
    c->last_ack_ms = c->last_beat_ms;

    for (;;) {
        cv_fdset_t r, w;
        int ready = 0;
        uint64_t now;
        int wait = 200;
        cv_status_t st;
        size_t i;

        if (stop_requested(c)) {
            return CV_ERR_CLOSED;
        }
        now = cv_now_ms();
        if (now - c->last_beat_ms >= HEARTBEAT_MS) {
            char beat[96];
            int n = snprintf(beat, sizeof(beat), "BEAT %s %llu\n",
                             c->token, (unsigned long long)now);
            if (n < 0 || send_all(c, c->control_fd, beat, (size_t)n, 1000)
                            != CV_OK) {
                return CV_ERR_IO;
            }
            c->last_beat_ms = now;
        }
        if (now - c->last_ack_ms >= ACK_TIMEOUT_MS) {
            return CV_ERR_TIMEOUT;
        }

        cv_fdset_zero(&r);
        cv_fdset_zero(&w);
        if (cv_fdset_add(&r, c->control_fd) != CV_OK) {
            return CV_ERR_INVALID;
        }
        for (i = 0; i < CV_MAX_PAIRS; ++i) {
            cv_pair_t *p = &c->pairs[i];
            if (p->state != CV_PAIR_PAIRED && p->state != CV_PAIR_CLOSING) {
                continue;
            }
            if (!p->visitor_eof &&
                cv_buf_space(p->to_data) >= IO_CHUNK) {
                cv_fdset_add(&r, p->visitor_fd);
            }
            if (!p->data_eof &&
                cv_buf_space(p->to_visitor) >= IO_CHUNK) {
                cv_fdset_add(&r, p->data_fd);
            }
            if (cv_buf_len(p->to_visitor) > 0) {
                cv_fdset_add(&w, p->visitor_fd);
            }
            if (cv_buf_len(p->to_data) > 0) {
                cv_fdset_add(&w, p->data_fd);
            }
        }
        st = cv_select(&r, &w, NULL, wait, &ready);
        if (st == CV_ERR_INTR) {
            continue;
        }
        if (st != CV_OK) {
            return st;
        }
        if (ready == 0) {
            continue;
        }

        if (cv_fdset_has(&r, c->control_fd)) {
            char tmp[1024];
            size_t n = 0;
            cv_status_t rs = cv_sock_recv(c->control_fd, tmp, sizeof(tmp), &n);
            if (rs == CV_ERR_CLOSED) {
                return CV_ERR_CLOSED;
            }
            if (rs == CV_OK) {
                size_t off = 0;
                while (off < n) {
                    size_t used = 0;
                    char *line = NULL;
                    size_t line_len = 0;
                    cv_line_result_t lr = cv_linebuf_feed(
                        &c->control_lb, tmp + off, n - off,
                        &used, &line, &line_len);
                    off += used;
                    if (lr == CV_LINE_COMPLETE) {
                        st = handle_control_line(c, line);
                        if (st != CV_OK) {
                            CV_LOG_WARN("client", "control protocol error");
                            return st;
                        }
                    } else if (lr == CV_LINE_TOO_LONG) {
                        return CV_ERR_INVALID;
                    } else {
                        break;
                    }
                }
            } else if (rs != CV_ERR_WOULDBLOCK && rs != CV_ERR_INTR) {
                return rs;
            }
        }

        for (i = 0; i < CV_MAX_PAIRS; ++i) {
            cv_pair_t *p = &c->pairs[i];
            int vr, dr, vw, dw;
            if (p->state != CV_PAIR_PAIRED && p->state != CV_PAIR_CLOSING) {
                continue;
            }
            vr = cv_fdset_has(&r, p->visitor_fd);
            dr = cv_fdset_has(&r, p->data_fd);
            vw = cv_fdset_has(&w, p->visitor_fd);
            dw = cv_fdset_has(&w, p->data_fd);
            if (vr || dr || vw || dw) {
                pair_io(c, p, vr, dr, vw, dw);
            }
        }
    }
}

static cv_status_t client_handshake(cv_client_t *c)
{
    char auth[256];
    char *line = NULL;
    size_t line_len = 0;
    cv_msg_t msg;
    cv_status_t st;
    int n;

    close_control(c);
    cv_linebuf_reset(&c->control_lb);
    st = connect_tcp(c, c->server_addr, c->server_port,
                     CONNECT_TIMEOUT_MS, &c->control_fd);
    if (st != CV_OK) {
        return st;
    }
    set_state(c, CV_CLIENT_AUTHENTICATING);

    n = snprintf(auth, sizeof(auth), "AUTH %s %s\n",
                 c->client_id, c->password);
    if (n < 0 || (size_t)n >= sizeof(auth)) {
        return CV_ERR_INVALID;
    }
    if (send_all(c, c->control_fd, auth, (size_t)n, 1000) != CV_OK) {
        return CV_ERR_IO;
    }
    st = read_line(c, c->control_fd, &c->control_lb,
                   &line, &line_len, AUTH_TIMEOUT_MS);
    if (st != CV_OK) {
        return st;
    }
    if (cv_proto_parse(line, &msg) != CV_OK) {
        return CV_ERR_INVALID;
    }
    if (msg.type == CV_MSG_AUTH_ERR) {
        if (strcmp(msg.arg[0], "BAD_PASSWORD") == 0 ||
            strcmp(msg.arg[0], "UNKNOWN_CLIENT") == 0) {
            c->auth_failures++;
            if (c->auth_failures >= 3) {
                c->fatal_status = CV_ERR_AUTH;
                set_state(c, CV_CLIENT_FATAL);
                if (c->on_error != NULL) {
                    c->on_error(c->user, CV_ERR_AUTH,
                                "authentication failed 3 times");
                }
            }
            return CV_ERR_AUTH;
        }
        return CV_ERR_IO;
    }
    if (msg.type != CV_MSG_AUTH_OK || msg.argc != 3 ||
        !parse_u16(msg.arg[0], &c->public_port) ||
        !parse_u16(msg.arg[1], &c->data_port) ||
        strlen(msg.arg[2]) != CV_TOKEN_HEX) {
        return CV_ERR_INVALID;
    }
    strcpy(c->token, msg.arg[2]);
    c->backoff_ms = c->reconnect_min_ms;
    c->auth_failures = 0;
    c->entry.host = c->entry_host;
    c->entry.port = c->public_port;
    set_state(c, CV_CLIENT_READY);
    if (c->on_ready != NULL) {
        c->on_ready(c->user, &c->entry);
    }
    return CV_OK;
}

static uint32_t next_backoff(cv_client_t *c)
{
    uint32_t base = c->backoff_ms;
    unsigned char rnd = 0;
    uint32_t pct = 100;
    uint32_t delay;

    if (base < c->reconnect_min_ms) {
        base = c->reconnect_min_ms;
    }
    if (cv_random_bytes(&rnd, 1) == CV_OK) {
        pct = 80u + (uint32_t)(rnd % 41u);
    }
    delay = base * pct / 100u;
    c->backoff_ms = base >= c->reconnect_max_ms / 2u
                        ? c->reconnect_max_ms
                        : base * 2u;
    if (c->backoff_ms < c->reconnect_min_ms) {
        c->backoff_ms = c->reconnect_min_ms;
    }
    return delay;
}

static void wait_backoff(cv_client_t *c, uint32_t delay_ms)
{
    while (delay_ms > 0 && !stop_requested(c)) {
        unsigned step = delay_ms > 50u ? 50u : delay_ms;
        cv_sleep_ms(step);
        delay_ms -= step;
    }
}

static void *client_worker(void *arg)
{
    cv_client_t *c = (cv_client_t *)arg;

    for (;;) {
        cv_status_t st;

        if (stop_requested(c)) {
            break;
        }
        set_state(c, CV_CLIENT_CONNECTING);
        st = client_handshake(c);
        if (st == CV_OK) {
            st = client_session_loop(c);
        }
        close_control(c);
        close_all_pairs(c);
        if (stop_requested(c)) {
            break;
        }
        if (c->fatal_status != CV_OK) {
            break;
        }
        set_state(c, CV_CLIENT_BACKOFF);
        wait_backoff(c, next_backoff(c));
    }

    close_control(c);
    close_all_pairs(c);
    if (c->on_stopped != NULL) {
        c->on_stopped(c->user);
    }
    set_state(c, CV_CLIENT_STOPPED);
    return NULL;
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
    size_t i;
    size_t n;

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
    size_t i;
    size_t n;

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

cv_status_t cv_client_start(const cv_client_config_t *cfg, cv_client_t **out)
{
    cv_client_t *c;
    cv_status_t st;

    if (cfg == NULL || out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    if (cfg->server_addr == NULL || cfg->client_id == NULL ||
        cfg->password == NULL || cfg->server_port == 0 ||
        !valid_client_id(cfg->client_id) ||
        !valid_password(cfg->password)) {
        return CV_ERR_INVALID;
    }
    c = (cv_client_t *)calloc(1, sizeof(*c));
    if (c == NULL) {
        return CV_ERR_NOMEM;
    }
    if (copy_str(c->server_addr, sizeof(c->server_addr), cfg->server_addr)
            != CV_OK ||
        copy_str(c->client_id, sizeof(c->client_id), cfg->client_id) != CV_OK ||
        copy_str(c->password, sizeof(c->password), cfg->password) != CV_OK) {
        free(c);
        return CV_ERR_INVALID;
    }
    if (cfg->local_host != NULL) {
        if (copy_str(c->local_host, sizeof(c->local_host), cfg->local_host)
                != CV_OK) {
            free(c);
            return CV_ERR_INVALID;
        }
    } else {
        strcpy(c->local_host, "127.0.0.1");
    }
    c->server_port = cfg->server_port;
    c->local_port = cfg->local_port != 0 ? cfg->local_port : 80;
    c->reconnect_min_ms = cfg->reconnect_min_ms != 0
                              ? cfg->reconnect_min_ms : 1000;
    c->reconnect_max_ms = cfg->reconnect_max_ms != 0
                              ? cfg->reconnect_max_ms : 30000;
    if (c->reconnect_max_ms < c->reconnect_min_ms) {
        c->reconnect_max_ms = c->reconnect_min_ms;
    }
    c->backoff_ms = c->reconnect_min_ms;
    c->on_ready = cfg->on_ready;
    c->on_error = cfg->on_error;
    c->on_stopped = cfg->on_stopped;
    c->user = cfg->user;
    c->control_fd = CV_SOCK_INVALID;
    if (copy_str(c->entry_host, sizeof(c->entry_host), c->server_addr) != CV_OK) {
        free(c);
        return CV_ERR_INVALID;
    }
    cv_linebuf_reset(&c->control_lb);
    {
        size_t i;
        for (i = 0; i < CV_MAX_PAIRS; ++i) {
            cv_pair_reset(&c->pairs[i]);
        }
    }
    if (cv_mutex_init(&c->lock) != CV_OK ||
        cv_cond_init(&c->cond) != CV_OK) {
        if (c->lock != NULL) {
            cv_mutex_destroy(c->lock);
        }
        if (c->cond != NULL) {
            cv_cond_destroy(c->cond);
        }
        free(c);
        return CV_ERR_NOMEM;
    }
    c->state = CV_CLIENT_CONNECTING;
    st = cv_thread_start(&c->thread, client_worker, c, 256 * 1024);
    if (st != CV_OK) {
        cv_mutex_destroy(c->lock);
        cv_cond_destroy(c->cond);
        free(c);
        return st;
    }
    *out = c;
    return CV_OK;
}

cv_status_t cv_client_wait(cv_client_t *c, int timeout_ms)
{
    uint64_t deadline;
    cv_status_t status;

    if (c == NULL) {
        return CV_ERR_INVALID;
    }
    deadline = timeout_ms < 0 ? 0 : cv_now_ms() + (uint64_t)timeout_ms;
    cv_mutex_lock(c->lock);
    while (c->state != CV_CLIENT_STOPPED) {
        int wait;

        if (timeout_ms < 0) {
            wait = -1;
        } else {
            uint64_t now = cv_now_ms();
            if (now >= deadline) {
                cv_mutex_unlock(c->lock);
                return CV_ERR_TIMEOUT;
            }
            wait = (int)(deadline - now);
        }
        if (cv_cond_wait(c->cond, c->lock, wait) == CV_ERR_TIMEOUT) {
            cv_mutex_unlock(c->lock);
            return CV_ERR_TIMEOUT;
        }
    }
    status = c->fatal_status;
    cv_mutex_unlock(c->lock);
    return status == CV_OK ? CV_OK : status;
}

cv_client_state_t cv_client_state(const cv_client_t *c)
{
    cv_client_state_t state;

    if (c == NULL) {
        return CV_CLIENT_STOPPED;
    }
    cv_mutex_lock((cv_mutex_t *)c->lock);
    state = c->state;
    cv_mutex_unlock((cv_mutex_t *)c->lock);
    return state;
}

void cv_client_request_stop(cv_client_t *c)
{
    if (c == NULL) {
        return;
    }
    cv_mutex_lock(c->lock);
    c->stop_requested = 1;
    cv_cond_broadcast(c->cond);
    cv_mutex_unlock(c->lock);
}

cv_status_t cv_client_destroy(cv_client_t *c)
{
    size_t i;

    if (c == NULL) {
        return CV_ERR_INVALID;
    }
    cv_mutex_lock(c->lock);
    if (c->state != CV_CLIENT_STOPPED) {
        cv_mutex_unlock(c->lock);
        return CV_ERR_STATE;
    }
    cv_mutex_unlock(c->lock);
    if (c->thread != NULL) {
        cv_thread_join(c->thread);
        c->thread = NULL;
    }
    close_control(c);
    for (i = 0; i < CV_MAX_PAIRS; ++i) {
        close_pair(&c->pairs[i]);
    }
    memset(c->password, 0, sizeof(c->password));
    cv_mutex_destroy(c->lock);
    cv_cond_destroy(c->cond);
    free(c);
    return CV_OK;
}
