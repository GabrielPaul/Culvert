#include "culvert/platform.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

cv_status_t cv_plat_init(void)
{
    return CV_OK;
}

void cv_plat_fini(void)
{
}

uint64_t cv_now_ms(void)
{
    struct timespec ts;

    if (clock_gettime(CLOCK_MONOTONIC, &ts) != 0) {
        return 0;
    }
    return (uint64_t)ts.tv_sec * 1000u + (uint64_t)ts.tv_nsec / 1000000u;
}

void cv_sleep_ms(unsigned ms)
{
    struct timespec ts;

    ts.tv_sec = (time_t)(ms / 1000u);
    ts.tv_nsec = (long)(ms % 1000u) * 1000000L;
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR) {
    }
}

cv_status_t cv_random_bytes(void *buf, size_t len)
{
    FILE *fp;
    size_t got;

    if (buf == NULL) {
        return CV_ERR_INVALID;
    }
    fp = fopen("/dev/urandom", "rb");
    if (fp == NULL) {
        return CV_ERR_IO;
    }
    got = fread(buf, 1, len, fp);
    fclose(fp);
    return got == len ? CV_OK : CV_ERR_IO;
}

void cv_console_init(void)
{
}

int cv_path_is_abs(const char *path)
{
    return path != NULL && path[0] == '/';
}

cv_status_t cv_path_dir(const char *path, char *out, size_t cap)
{
    const char *slash;
    size_t n;

    if (path == NULL || out == NULL || cap == 0) {
        return CV_ERR_INVALID;
    }
    slash = strrchr(path, '/');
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
        n = snprintf(out, cap, "%s/%s", base, rel);
    }
    if (n < 0 || (size_t)n >= cap) {
        return CV_ERR_INVALID;
    }
    return CV_OK;
}

struct cv_thread {
    pthread_t tid;
};

cv_status_t cv_thread_start(cv_thread_t **out, cv_thread_fn fn,
                            void *arg, size_t stack_size)
{
    cv_thread_t *t;
    pthread_attr_t attr;
    int rc;

    if (out == NULL || fn == NULL) {
        return CV_ERR_INVALID;
    }
    *out = NULL;
    t = (cv_thread_t *)calloc(1, sizeof(*t));
    if (t == NULL) {
        return CV_ERR_NOMEM;
    }
    pthread_attr_init(&attr);
    if (stack_size != 0) {
        pthread_attr_setstacksize(&attr, stack_size);
    }
    rc = pthread_create(&t->tid, &attr, fn, arg);
    pthread_attr_destroy(&attr);
    if (rc != 0) {
        free(t);
        return CV_ERR_IO;
    }
    *out = t;
    return CV_OK;
}

cv_status_t cv_thread_join(cv_thread_t *t)
{
    if (t == NULL) {
        return CV_ERR_INVALID;
    }
    if (pthread_join(t->tid, NULL) != 0) {
        return CV_ERR_IO;
    }
    free(t);
    return CV_OK;
}

cv_status_t cv_thread_detach(cv_thread_t *t)
{
    if (t == NULL) {
        return CV_ERR_INVALID;
    }
    if (pthread_detach(t->tid) != 0) {
        return CV_ERR_IO;
    }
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
    if (pthread_mutex_init(m, NULL) != 0) {
        free(m);
        return CV_ERR_IO;
    }
    *out = m;
    return CV_OK;
}

void cv_mutex_destroy(cv_mutex_t *m)
{
    if (m != NULL) {
        pthread_mutex_destroy(m);
        free(m);
    }
}

void cv_mutex_lock(cv_mutex_t *m)
{
    if (m != NULL) {
        pthread_mutex_lock(m);
    }
}

