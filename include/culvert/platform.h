#ifndef CULVERT_PLATFORM_H
#define CULVERT_PLATFORM_H

#include <stdint.h>
#include <stddef.h>

#include "culvert/status.h"

#ifdef __cplusplus
extern "C" {
#endif

#ifdef _WIN32
#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#ifndef FD_SETSIZE
#define FD_SETSIZE 256
#endif
#include <winsock2.h>
#include <windows.h>

typedef SOCKET cv_sock_t;
typedef CRITICAL_SECTION cv_mutex_t;
typedef CONDITION_VARIABLE cv_cond_t;
#else
#include <sys/select.h>
#include <pthread.h>

typedef int cv_sock_t;
typedef pthread_mutex_t cv_mutex_t;
typedef pthread_cond_t cv_cond_t;
#endif

#define CV_SOCK_INVALID ((cv_sock_t)(-1))

typedef struct cv_thread cv_thread_t;
typedef void *(*cv_thread_fn)(void *arg);

typedef enum {
    CV_EV_READ  = 0x01,
    CV_EV_WRITE = 0x02,
    CV_EV_ERR   = 0x04,
    CV_EV_HUP   = 0x08
} cv_event_t;

typedef struct {
    cv_sock_t fd;
    uint32_t  events;
    void     *user;
} cv_poller_event_t;

typedef struct cv_poller cv_poller_t;

typedef struct {
    fd_set set;
    int    maxfd;
} cv_fdset_t;

/* lifecycle */
cv_status_t cv_plat_init(void);
void        cv_plat_fini(void);

/* socket */
cv_status_t cv_sock_open(cv_sock_t *out);
void        cv_sock_close(cv_sock_t fd);
cv_status_t cv_sock_set_nonblock(cv_sock_t fd);
cv_status_t cv_sock_bind_listen(cv_sock_t fd, const char *addr,
                                uint16_t port, uint16_t *actual_port);
cv_status_t cv_sock_connect(cv_sock_t fd, const char *addr, uint16_t port);
cv_status_t cv_sock_connect_done(cv_sock_t fd);
cv_status_t cv_sock_accept(cv_sock_t lfd, cv_sock_t *out,
                           char *peer, size_t peer_cap);
cv_status_t cv_sock_recv(cv_sock_t fd, void *buf, size_t cap, size_t *n);
cv_status_t cv_sock_send(cv_sock_t fd, const void *buf, size_t len, size_t *n);
cv_status_t cv_sock_shutdown(cv_sock_t fd);

/* poller */
cv_status_t cv_poller_create(cv_poller_t **out);
void        cv_poller_destroy(cv_poller_t *p);
cv_status_t cv_poller_add(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user);
cv_status_t cv_poller_mod(cv_poller_t *p, cv_sock_t fd,
                          uint32_t events, void *user);
cv_status_t cv_poller_del(cv_poller_t *p, cv_sock_t fd);
cv_status_t cv_poller_wait(cv_poller_t *p, cv_poller_event_t *events,
                           size_t max, int timeout_ms, size_t *n);

/* select (client fallback) */
void        cv_fdset_zero(cv_fdset_t *set);
cv_status_t cv_fdset_add(cv_fdset_t *set, cv_sock_t fd);
int         cv_fdset_has(const cv_fdset_t *set, cv_sock_t fd);
cv_status_t cv_select(cv_fdset_t *r, cv_fdset_t *w, cv_fdset_t *e,
                      int timeout_ms, int *ready);

/* thread / sync */
cv_status_t cv_thread_start(cv_thread_t **out, cv_thread_fn fn,
                            void *arg, size_t stack_size);
cv_status_t cv_thread_join(cv_thread_t *t);
cv_status_t cv_thread_detach(cv_thread_t *t);

cv_status_t cv_mutex_init(cv_mutex_t **out);
void        cv_mutex_destroy(cv_mutex_t *m);
void        cv_mutex_lock(cv_mutex_t *m);
void        cv_mutex_unlock(cv_mutex_t *m);

cv_status_t cv_cond_init(cv_cond_t **out);
void        cv_cond_destroy(cv_cond_t *c);
cv_status_t cv_cond_wait(cv_cond_t *c, cv_mutex_t *m, int timeout_ms);
void        cv_cond_signal(cv_cond_t *c);
void        cv_cond_broadcast(cv_cond_t *c);

/* time / random / console / path */
uint64_t    cv_now_ms(void);
void        cv_sleep_ms(unsigned ms);
cv_status_t cv_random_bytes(void *buf, size_t len);
void        cv_console_init(void);
int         cv_path_is_abs(const char *path);
cv_status_t cv_path_dir(const char *path, char *out, size_t cap);
cv_status_t cv_path_join(const char *base, const char *rel,
                         char *out, size_t cap);

#ifdef __cplusplus
}
#endif

#endif /* CULVERT_PLATFORM_H */
