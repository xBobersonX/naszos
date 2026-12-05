#ifndef LINUX_PIPE_H
#define LINUX_PIPE_H

/* Potoki: bufor w pamieci jadra miedzy procesami. Konce (czytajacy i piszacy)
 * sa liczone osobno: gdy zniknie ostatni piszacy, czytanie daje koniec danych,
 * gdy zniknie ostatni czytajacy, pisanie daje EPIPE. */

#include <stdint.h>

struct pipe;
struct process;

struct pipe *pipe_new(void);                    /* z jednym czytajacym i jednym piszacym; 0 = limit */
void pipe_close(struct pipe *q, int writing);   /* zamkniecie jednego konca */
/* Czekaja, az sie da (chyba ze nonblock). Wskaznik musi byc juz sprawdzony */
int64_t pipe_read(struct process *p, struct pipe *q, char *dst, uint64_t len, int nonblock);
int64_t pipe_write(struct process *p, struct pipe *q, const char *src, uint64_t len, int nonblock);
int pipe_poll(const struct pipe *q, int writing);       /* bity POLL* */

#endif