void cv_mutex_unlock(cv_mutex_t *m)
{
    if (m != NULL) {
        pthread_mutex_unlock(m);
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
    if (pthread_cond_init(c, NULL) != 0) {
        free(c);
        return CV_ERR_IO;
    }
    *out = c;
    return CV_OK;
}

void cv_cond_destroy(cv_cond_t *c)
{
    if (c != NULL) {
        pthread_cond_destroy(c);
        free(c);
    }
}

cv_status_t cv_cond_wait(cv_cond_t *c, cv_mutex_t *m, int timeout_ms)
{
    struct timespec ts;
    int rc;

    if (c == NULL || m == NULL) {
        return CV_ERR_INVALID;
    }
    if (timeout_ms < 0) {
        return pthread_cond_wait(c, m) == 0 ? CV_OK : CV_ERR_IO;
    }
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_sec += timeout_ms / 1000;
    ts.tv_nsec += (long)(timeout_ms % 1000) * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += 1;
        ts.tv_nsec -= 1000000000L;
    }
    rc = pthread_cond_timedwait(c, m, &ts);
    if (rc == ETIMEDOUT) {
        return CV_ERR_TIMEOUT;
    }
    return rc == 0 ? CV_OK : CV_ERR_IO;
}

void cv_cond_signal(cv_cond_t *c)
{
    if (c != NULL) {
        pthread_cond_signal(c);
    }
}

void cv_cond_broadcast(cv_cond_t *c)
{
    if (c != NULL) {
        pthread_cond_broadcast(c);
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
    return inet_pton(AF_INET, addr, out) == 1;
}

cv_status_t cv_sock_open(cv_sock_t *out)
{
    if (out == NULL) {
        return CV_ERR_INVALID;
    }
    *out = socket(AF_INET, SOCK_STREAM, 0);
    return *out == CV_SOCK_INVALID ? CV_ERR_IO : CV_OK;
}

void cv_sock_close(cv_sock_t fd)
{
    if (fd != CV_SOCK_INVALID) {
        close(fd);
    }
}

cv_status_t cv_sock_set_nonblock(cv_sock_t fd)
{
    int flags;

    if (fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) {
        return CV_ERR_IO;
    }
    if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
        return CV_ERR_IO;
    }
    return CV_OK;
}

