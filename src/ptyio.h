#ifndef LW_PTYIO_H
#define LW_PTYIO_H

#include <stddef.h>
#include <sys/types.h>

typedef struct Pty Pty;

typedef void (*PtyNotify)(void *ud);

typedef struct {
    const char  *program;
    char *const *argv;
    const char  *cwd;
    char *const *env;
    int cols, rows, pixel_w, pixel_h;
} PtyOptions;

Pty   *pty_spawn(const PtyOptions *o, PtyNotify notify, void *ud);
void   pty_resize(Pty *p, int cols, int rows, int pixel_w, int pixel_h);
void   pty_write(Pty *p, const char *buf, size_t len);
size_t pty_read(Pty *p, char *dst, size_t max);
size_t pty_available(Pty *p);
int    pty_dead(Pty *p);
pid_t  pty_pid(Pty *p);
void   pty_free(Pty *p);

#endif
