/* Procesy programow linuksowych: fork, wait4 i sprzatanie. Kazdy proces to
 * osobne zadanie (watek) z wlasna kopia pamieci programu. */

#include "linux.h"
#include "linux_int.h"
#include "linux_signal.h"
#include "keyboard.h"
#include "process.h"
#include "process_int.h"
#include "paging.h"
#include "pmm.h"
#include "thread.h"
#include "idt.h"
#include "vga.h"
#include "heap.h"
#include "string.h"

#define MAX_PROCS    16
#define MAX_GROUP    12                     /* jedno okno nie zajmie calej tablicy */
#define MEM_RESERVE  8192                   /* ramki (32 MiB) zostawiane systemowi */

enum { L_ESRCH = 3, L_ECHILD = 10, L_EAGAIN = 11, L_ENOMEM = 12, L_EFAULT = 14, L_EINVAL = 22 };
enum { P_FREE, P_RUN, P_ZOMBIE };

struct slot {
    int state;
    int pid, ppid;                          /* ppid 0 = nikt nie czeka */
    int root;                               /* program uruchomiony z powloki NaszOS */
    int status;                             /* dla wait4 */
    struct process *proc;                   /* tylko dla P_RUN */
};

static struct slot table[MAX_PROCS];
static int next_pid = 2;

static struct slot *free_slot(void)
{
    for (int i = 0; i < MAX_PROCS; i++)
        if (table[i].state == P_FREE)
            return &table[i];
    return 0;
}

static struct slot *add_process(struct process *p, int ppid, int root)
{
    struct slot *s = free_slot();
    if (!s)
        return 0;
    p->pid = next_pid;
    next_pid = next_pid >= 30000 ? 2 : next_pid + 1;
    p->ppid = ppid;
    p->root = root ? root : p->pid;
    *s = (struct slot){ .state = P_RUN, .pid = p->pid, .ppid = ppid, .root = p->root, .proc = p };
    return s;
}

int linux_proc_start(struct process *p)
{
    return add_process(p, 0, 0) ? 0 : PROCESS_ENOMEM;
}

/* Koniec procesu: dzieci zostaja sierotami, rodzic dostaje "zombie" ze statusem */
void linux_proc_exit(struct process *p)
{
    int status = p->term_signal ? p->term_signal :
                 p->error ? 11 :                            /* jak SIGSEGV */
                 p->exit_code == PROCESS_KILLED ? 9 : (p->exit_code & 255) << 8;
    for (int i = 0; i < MAX_PROCS; i++) {
        struct slot *s = &table[i];
        if (s->state != P_FREE && s->ppid == p->pid) {
            if (s->state == P_ZOMBIE)
                s->state = P_FREE;
            else
                s->ppid = 0;
        }
    }
    for (int i = 0; i < MAX_PROCS; i++) {
        struct slot *s = &table[i];
        if (s->state == P_RUN && s->pid == p->pid) {
            s->status = status;
            s->state = s->ppid ? P_ZOMBIE : P_FREE;
            s->proc = 0;
        }
    }
}

/* Program z powloki czeka, az skoncza sie procesy, ktore po sobie zostawil
 * (korzystaja z tej samej konsoli) */
void linux_proc_wait_group(int root)
{
    for (;;) {
        int running = 0;
        for (int i = 0; i < MAX_PROCS; i++)
            running |= table[i].state == P_RUN && table[i].root == root;
        if (!running)
            return;
        if (keyboard_take_ctrl_c())             /* zostaly tylko zadania w tle */
            linux_signal_group(root, 9);
        cpu_idle();
    }
}

struct fork_start {
    struct process *p;
    struct regs regs;
    uint64_t fs_base;
    uint8_t fpu[512];
};

static void child_thread(void *arg)
{
    struct fork_start *start = arg;
    struct process *p = start->p;
    struct regs regs = start->regs;
    uint8_t fpu[512] __attribute__((aligned(16)));
    memcpy(fpu, start->fpu, sizeof(fpu));
    uint64_t fs_base = start->fs_base;
    kfree(start);

    thread_set_address_space(p->dir, p);
    thread_set_fs_base(fs_base);
    __asm__ volatile ("fxrstor %0" : : "m"(fpu));
    if (kjmp_set(p->jmp) == 0) {
        uint64_t rsp;
        __asm__ volatile ("mov %%rsp, %0" : "=r"(rsp));
        thread_set_user_kernel_stack((rsp - 64) & ~15ull);
        resume_user(&regs);
    }
    process_destroy();
}

