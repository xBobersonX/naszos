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
    struct linux_state *lx;     /* tylko programy linuksowe, inaczej 0 */
};

/* Konczy biezacy program - wraca do process_run (nie wraca tutaj) */
void process_finish(int code, const char *error) __attribute__((noreturn));
/* Klawisz dla programu albo -1; konczy program, gdy okno zamknieto */
int process_poll_key(void);

#endif
