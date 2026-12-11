#include "culvert/platform.h"

#include <bcrypt.h>
#include <process.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ws2tcpip.h>

cv_status_t cv_plat_init(void)
{
    WSADATA data;

    if (WSAStartup(MAKEWORD(2, 2), &data) != 0) {
        return CV_ERR_IO;
    }
    return CV_OK;
}

void cv_plat_fini(void)
{
    WSACleanup();
}

uint64_t cv_now_ms(void)
{
    return (uint64_t)GetTickCount64();
}

void cv_sleep_ms(unsigned ms)
{
    Sleep((DWORD)ms);
}

cv_status_t cv_random_bytes(void *buf, size_t len)
{
    if (buf == NULL) {
        return CV_ERR_INVALID;
    }
    if (BCryptGenRandom(NULL, (PUCHAR)buf, (ULONG)len,
                        BCRYPT_USE_SYSTEM_PREFERRED_RNG) != 0) {
        return CV_ERR_IO;
    }
    return CV_OK;
}

void cv_console_init(void)
{
    SetConsoleOutputCP(CP_UTF8);
}

static int is_sep(char c)
{
    return c == '/' || c == '\\';
}

int cv_path_is_abs(const char *path)
{
    if (path == NULL) {
        return 0;
    }
    if (is_sep(path[0])) {
        return 1;
    }
    return path[0] != '\0' && path[1] == ':' && is_sep(path[2]);
}

cv_status_t cv_path_dir(const char *path, char *out, size_t cap)
{
    const char *slash = NULL;
    const char *p;
    size_t n;

    if (path == NULL || out == NULL || cap == 0) {
        return CV_ERR_INVALID;
    }
    for (p = path; *p != '\0'; ++p) {
        if (is_sep(*p)) {
            slash = p;
        }
    }
    if (slash == NULL) {
        if (cap < 2) {
            return CV_ERR_INVALID;
        }
        out[0] = '.';
        out[1] = '\0';
        return CV_OK;
    }
    n = (size_t)(slash - path);
    if (n == 0) {
        n = 1;
    }
    if (n + 1 > cap) {
        return CV_ERR_INVALID;
    }
    memcpy(out, path, n);
    out[n] = '\0';
    return CV_OK;
}

cv_status_t cv_path_join(const char *base, const char *rel,
                         char *out, size_t cap)
{
    int n;

    if (base == NULL || rel == NULL || out == NULL || cap == 0) {
        return CV_ERR_INVALID;
    }
    if (cv_path_is_abs(rel)) {
        n = snprintf(out, cap, "%s", rel);
    } else {
        n = snprintf(out, cap, "%s\\%s", base, rel);
    }
    if (n < 0 || (size_t)n >= cap) {
        return CV_ERR_INVALID;
    }
    return CV_OK;
}

struct cv_thread {
    HANDLE handle;
};

typedef struct {
    cv_thread_fn fn;
    void        *arg;
} win_thread_ctx;

static unsigned __stdcall win_thread_entry(void *p)
{
    win_thread_ctx *ctx = (win_thread_ctx *)p;
    void *ret = ctx->fn(ctx->arg);
    free(ctx);
    return (unsigned)(uintptr_t)ret;
}

