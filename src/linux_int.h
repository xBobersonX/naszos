#ifndef LINUX_INT_H
#define LINUX_INT_H

/* Wspolne dla linux.c (wywolania systemowe) i linux_proc.c (procesy) */

#include <stdint.h>

struct process;
struct linux_state;
struct regs;
struct l_signals;

struct linux_state *linux_state_fork(const struct linux_state *src);   /* 0 = brak pamieci */
int linux_copy_out(struct process *p, uint64_t dst, const void *src, uint64_t len);   /* 0 albo -EFAULT */

int64_t linux_fork(struct process *p, const struct regs *r, uint64_t flags,
                   uint64_t stack, uint64_t parent_tid, uint64_t child_tid);
/* Czy sa dzieci i zadne jeszcze sie nie skonczylo */
int linux_children_busy(const struct process *p);
/* W linux.c: sygnaly procesu i sprawdzenie Ctrl+C na jego terminalu */
struct l_signals *linux_signals_of(struct process *p);
void linux_tty_check(struct process *p);

void linux_signal_group(int root, int sig);
int64_t linux_kill(struct process *p, int pid, int sig);
int64_t linux_wait4(struct process *p, int pid, uint64_t status, uint64_t options, uint64_t rusage);

#endif
