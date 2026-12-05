#ifndef LINUX_H
#define LINUX_H

/* Uruchamianie prostych, niezmienionych programow linuksowych x86-64:
 * statyczne ELF-y typu static-PIE (ET_DYN) i wywolania przez "syscall"
 * z numerami, strukturami i kodami bledow Linuksa. */

#include <stdint.h>

struct process;
struct regs;

void linux_init(void);                    /* ustawia MSR-y instrukcji "syscall" */
int  linux_is_elf(const uint8_t *data, uint64_t size);
/* Laduje program do biezacej przestrzeni adresowej i buduje stos startowy.
 * 0 = OK, inaczej PROCESS_E* */
int  linux_load(struct process *p, const uint8_t *data, uint64_t size,
                const char *path, const char *args, uint64_t *entry, uint64_t *stack);
void linux_cleanup(struct process *p);
/* Tablica procesow (linux_proc.c) */
int  linux_proc_start(struct process *p);   /* program z powloki; 0 = OK */
void linux_proc_exit(struct process *p);
void linux_proc_wait_group(int root);       /* czeka na pozostawione procesy */
void linux_syscall(struct regs *r);       /* wolane z usermode.S */

#endif