cv_status_t cv_sock_bind_listen(cv_sock_t fd, const char *addr,
                                uint16_t port, uint16_t *actual_port)
{
    struct sockaddr_in sa;
    socklen_t slen = sizeof(sa);
    int one = 1;

    if (fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    memset(&sa, 0, sizeof(sa));
    sa.sin_family = AF_INET;
    sa.sin_port = htons(port);
    if (!parse_addr(addr, &sa.sin_addr)) {
        return CV_ERR_INVALID;
    }
    setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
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

    if (fd == CV_SOCK_INVALID || addr == NULL || port == 0) {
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
    if (errno == EINPROGRESS || errno == EWOULDBLOCK) {
        return CV_ERR_INPROGRESS;
    }
    return CV_ERR_IO;
}

cv_status_t cv_sock_connect_done(cv_sock_t fd)
{
    fd_set wr;
    struct timeval tv;
    int err = 0;
    socklen_t len = sizeof(err);
    int rc;

    if (fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    FD_ZERO(&wr);
    FD_SET(fd, &wr);
    tv.tv_sec = 0;
    tv.tv_usec = 0;
    rc = select(fd + 1, NULL, &wr, NULL, &tv);
    if (rc == 0) {
        return CV_ERR_INPROGRESS;
    }
    if (rc < 0) {
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    if (getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len) != 0) {
        return CV_ERR_IO;
    }
    return err == 0 ? CV_OK : CV_ERR_IO;
}

cv_status_t cv_sock_accept(cv_sock_t lfd, cv_sock_t *out,
                           char *peer, size_t peer_cap)
{
    struct sockaddr_in sa;
    socklen_t slen = sizeof(sa);
    cv_sock_t fd;

    if (lfd == CV_SOCK_INVALID || out == NULL) {
        return CV_ERR_INVALID;
    }
    fd = accept(lfd, (struct sockaddr *)&sa, &slen);
    if (fd == CV_SOCK_INVALID) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    if (cv_sock_set_nonblock(fd) != CV_OK) {
        close(fd);
        return CV_ERR_IO;
    }
    if (peer != NULL && peer_cap > 0) {
        if (inet_ntop(AF_INET, &sa.sin_addr, peer, (socklen_t)peer_cap) == NULL) {
            peer[0] = '\0';
        }
    }
    *out = fd;
    return CV_OK;
}

cv_status_t cv_sock_recv(cv_sock_t fd, void *buf, size_t cap, size_t *n)
{
    ssize_t rc;

    if (fd == CV_SOCK_INVALID || (buf == NULL && cap != 0) || n == NULL) {
        return CV_ERR_INVALID;
    }
    rc = recv(fd, buf, cap, 0);
    if (rc == 0) {
        *n = 0;
        return CV_ERR_CLOSED;
    }
    if (rc < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *n = (size_t)rc;
    return CV_OK;
}

cv_status_t cv_sock_send(cv_sock_t fd, const void *buf, size_t len, size_t *n)
{
    ssize_t rc;

    if (fd == CV_SOCK_INVALID || (buf == NULL && len != 0) || n == NULL) {
        return CV_ERR_INVALID;
    }
    rc = send(fd, buf, len, MSG_NOSIGNAL);
    if (rc == 0) {
        *n = 0;
        return CV_ERR_CLOSED;
    }
    if (rc < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            return CV_ERR_WOULDBLOCK;
        }
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *n = (size_t)rc;
    return CV_OK;
}

cv_status_t cv_sock_shutdown(cv_sock_t fd)
{
    if (fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    return shutdown(fd, SHUT_WR) == 0 ? CV_OK : CV_ERR_IO;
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
    if (set == NULL || fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    if (fd >= FD_SETSIZE) {
        return CV_ERR_TOO_MANY;
    }
    FD_SET(fd, &set->set);
    if (fd > set->maxfd) {
        set->maxfd = fd;
    }
    return CV_OK;
}

int cv_fdset_has(const cv_fdset_t *set, cv_sock_t fd)
{
    if (set == NULL || fd == CV_SOCK_INVALID || fd >= FD_SETSIZE) {
        return 0;
    }
    return FD_ISSET(fd, &set->set) ? 1 : 0;
}

cv_status_t cv_select(cv_fdset_t *r, cv_fdset_t *w, cv_fdset_t *e,
                      int timeout_ms, int *ready)
{
    struct timeval tv;
    struct timeval *tvp = NULL;
    int maxfd = -1;
    int rc;

    if (ready == NULL) {
        return CV_ERR_INVALID;
    }
    *ready = 0;
    if (r != NULL && r->maxfd > maxfd) {
        maxfd = r->maxfd;
    }
    if (w != NULL && w->maxfd > maxfd) {
        maxfd = w->maxfd;
    }
    if (e != NULL && e->maxfd > maxfd) {
        maxfd = e->maxfd;
    }
    if (timeout_ms >= 0) {
        tv.tv_sec = timeout_ms / 1000;
        tv.tv_usec = (timeout_ms % 1000) * 1000;
        tvp = &tv;
    }
    rc = select(maxfd + 1,
                r != NULL ? &r->set : NULL,
                w != NULL ? &w->set : NULL,
                e != NULL ? &e->set : NULL,
                tvp);
    if (rc < 0) {
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    *ready = rc;
    return CV_OK;
}

struct cv_poller {
    int         epfd;
    cv_sock_t  *fds;
    void      **users;
    size_t      count;
    size_t      cap;
};

static int poller_slot(cv_poller_t *p, cv_sock_t fd)
{
    size_t i;

    for (i = 0; i < p->count; ++i) {
        if (p->fds[i] == fd) {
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
    p->epfd = epoll_create1(EPOLL_CLOEXEC);
    if (p->epfd < 0) {
        free(p);
        return CV_ERR_IO;
    }
    *out = p;
    return CV_OK;
}

void cv_poller_destroy(cv_poller_t *p)
{
    if (p != NULL) {
        if (p->epfd >= 0) {
            close(p->epfd);
        }
        free(p->fds);
        free(p->users);
        free(p);
    }
}

cv_status_t cv_poller_add(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user)
{
    struct epoll_event ev;
    cv_sock_t *fds;
    void **users;
    size_t cap;
    uint32_t evs = 0;

    if (p == NULL || fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    if (poller_slot(p, fd) >= 0) {
        return CV_ERR_STATE;
    }
    if (events & CV_EV_READ) {
        evs |= EPOLLIN;
    }
    if (events & CV_EV_WRITE) {
        evs |= EPOLLOUT;
    }
    if (events & CV_EV_ERR) {
        evs |= EPOLLERR;
    }
    if (events & CV_EV_HUP) {
        evs |= EPOLLHUP;
    }
    if (p->count == p->cap) {
        cap = p->cap == 0 ? 16 : p->cap * 2;
        users = (void **)realloc(p->users, cap * sizeof(*users));
        if (users == NULL) {
            return CV_ERR_NOMEM;
        }
        p->users = users;
        fds = (cv_sock_t *)realloc(p->fds, cap * sizeof(*fds));
        if (fds == NULL) {
            return CV_ERR_NOMEM;
        }
        p->fds = fds;
        p->cap = cap;
    }
    memset(&ev, 0, sizeof(ev));
    ev.events = evs;
    ev.data.fd = fd;
    if (epoll_ctl(p->epfd, EPOLL_CTL_ADD, fd, &ev) != 0) {
        return errno == EEXIST ? CV_ERR_STATE : CV_ERR_IO;
    }
    p->fds[p->count] = fd;
    p->users[p->count] = user;
    p->count++;
    return CV_OK;
}

cv_status_t cv_poller_mod(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user)
{
    struct epoll_event ev;
    int slot;
    uint32_t evs = 0;

    if (p == NULL || fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    slot = poller_slot(p, fd);
    if (slot < 0) {
        return CV_ERR_NOT_FOUND;
    }
    if (events & CV_EV_READ) {
        evs |= EPOLLIN;
    }
    if (events & CV_EV_WRITE) {
        evs |= EPOLLOUT;
    }
    if (events & CV_EV_ERR) {
        evs |= EPOLLERR;
    }
    if (events & CV_EV_HUP) {
        evs |= EPOLLHUP;
    }
    memset(&ev, 0, sizeof(ev));
    ev.events = evs;
    ev.data.fd = fd;
    if (epoll_ctl(p->epfd, EPOLL_CTL_MOD, fd, &ev) != 0) {
        return CV_ERR_IO;
    }
    p->users[slot] = user;
    return CV_OK;
}

cv_status_t cv_poller_del(cv_poller_t *p, cv_sock_t fd)
{
    int slot;

    if (p == NULL || fd == CV_SOCK_INVALID) {
        return CV_ERR_INVALID;
    }
    slot = poller_slot(p, fd);
    if (slot < 0) {
        return CV_OK;
    }
    if (epoll_ctl(p->epfd, EPOLL_CTL_DEL, fd, NULL) != 0 && errno != ENOENT) {
        return CV_ERR_IO;
    }
    p->count--;
    p->fds[slot] = p->fds[p->count];
    p->users[slot] = p->users[p->count];
    return CV_OK;
}

cv_status_t cv_poller_wait(cv_poller_t *p, cv_poller_event_t *events,
                           size_t max, int timeout_ms, size_t *n)
{
    struct epoll_event evs[64];
    size_t want;
    int rc;
    size_t i;

    if (p == NULL || events == NULL || max == 0 || n == NULL) {
        return CV_ERR_INVALID;
    }
    *n = 0;
    want = max < 64 ? max : 64;
    rc = epoll_wait(p->epfd, evs, (int)want, timeout_ms);
    if (rc < 0) {
        return errno == EINTR ? CV_ERR_INTR : CV_ERR_IO;
    }
    for (i = 0; i < (size_t)rc; ++i) {
        int slot = poller_slot(p, evs[i].data.fd);
        events[i].fd = evs[i].data.fd;
        events[i].user = slot >= 0 ? p->users[slot] : NULL;
        events[i].events = 0;
        if (evs[i].events & EPOLLIN) {
            events[i].events |= CV_EV_READ;
        }
        if (evs[i].events & EPOLLOUT) {
            events[i].events |= CV_EV_WRITE;
        }
        if (evs[i].events & EPOLLERR) {
            events[i].events |= CV_EV_ERR;
        }
        if (evs[i].events & EPOLLHUP) {
            events[i].events |= CV_EV_HUP;
        }
    }
    *n = (size_t)rc;
    return CV_OK;
}
