/* Sygnaly - patrz linux_signal.h */

#include "linux_signal.h"
#include "linux.h"
#include "linux_int.h"
#include "process.h"
#include "process_int.h"
#include "paging.h"
#include "thread.h"
#include "idt.h"
#include "vga.h"
#include "string.h"

enum { L_EINTR = 4, L_EFAULT = 14, L_EINVAL = 22 };
enum { SIG_KILL = 9, SIG_CHLD = 17, SIG_CONT = 18, SIG_STOP = 19, SIG_TTOU = 22,
       SIG_URG = 23, SIG_WINCH = 28 };

#define SA_RESTART   0x10000000u
#define SA_NODEFER   0x40000000u
#define SA_RESETHAND 0x80000000u
#define BIT(sig)     (1ull << ((sig) - 1))
#define UNBLOCKABLE  (BIT(SIG_KILL) | BIT(SIG_STOP))

/* To, co lezy na stosie programu w czasie obslugi sygnalu */
struct frame {
    struct regs regs;
    uint64_t mask;
    uint64_t info[16];              /* siginfo: tylko numer sygnalu */
    uint8_t fpu[512];               /* obsluga moze uzywac SSE */
};

static int in_user(uint64_t a)
{
    return a >= USER_BASE && a < USER_END;
}

static void die(struct process *p, int sig)
{
    p->term_signal = sig;
    process_finish(128 + sig, 0);
}

static void broken_stack(void)
{
    process_finish(PROCESS_CRASHED, "zepsuty stos sygnalu");
}

void linux_signals_exec(struct l_signals *s)
{
    for (int i = 0; i < L_NSIG; i++)
        if (s->action[i].handler != 1)
            memset(&s->action[i], 0, sizeof(s->action[i]));
}

void linux_signal_post(struct process *p, int sig)
{
    p->sig_pending |= BIT(sig);
}

/* Nastepny sygnal do obsluzenia (zostaje w pending) albo 0; ignorowane znikaja.
 * Stop i continue pomijamy - sterowania zadaniami nie ma */
static int next_signal(struct process *p)
{
    const struct l_signals *s = linux_signals_of(p);
    uint64_t ready = p->sig_pending & ~(s->mask & ~UNBLOCKABLE);
    for (int sig = 1; ready && sig < L_NSIG; sig++) {
        if (!(ready & BIT(sig)))
            continue;
        uint64_t h = sig == SIG_KILL ? 0 : s->action[sig].handler;
        int ignored = h == 1 || (sig >= SIG_CONT && sig <= SIG_TTOU) ||
                      (!h && (sig == SIG_CHLD || sig == SIG_URG || sig == SIG_WINCH));
        if (!ignored)
            return sig;
        p->sig_pending &= ~BIT(sig);
    }
    return 0;
}

int64_t linux_wait_step(struct process *p)
{
    if (con_cur->closed)
        process_finish(PROCESS_KILLED, 0);
    linux_tty_check(p);
    int sig = next_signal(p);
    if (sig) {
        if (sig == SIG_KILL || !linux_signals_of(p)->action[sig].handler)
            die(p, sig);
        return -L_EINTR;
    }
    cpu_idle();
    return 0;
}

void linux_signal_deliver(struct process *p, struct regs *r, int64_t number)
{
    struct l_signals *s = linux_signals_of(p);
    linux_tty_check(p);
    int sig = next_signal(p);
    if (!sig) {
        if (s->restore_mask)
            s->mask = s->saved_mask;
        s->restore_mask = 0;
        return;
    }
    struct l_sigaction a = s->action[sig];
    if (sig == SIG_KILL || !a.handler)
        die(p, sig);
    p->sig_pending &= ~BIT(sig);

    struct frame f;
    memset(&f, 0, sizeof(f));
    f.regs = *r;
    f.mask = s->restore_mask ? s->saved_mask : s->mask;
    f.info[0] = (uint64_t)sig;
    uint8_t fpu[512] __attribute__((aligned(16)));
    __asm__ volatile ("fxsave %0" : "=m"(fpu));
    memcpy(f.fpu, fpu, sizeof(fpu));
    /* read, write, readv, writev, wait4 z SA_RESTART: powtorz wywolanie */
    if ((a.flags & SA_RESTART) && r->rax == (uint64_t)-L_EINTR &&
        (number == 0 || number == 1 || number == 19 || number == 20 || number == 61)) {
        f.regs.rax = (uint64_t)number;
        f.regs.rip -= 2;
    }
    /* Ponizej "czerwonej strefy"; przy wejsciu do obslugi rsp = 16n + 8 */
    uint64_t sp = (r->rsp - 128 - sizeof(f)) & ~15ull;
    if (!in_user(a.handler) || !in_user(a.restorer) || !in_user(sp) ||
        linux_copy_out(p, sp, &f, sizeof(f)) || linux_copy_out(p, sp - 8, &a.restorer, 8))
        broken_stack();

    s->restore_mask = 0;
    s->mask = f.mask | a.mask;
    if (!(a.flags & SA_NODEFER))
        s->mask |= BIT(sig);
    if (a.flags & SA_RESETHAND)
        s->action[sig].handler = 0;
    r->rsp = sp - 8;
    r->rip = a.handler;
    r->rax = 0;
    r->rdi = (uint64_t)sig;
    r->rsi = r->rdx = sp + __builtin_offsetof(struct frame, info);
    r->rflags &= ~0x400ull;                             /* DF = 0 */
}

