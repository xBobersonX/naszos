#ifndef LINUX_SIGNAL_H
#define LINUX_SIGNAL_H

/* Sygnaly programow linuksowych: Ctrl+C, kill, SIGPIPE i SIGCHLD.
 * Sygnal czeka w p->sig_pending, a program obsluguje go sam: przy powrocie
 * z wywolania systemowego, w petli czekajacej albo przy tyknieciu zegara. */

#include <stdint.h>

struct process;
struct regs;

#define L_NSIG 32

struct l_sigaction { uint64_t handler, flags, restorer, mask; };   /* handler: 0 domyslnie, 1 ignoruj */

struct l_signals {
    struct l_sigaction action[L_NSIG];
    uint64_t mask;                  /* zablokowane (bit numer-1) */
    uint64_t saved_mask;            /* maska sprzed rt_sigsuspend */
    int restore_mask;
};

void linux_signals_exec(struct l_signals *s);       /* wlasne obsluzenia wracaja do domyslnych */
void linux_signal_post(struct process *p, int sig);
/* Przy powrocie do programu: zabija go albo wchodzi w jego obsluge sygnalu.
 * number = przerwane wywolanie (do SA_RESTART) albo -1 */
void linux_signal_deliver(struct process *p, struct regs *r, int64_t number);
/* Jeden krok czekania w wywolaniu systemowym: 0 albo -EINTR */
int64_t linux_wait_step(struct process *p);

int64_t linux_sigaction(struct process *p, uint64_t sig, uint64_t act, uint64_t old);
int64_t linux_sigprocmask(struct process *p, uint64_t how, uint64_t set, uint64_t old, uint64_t size);
int64_t linux_sigsuspend(struct process *p, uint64_t set);
void linux_sigreturn(struct process *p, struct regs *r);

#endif