int64_t linux_fork(struct process *p, const struct regs *r, uint64_t flags,
                   uint64_t stack, uint64_t parent_tid, uint64_t child_tid)
{
    if (stack && (stack < USER_BASE || stack >= USER_END))
        return -L_EINVAL;
    /* Watkow nie ma; pamiec dziecka jest zawsze kopia (takze dla vfork) */
    if ((flags & 0x10000) || ((flags & 0x100) && !(flags & 0x4000)))
        return -L_EINVAL;
    int group = 0;
    for (int i = 0; i < MAX_PROCS; i++)
        group += table[i].state != P_FREE && table[i].root == p->root;
    if (!free_slot() || group >= MAX_GROUP)
        return -L_EAGAIN;
    uint64_t avail = pmm_total_frames() - pmm_used_frames();
    if (avail < MEM_RESERVE || paging_user_pages(p->dir) > avail - MEM_RESERVE)
        return -L_ENOMEM;

    struct process *child = kzalloc(sizeof(*child));
    struct fork_start *start = kzalloc(sizeof(*start));
    if (!child || !start || !(child->dir = paging_clone_dir(p->dir)))
        goto no_memory;
    if (!(child->lx = linux_state_fork(p->lx)))
        goto no_memory;
    struct slot *s = add_process(child, p->pid, p->root);
    start->p = child;
    start->regs = *r;
    start->regs.rax = 0;                    /* dziecko dostaje 0 */
    if (stack)
        start->regs.rsp = stack;
    start->fs_base = thread_fs_base();
    uint8_t fpu[512] __attribute__((aligned(16)));
    __asm__ volatile ("fxsave %0" : "=m"(fpu));
    memcpy(start->fpu, fpu, sizeof(fpu));

    int32_t pid = child->pid;
    if (flags & 0x00100000)                 /* CLONE_PARENT_SETTID */
        linux_copy_out(p, parent_tid, &pid, 4);
    if ((flags & 0x01000000) &&             /* CLONE_CHILD_SETTID: w pamieci dziecka */
        paging_user_range_ok(child->dir, child_tid, 4)) {
        thread_set_address_space(child->dir, p);
        memcpy((void *)child_tid, &pid, 4);
        thread_set_address_space(p->dir, p);
    }
    if (thread_create(child_thread, start, con_cur) < 0) {
        s->state = P_FREE;
        linux_cleanup(child);
        paging_free_dir(child->dir);
        kfree(child);
        kfree(start);
        return -L_EAGAIN;
    }
    return pid;

no_memory:
    if (child && child->dir)
        paging_free_dir(child->dir);
    kfree(child);
    kfree(start);
    return -L_ENOMEM;
}

void linux_signal_group(int root, int sig)
{
    for (int i = 0; i < MAX_PROCS; i++)
        if (table[i].state == P_RUN && table[i].root == root)
            linux_signal_post(table[i].proc, sig);
}

/* pid > 0: jeden proces; -1: cala grupa poza soba; 0 i inne ujemne: cala grupa
 * (grupy procesow to u nas wszystko, co uruchomil jeden program z powloki) */
int64_t linux_kill(struct process *p, int pid, int sig)
{
    if (sig < 0 || sig >= L_NSIG)
        return -L_EINVAL;
    int found = 0;
    for (int i = 0; i < MAX_PROCS; i++) {
        struct slot *s = &table[i];
        if (s->state == P_FREE)
            continue;
        if (pid > 0 ? s->pid != pid : s->root != p->root || (pid == -1 && s->pid == p->pid))
            continue;
        found = 1;
        if (sig && s->state == P_RUN)
            linux_signal_post(s->proc, sig);
    }
    return found ? 0 : -L_ESRCH;
}

int linux_children_busy(const struct process *p)
{
    int running = 0;
    for (int i = 0; i < MAX_PROCS; i++) {
        if (table[i].ppid != p->pid || table[i].state == P_FREE)
            continue;
        if (table[i].state == P_ZOMBIE)
            return 0;
        running = 1;
    }
    return running;
}

int64_t linux_wait4(struct process *p, int pid, uint64_t status, uint64_t options, uint64_t rusage)
{
    if (status && !paging_user_range_ok(p->dir, status, 4))
        return -L_EFAULT;
    if (rusage && !paging_user_range_ok(p->dir, rusage, 144))
        return -L_EFAULT;
    for (;;) {
        int children = 0;
        for (int i = 0; i < MAX_PROCS; i++) {
            struct slot *s = &table[i];
            if (s->state == P_FREE || s->ppid != p->pid || (pid > 0 && s->pid != pid))
                continue;
            children = 1;
            if (s->state != P_ZOMBIE)
                continue;
            int32_t st = s->status;
            s->state = P_FREE;
            if (status)
                memcpy((void *)status, &st, 4);
            if (rusage)
                memset((void *)rusage, 0, 144);
            return s->pid;
        }
        if (!children)
            return -L_ECHILD;
        if (options & 1)                    /* WNOHANG */
            return 0;
        int64_t err = linux_wait_step(p);
        if (err)
            return err;
    }
}
