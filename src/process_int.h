#ifndef PROCESS_INT_H
#define PROCESS_INT_H

/* Wnetrze procesu - wspolne dla process.c i linux.c */

#include <stdint.h>

struct linux_state;

struct process {
    uint64_t dir;
    uint64_t jmp[8];            /* miejsce powrotu do process_run (kjmp_set) */
    int exit_code;
    const char *error;
    uint64_t fault_addr;
    uint32_t cpu_ticks;         /* tykniecia zegara spedzone w programie */
    int pid, ppid, root;        /* tylko programy linuksowe */
    int term_signal;            /* zabity sygnalem, inaczej 0 */
    uint64_t sig_pending;       /* czekajace sygnaly (bit numer-1) */
    struct linux_state *lx;     /* tylko programy linuksowe, inaczej 0 */
};

/* miejsce powrotu i wejscie do ring 3 (usermode.S) */
struct regs;
int kjmp_set(uint64_t *buf) __attribute__((returns_twice));
void kjmp_go(uint64_t *buf, int value) __attribute__((noreturn));
void resume_user(const struct regs *r) __attribute__((noreturn));

/* Sprzata po zakonczonym programie biezacego zadania; zwraca jego kod wyjscia */
int process_destroy(void);

/* Konczy biezacy program - wraca do process_run (nie wraca tutaj) */
void process_finish(int code, const char *error) __attribute__((noreturn));
/* Klawisz dla programu albo -1; konczy program, gdy okno zamknieto */
int process_poll_key(void);

#endif