void linux_sigreturn(struct process *p, struct regs *r)
{
    struct frame f;
    if (!paging_user_range_ok(p->dir, r->rsp, sizeof(f)))
        broken_stack();
    memcpy(&f, (const void *)r->rsp, sizeof(f));
    if (!in_user(f.regs.rip) || !in_user(f.regs.rsp))
        broken_stack();
    /* Rejestry segmentow zostaja nasze, z flag bierzemy tylko arytmetyczne */
    f.regs.cs = r->cs;
    f.regs.ss = r->ss;
    f.regs.rflags = (f.regs.rflags & 0xCD5) | 0x202;
    uint8_t fpu[512] __attribute__((aligned(16)));
    memcpy(fpu, f.fpu, sizeof(fpu));
    *(uint32_t *)(fpu + 24) &= 0xFFBF;                  /* zle bity MXCSR to wyjatek w jadrze */
    __asm__ volatile ("fxrstor %0" : : "m"(fpu));
    linux_signals_of(p)->mask = f.mask;
    *r = f.regs;
}

int64_t linux_sigaction(struct process *p, uint64_t sig, uint64_t act, uint64_t old)
{
    if (!sig || sig >= 65 || (act && (sig == SIG_KILL || sig == SIG_STOP)))
        return -L_EINVAL;
    struct l_signals *s = linux_signals_of(p);
    struct l_sigaction next = { 0 }, now = { 0 };
    if (sig < L_NSIG)
        now = s->action[sig];
    if (act) {
        if (!paging_user_range_ok(p->dir, act, sizeof(next)))
            return -L_EFAULT;
        memcpy(&next, (const void *)act, sizeof(next));
    }
    if (old && linux_copy_out(p, old, &now, sizeof(now)))
        return -L_EFAULT;
    if (act && sig < L_NSIG)                            /* czasu rzeczywistego nie dostarczamy */
        s->action[sig] = next;
    return 0;
}

int64_t linux_sigprocmask(struct process *p, uint64_t how, uint64_t set, uint64_t old, uint64_t size)
{
    if (size != 8)
        return -L_EINVAL;
    struct l_signals *s = linux_signals_of(p);
    uint64_t value = 0, now = s->mask;
    if (set) {
        if (!paging_user_range_ok(p->dir, set, 8))
            return -L_EFAULT;
        memcpy(&value, (const void *)set, 8);
        if (how > 2)
            return -L_EINVAL;
    }
    if (old && linux_copy_out(p, old, &now, 8))
        return -L_EFAULT;
    if (set)
        s->mask = (how == 0 ? now | value : how == 1 ? now & ~value : value) & ~UNBLOCKABLE;
    return 0;
}

/* Czekanie na sygnal. SIGCHLD nie jest wysylany przy koncu dziecka - sprawdzamy
 * to tutaj, bo tylko tu powloka na niego czeka (wbudowane "wait") */
int64_t linux_sigsuspend(struct process *p, uint64_t set)
{
    uint64_t value;
    if (!paging_user_range_ok(p->dir, set, 8))
        return -L_EFAULT;
    memcpy(&value, (const void *)set, 8);
    struct l_signals *s = linux_signals_of(p);
    s->saved_mask = s->mask;
    s->restore_mask = 1;
    s->mask = value & ~UNBLOCKABLE;
    for (;;) {
        if (!linux_children_busy(p)) {
            if (s->action[SIG_CHLD].handler > 1)
                linux_signal_post(p, SIG_CHLD);
            else if (!next_signal(p)) {
                cpu_idle();
                return -L_EINTR;
            }
        }
        int64_t err = linux_wait_step(p);
        if (err)
            return err;
    }
}
