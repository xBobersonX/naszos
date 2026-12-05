/* Potoki programow linuksowych - patrz linux_pipe.h */

#include "linux_pipe.h"
#include "linux_signal.h"
#include "heap.h"
#include "string.h"

#define PIPE_SIZE    65536u
#define PIPE_ATOMIC  4096u                  /* PIPE_BUF: tyle zapisujemy w calosci */
#define MAX_PIPES    64                     /* razem najwyzej 4 MiB buforow */

enum { L_EAGAIN = 11, L_EPIPE = 32 };
enum { POLLIN = 1, POLLOUT = 4, POLLERR = 8, POLLHUP = 0x10 };

struct pipe {
    int readers, writers;                   /* otwarte konce (obiekty plikow) */
    uint32_t head, count;                   /* poczatek danych i ich ilosc */
    char data[PIPE_SIZE];
};

static int pipes;

struct pipe *pipe_new(void)
{
    if (pipes >= MAX_PIPES)
        return 0;
    struct pipe *q = kmalloc(sizeof(*q));
    if (!q)
        return 0;
    q->readers = q->writers = 1;
    q->head = q->count = 0;
    pipes++;
    return q;
}

void pipe_close(struct pipe *q, int writing)
{
    if (writing)
        q->writers--;
    else
        q->readers--;
    if (!q->readers && !q->writers) {
        pipes--;
        kfree(q);
    }
}

int64_t pipe_read(struct process *p, struct pipe *q, char *dst, uint64_t len, int nonblock)
{
    if (!len)
        return 0;
    while (!q->count) {
        if (!q->writers)
            return 0;                       /* koniec danych */
        if (nonblock)
            return -L_EAGAIN;
        int64_t err = linux_wait_step(p);
        if (err)
            return err;
    }
    uint64_t n = len < q->count ? len : q->count;
    for (uint64_t done = 0; done < n; ) {
        uint64_t part = PIPE_SIZE - q->head;
        if (part > n - done)
            part = n - done;
        memcpy(dst + done, q->data + q->head, part);
        q->head = (q->head + part) % PIPE_SIZE;
        done += part;
    }
    q->count -= (uint32_t)n;
    return (int64_t)n;
}

int64_t pipe_write(struct process *p, struct pipe *q, const char *src, uint64_t len, int nonblock)
{
    uint64_t done = 0;
    while (done < len) {
        if (!q->readers)
            return done ? (int64_t)done : -L_EPIPE;
        uint64_t space = PIPE_SIZE - q->count;
        uint64_t need = len <= PIPE_ATOMIC ? len : 1;
        if (space < need) {
            if (nonblock)
                return done ? (int64_t)done : -L_EAGAIN;
            int64_t err = linux_wait_step(p);
            if (err)
                return done ? (int64_t)done : err;
            continue;
        }
        uint64_t tail = (q->head + q->count) % PIPE_SIZE;
        uint64_t part = PIPE_SIZE - tail;
        if (part > space)
            part = space;
        if (part > len - done)
            part = len - done;
        memcpy(q->data + tail, src + done, part);
        q->count += (uint32_t)part;
        done += part;
    }
    return (int64_t)done;
}

int pipe_poll(const struct pipe *q, int writing)
{
    if (writing)
        return !q->readers ? POLLERR : PIPE_SIZE - q->count >= PIPE_ATOMIC ? POLLOUT : 0;
    return (q->count ? POLLIN : 0) | (q->writers ? 0 : POLLHUP);
}