cv_status_t cv_thread_start(cv_thread_t **out, cv_thread_fn fn,
                            void *arg, size_t stack_size)
{
    cv_thread_t *t;
    win_thread_ctx *ctx;
    uintptr_t handle;
    unsigned tid = 0;

    if (out == NULL || fn == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    t = (cv_thread_t *)calloc(1, sizeof(*t));
    ctx = (win_thread_ctx *)calloc(1, sizeof(*ctx));
    if (t == NULL || ctx == NULL) {
        free(t);
        free(ctx);
        return CV_ERR_NOMEM;
    }
    ctx->fn = fn;
    ctx->arg = arg;
    handle = _beginthreadex(NULL, (unsigned)stack_size,
                            win_thread_entry, ctx, 0, &tid);
    if (handle == 0) {
        free(t);
        free(ctx);
        return CV_ERR_IO;
    }
    t->handle = (HANDLE)handle;
    *out = t;
    return CV_OK;
}

cv_status_t cv_thread_join(cv_thread_t *t)
{
    if (t == NULL) {
        return CV_ERR_INVALID;
    }
    WaitForSingleObject(t->handle, INFINITE);
    CloseHandle(t->handle);
    free(t);
    return CV_OK;
}

cv_status_t cv_thread_detach(cv_thread_t *t)
{
    if (t == NULL) {
        return CV_ERR_INVALID;
    }
    CloseHandle(t->handle);
    free(t);
    return CV_OK;
}

cv_status_t cv_mutex_init(cv_mutex_t **out)
{
    cv_mutex_t *m;

    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    m = (cv_mutex_t *)calloc(1, sizeof(*m));
    if (m == NULL) {
        return CV_ERR_NOMEM;
    }
    InitializeCriticalSection(m);
    *out = m;
    return CV_OK;
}

void cv_mutex_destroy(cv_mutex_t *m)
{
    if (m != NULL) {
        DeleteCriticalSection(m);
        free(m);
    }
}

void cv_mutex_lock(cv_mutex_t *m)
{
    if (m != NULL) {
        EnterCriticalSection(m);
    }
}

void cv_mutex_unlock(cv_mutex_t *m)
{
    if (m != NULL) {
        LeaveCriticalSection(m);
    }
}

cv_status_t cv_cond_init(cv_cond_t **out)
{
    cv_cond_t *c;

    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    c = (cv_cond_t *)calloc(1, sizeof(*c));
    if (c == NULL) {
        return CV_ERR_NOMEM;
    }
    InitializeConditionVariable(c);
    *out = c;
    return CV_OK;
}

void cv_cond_destroy(cv_cond_t *c)
{
    if (c != NULL) {
        free(c);
    }
}

cv_status_t cv_cond_wait(cv_cond_t *c, cv_mutex_t *m, int timeout_ms)
{
    DWORD timeout;
    BOOL ok;

    if (c == NULL || m == NULL) {
        return CV_ERR_INVALID;
    }
    timeout = timeout_ms < 0 ? INFINITE : (DWORD)timeout_ms;
    ok = SleepConditionVariableCS(c, m, timeout);
    if (!ok) {
        return GetLastError() == ERROR_TIMEOUT ? CV_ERR_TIMEOUT : CV_ERR_IO;
    }
    return CV_OK;
}

void cv_cond_signal(cv_cond_t *c)
{
    if (c != NULL) {
        WakeConditionVariable(c);
    }
}

void cv_cond_broadcast(cv_cond_t *c)
{
    if (c != NULL) {
        WakeAllConditionVariable(c);
    }
}

static int parse_addr(const char *addr, struct in_addr *out)
{
    if (addr == NULL || addr[0] == '\0' || strcmp(addr, "0.0.0.0") == 0) {
        out->s_addr = htonl(INADDR_ANY);
        return 1;
    }
    if (strcmp(addr, "localhost") == 0) {
        out->s_addr = htonl(INADDR_LOOPBACK);
        return 1;
    }
    return InetPtonA(AF_INET, addr, &out->s_addr) == 1;
}

cv_status_t cv_sock_open(cv_sock_t *out)
{
    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    return *out == INVALID_SOCKET ? CV_ERR_IO : CV_OK;
}

void cv_sock_close(cv_sock_t fd)
{
    if (fd != INVALID_SOCKET) {
        closesocket(fd);
    }
}

cv_status_t cv_sock_set_nonblock(cv_sock_t fd)
{
    u_long mode = 1;

    if (fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    return ioctlsocket(fd, FIONBIO, &mode) == 0 ? CV_OK : CV_ERR_IO;
}

cv_status_t cv_sock_bind_listen(cv_sock_t fd, const char *addr,
                                uint16_t port, uint16_t *actual_port)
{
    struct sockaddr_in sa;
    int slen = sizeof(sa);
    int one = 1;

    if (fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (!parse_addr(addr, &sa.sin_addr)) {
        return CV_ERR_INVALID;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, (const char *)&one, sizeof(one));
    if (bind(fd, (struct sockaddr *)&sa, sizeof(sa)) != 0) {
        return CV_ERR_IO;
    }
    if (listen(fd, SOMAXCONN) != 0) {
        return CV_ERR_IO;
    }
    if (actual_port != NULL) {
        if (getsockname(fd, (struct sockaddr *)&sa, &slen) != 0) {
            return CV_ERR_IO;
        }
        *actual_port = ntohs(sa.sin_port);
    }
    return CV_OK;
}

cv_status_t cv_sock_connect(cv_sock_t fd, const char *addr, uint16_t port)
{
    struct sockaddr_in sa;
    int rc;

    if (fd == INVALID_SOCKET || addr == NULL || port == 0) {
        return CV_ERR_INVALID;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (!parse_addr(addr, &sa.sin_addr)) {
        return CV_ERR_INVALID;
    }
    rc = connect(fd, (struct sockaddr *)&sa, sizeof(sa));
    if (rc == 0) {
        return CV_OK;
    }
    if (WSAGetLastError() == WSAEWOULDBLOCK ||
        WSAGetLastError() == WSAEINPROGRESS) {
        return CV_ERR_INPROGRESS;
    }
    return CV_ERR_IO;
}

cv_status_t cv_sock_connect_done(cv_sock_t fd)
{
    fd_set wr;
    struct timeval tv;
    int err = 0;
    int len = sizeof(err);
    int rc;

    if (fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    FD_ZERO(&wr);
    FD_SET(fd, &wr);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    rc = select(0, NULL, &wr, NULL, &tv);
    if (rc == 0) {
        return CV_ERR_INPROGRESS;
    }
    if (rc == SOCKET_ERROR) {
        return WSAGetLastError() == WSAEINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, (char *)&err, &len) != 0) {
        return CV_ERR_IO;
    }
    return err == 0 ? CV_OK : CV_ERR_IO;
}

cv_status_t cv_sock_accept(cv_sock_t lfd, cv_sock_t *out,
                           char *peer, size_t peer_cap)
{
    struct sockaddr_in sa;
    int slen = sizeof(sa);
    cv_sock_t fd;

    if (lfd == INVALID_SOCKET || out == NULL) {
        return CV_ERR_INVALID;
    }
    fd = accept(lfd, (struct sockaddr *)&sa, &slen);
    if (fd == INVALID_SOCKET) {
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return err == WSAEINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    if (cv_sock_set_nonblock(fd) != CV_OK) {
        closesocket(fd);
        return CV_ERR_IO;
    }
    if (peer != NULL && peer_cap > 0) {
        if (InetNtopA(AF_INET, &sa.sin_addr, peer, (DWORD)peer_cap) == NULL) {
            peer[0] = '\0';
        }
    }
    *out = fd;
    return CV_OK;
}

cv_status_t cv_sock_recv(cv_sock_t fd, void *buf, size_t cap, size_t *n)
{
    int rc;

    if (fd == INVALID_SOCKET || (buf == NULL && cap != 0) || n == NULL) {
        return CV_ERR_INVALID;
    }
    rc = recv(fd, (char *)buf, (int)cap, 0);
    if (rc == 0) {
        *n = 0;
        return CV_ERR_CLOSED;
    }
    if (rc == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return err == WSAEINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *n = (size_t)rc;
    return CV_OK;
}

cv_status_t cv_sock_send(cv_sock_t fd, const void *buf, size_t len, size_t *n)
{
    int rc;

    if (fd == INVALID_SOCKET || (buf == NULL && len != 0) || n == NULL) {
        return CV_ERR_INVALID;
    }
    rc = send(fd, (const char *)buf, (int)len, 0);
    if (rc == 0) {
        *n = 0;
        return CV_ERR_CLOSED;
    }
    if (rc == SOCKET_ERROR) {
        int err = WSAGetLastError();
        if (err == WSAEWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return err == WSAEINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *n = (size_t)rc;
    return CV_OK;
}

cv_status_t cv_sock_shutdown(cv_sock_t fd)
{
    if (fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    return shutdown(fd, SD_SEND) == 0 ? CV_OK : CV_ERR_IO;
}

void cv_fdset_zero(cv_fdset_t *set)
{
    if (set != NULL) {
        FD_ZERO(&set->set);
        set->maxfd = -1;
    }
}

cv_status_t cv_fdset_add(cv_fdset_t *set, cv_sock_t fd)
{
    if (set == NULL || fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    if (set->set.fd_count >= FD_SETSIZE) {
        return CV_ERR_TOO_MANY;
    }
    FD_SET(fd, &set->set);
    set->maxfd = 0;
    return CV_OK;
}

int cv_fdset_has(const cv_fdset_t *set, cv_sock_t fd)
{
    if (set == NULL || fd == INVALID_SOCKET) {
        return 0;
    }
    return FD_ISSET(fd, &set->set) ? 1 : 0;
}

cv_status_t cv_select(cv_fdset_t *r, cv_fdset_t *w, cv_fdset_t *e,
                      int timeout_ms, int *ready)
{
    struct timeval tv;
    struct timeval *tvp = NULL;
    int rc;

    if (ready == NULL) {
        return CV_ERR_INVALID;
    }
    *ready = 0;
    if (timeout_ms >= 0) {
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        tvp = &tv;
    }
    rc = select(0,
                r != NULL ? &r->set : NULL,
                w != NULL ? &w->set : NULL,
                e != NULL ? &e->set : NULL,
                tvp);
    if (rc == SOCKET_ERROR) {
        return WSAGetLastError() == WSAEINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *ready = rc;
    return CV_OK;
}

struct cv_poller {
    WSAPOLLFD *fds;
    void     **users;
    size_t     count;
    size_t     cap;
};

static int poller_slot(cv_poller_t *p, cv_sock_t fd)
{
    size_t i;

    for (i = 0; i < p->count; ++i) {
        if (p->fds[i].fd == fd) {
            return (int)i;
        }
    }
    return -1;
}

cv_status_t cv_poller_create(cv_poller_t **out)
{
    cv_poller_t *p;

    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    p = (cv_poller_t *)calloc(1, sizeof(*p));
    if (p == NULL) {
        return CV_ERR_NOMEM;
    }
    *out = p;
    return CV_OK;
}

void cv_poller_destroy(cv_poller_t *p)
{
    if (p != NULL) {
        free(p->fds);
        free(p->users);
        free(p);
    }
}

cv_status_t cv_poller_add(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user)
{
    WSAPOLLFD *fds;
    void **users;
    size_t cap;
    short pe = 0;

    if (p == NULL || fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    if (poller_slot(p, fd) >= 0) {
        return CV_ERR_STATE;
    }
    if (events & CV_EV_READ) {
        pe |= POLLIN;
    }
    if (events & CV_EV_WRITE) {
        pe |= POLLOUT;
    }
    if (p->count == p->cap) {
        cap = p->cap == 0 ? 16 : p->cap * 2;
        users = (void **)realloc(p->users, cap * sizeof(*users));
        if (users == NULL) {
            return CV_ERR_NOMEM;
        }
        p->users = users;
        fds = (WSAPOLLFD *)realloc(p->fds, cap * sizeof(*fds));
        if (fds == NULL) {
            return CV_ERR_NOMEM;
        }
        p->fds = fds;
        p->cap = cap;
    }
    memset(&p->fds[p->count], 0, sizeof(p->fds[p->count]));
    p->fds[p->count].fd = fd;
    p->fds[p->count].events = pe;
    p->users[p->count] = user;
    p->count++;
    return CV_OK;
}

cv_status_t cv_poller_mod(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user)
{
    int slot;
    short pe = 0;

    if (p == NULL || fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    slot = poller_slot(p, fd);
    if (slot < 0) {
        return CV_ERR_NOT_FOUND;
    }
    if (events & CV_EV_READ) {
        pe |= POLLIN;
    }
    if (events & CV_EV_WRITE) {
        pe |= POLLOUT;
    }
    p->fds[slot].events = pe;
    p->users[slot] = user;
    return CV_OK;
}

cv_status_t cv_poller_del(cv_poller_t *p, cv_sock_t fd)
{
    int slot;

    if (p == NULL || fd == INVALID_SOCKET) {
        return CV_ERR_INVALID;
    }
    slot = poller_slot(p, fd);
    if (slot < 0) {
        return CV_OK;
    }
    p->count--;
    p->fds[slot] = p->fds[p->count];
    p->users[slot] = p->users[p->count];
    return CV_OK;
}

cv_status_t cv_poller_wait(cv_poller_t *p, cv_poller_event_t *events,
                           size_t max, int timeout_ms, size_t *n)
{
    int rc;
    size_t i;

    if (p == NULL || events == NULL || max == 0 || n == NULL) {
        return CV_ERR_INVALID;
    }
    *n = 0;
    if (p->count == 0) {
        if (timeout_ms > 0) {
            Sleep((DWORD)timeout_ms);
        }
        return CV_OK;
    }
    rc = WSAPoll(p->fds, (ULONG)p->count, timeout_ms);
    if (rc == SOCKET_ERROR) {
        return CV_ERR_IO;
    }
    for (i = 0; i < p->count && *n < max; ++i) {
        SHORT re = p->fds[i].revents;
        if (re == 0) {
            continue;
        }
        events[*n].fd = p->fds[i].fd;
        events[*n].user = p->users[i];
        events[*n].events = 0;
        if (re & POLLIN) {
            events[*n].events |= CV_EV_READ;
        }
        if (re & POLLOUT) {
            events[*n].events |= CV_EV_WRITE;
        }
        if (re & POLLERR) {
            events[*n].events |= CV_EV_ERR;
        }
        if (re & POLLHUP) {
            events[*n].events |= CV_EV_HUP;
        }
        (*n)++;
    }
    return CV_OK;
}
