#include "ptyio.h"
#include "util.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <pty.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdlib.h>
#include <string.h>
#include <sys/eventfd.h>
#include <sys/ioctl.h>
#include <sys/wait.h>
#include <termios.h>
#include <unistd.h>

#define RBUF_LIMIT (4u << 20)

struct Pty {
    int             fd;
    int             evfd;
    pid_t           pid;
    pthread_t       thread;
    pthread_mutex_t mu;
    Buf             rbuf;
    size_t          roff;
    Buf             wbuf;
    size_t          woff;
    atomic_int      dead;
    atomic_int      notified;
    atomic_int      quit;
    PtyNotify       notify;
    void           *ud;
};

static void wake(Pty *p)
{
    uint64_t one = 1;
    ssize_t r = write(p->evfd, &one, sizeof one);
    (void)r;
}

static void do_notify(Pty *p)
{
    if (!atomic_exchange(&p->notified, 1) && p->notify) p->notify(p->ud);
}

static void *io_thread(void *arg)
{
    Pty *p = arg;
    char buf[65536];

    while (!atomic_load(&p->quit)) {
        pthread_mutex_lock(&p->mu);
        int want_read = p->rbuf.len - p->roff < RBUF_LIMIT;
        int want_write = p->wbuf.len > p->woff;
        pthread_mutex_unlock(&p->mu);

        struct pollfd fds[2] = {
            {.fd = p->fd, .events = (short)((want_read ? POLLIN : 0) | (want_write ? POLLOUT : 0))},
            {.fd = p->evfd, .events = POLLIN},
        };
        if (poll(fds, 2, -1) < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (fds[1].revents & POLLIN) {
            uint64_t v;
            ssize_t r = read(p->evfd, &v, sizeof v);
            (void)r;
        }
        if (fds[0].revents & POLLOUT) {
            pthread_mutex_lock(&p->mu);
            while (p->wbuf.len > p->woff) {
                ssize_t n = write(p->fd, p->wbuf.data + p->woff, p->wbuf.len - p->woff);
                if (n <= 0) break;
                p->woff += (size_t)n;
            }
            if (p->woff == p->wbuf.len) p->woff = p->wbuf.len = 0;
            pthread_mutex_unlock(&p->mu);
        }
        if (fds[0].revents & (POLLIN | POLLHUP | POLLERR)) {
            ssize_t n = read(p->fd, buf, sizeof buf);
            if (n > 0) {
                pthread_mutex_lock(&p->mu);
                if (p->roff && p->roff == p->rbuf.len) p->roff = p->rbuf.len = 0;
                buf_push(&p->rbuf, buf, (size_t)n);
                pthread_mutex_unlock(&p->mu);
                do_notify(p);
            } else if (n == 0 || (errno != EAGAIN && errno != EINTR)) {
                atomic_store(&p->dead, 1);
                atomic_store(&p->notified, 0);
                do_notify(p);
                break;
            }
        }
    }
    return NULL;
}

Pty *pty_spawn(const PtyOptions *o, PtyNotify notify, void *ud)
{
    struct winsize ws = {
        .ws_row = (unsigned short)o->rows, .ws_col = (unsigned short)o->cols,
        .ws_xpixel = (unsigned short)o->pixel_w, .ws_ypixel = (unsigned short)o->pixel_h,
    };
    int fd;
    pid_t pid = forkpty(&fd, NULL, NULL, &ws);
    if (pid < 0) {
        lw_log("forkpty failed: %s", strerror(errno));
        return NULL;
    }
    if (pid == 0) {
        signal(SIGCHLD, SIG_DFL);
        signal(SIGPIPE, SIG_DFL);
        signal(SIGINT, SIG_DFL);
        signal(SIGQUIT, SIG_DFL);
        signal(SIGTERM, SIG_DFL);
        signal(SIGHUP, SIG_DFL);
        unsetenv("LINES");
        unsetenv("COLUMNS");
        setenv("TERM", "xterm-256color", 1);
        setenv("COLORTERM", "truecolor", 1);
        setenv("TERM_PROGRAM", "lwterm", 1);
        if (o->env)
            for (char *const *e = o->env; *e; e++) putenv(xstrdup(*e));
        if (o->cwd && chdir(o->cwd) < 0) { }

        const char *prog = o->program;
        if (!prog || !*prog) prog = getenv("SHELL");
        if (!prog || !*prog) prog = "/bin/sh";
        if (o->argv && o->argv[0]) {
            execvp(o->argv[0], o->argv);
        } else {
            char *argv[] = {(char *)prog, NULL};
            execvp(prog, argv);
        }
        _exit(127);
    }

    Pty *p = xcalloc(1, sizeof *p);
    p->fd = fd;
    p->pid = pid;
    p->notify = notify;
    p->ud = ud;
    fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
    fcntl(fd, F_SETFD, FD_CLOEXEC);
    p->evfd = eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
    pthread_mutex_init(&p->mu, NULL);
    if (pthread_create(&p->thread, NULL, io_thread, p) != 0) lw_die("pthread_create failed");
    return p;
}

void pty_resize(Pty *p, int cols, int rows, int pw, int ph)
{
    struct winsize ws = {
        .ws_row = (unsigned short)rows, .ws_col = (unsigned short)cols,
        .ws_xpixel = (unsigned short)pw, .ws_ypixel = (unsigned short)ph,
    };
    ioctl(p->fd, TIOCSWINSZ, &ws);
}

void pty_write(Pty *p, const char *buf, size_t len)
{
    if (!len || atomic_load(&p->dead)) return;
    pthread_mutex_lock(&p->mu);
    if (p->wbuf.len == p->woff) {
        while (len) {
            ssize_t n = write(p->fd, buf, len);
            if (n <= 0) break;
            buf += n;
            len -= (size_t)n;
        }
    }
    if (len) buf_push(&p->wbuf, buf, len);
    pthread_mutex_unlock(&p->mu);
    if (len) wake(p);
}

size_t pty_read(Pty *p, char *dst, size_t max)
{
    atomic_store(&p->notified, 0);
    pthread_mutex_lock(&p->mu);
    size_t avail = p->rbuf.len - p->roff;
    size_t n = MIN(avail, max);
    int was_full = avail >= RBUF_LIMIT;
    memcpy(dst, p->rbuf.data + p->roff, n);
    p->roff += n;
    if (p->roff == p->rbuf.len) p->roff = p->rbuf.len = 0;
    else if (p->roff > (1u << 20) && p->roff > p->rbuf.len / 2) {
        memmove(p->rbuf.data, p->rbuf.data + p->roff, p->rbuf.len - p->roff);
        p->rbuf.len -= p->roff;
        p->roff = 0;
    }
    size_t left = p->rbuf.len - p->roff;
    pthread_mutex_unlock(&p->mu);
    if (was_full) wake(p);
    if (left) atomic_store(&p->notified, 1);
    return n;
}

size_t pty_available(Pty *p)
{
    pthread_mutex_lock(&p->mu);
    size_t n = p->rbuf.len - p->roff;
    pthread_mutex_unlock(&p->mu);
    return n;
}

int pty_dead(Pty *p) { return atomic_load(&p->dead); }
pid_t pty_pid(Pty *p) { return p->pid; }

void pty_free(Pty *p)
{
    if (!p) return;
    atomic_store(&p->quit, 1);
    wake(p);
    pthread_join(p->thread, NULL);
    kill(p->pid, SIGHUP);
    close(p->fd);
    close(p->evfd);
    waitpid(p->pid, NULL, WNOHANG);
    buf_free(&p->rbuf);
    buf_free(&p->wbuf);
    pthread_mutex_destroy(&p->mu);
    free(p);
}
