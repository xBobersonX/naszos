/* Warstwa zgodnosci z Linuksem x86-64 - patrz linux.h. Napisana od zera wedlug
 * dokumentacji wywolan systemowych (strony man) i formatu ELF. */

#include "linux.h"
#include "linux_int.h"
#include "linux_pipe.h"
#include "linux_signal.h"
#include "process.h"
#include "process_int.h"
#include "paging.h"
#include "thread.h"
#include "idt.h"
#include "gdt.h"
#include "vga.h"
#include "fs.h"
#include "heap.h"
#include "pmm.h"
#include "timer.h"
#include "rtc.h"
#include "keyboard.h"
#include "string.h"
#include <stddef.h>
#include "users.h"
#include "io.h"

/* ---------- uklad pamieci programu (wewnatrz USER_BASE..USER_END) ---------- */

#define LOAD_BASE    (USER_BASE + 0x400000ull)       /* tu ladujemy static-PIE */
#define BRK_LIMIT    (USER_BASE + 0x10000000ull)     /* sterta brk: za programem, do 256 MiB */
#define MMAP_START   BRK_LIMIT
#define STACK_PAGES  128                             /* 512 KiB */
#define STACK_BOTTOM (USER_END - STACK_PAGES * PAGE_SIZE)
#define MMAP_END     (STACK_BOTTOM - 0x100000ull)
#define PAGE_MASK    (~(uint64_t)(PAGE_SIZE - 1))

#define MAX_FDS      64
#define MAX_ARGS     128
#define MAX_ENV      64
#define EXEC_BYTES   16384                           /* argumenty i zmienne dla execve */
#define LINE_BUF     1024
#define MEM_RESERVE  8192                            /* ramki (32 MiB) zostawiane systemowi */
#define MAX_FILE     (16u * 1024 * 1024)

/* ---------- kody bledow i stale Linuksa ---------- */

enum {
    L_EPERM = 1, L_ENOENT = 2, L_EBADF = 9, L_ENOMEM = 12, L_EFAULT = 14,
    L_EBUSY = 16, L_EEXIST = 17, L_ENODEV = 19, L_ENOTDIR = 20, L_EISDIR = 21,
    L_EINVAL = 22, L_EMFILE = 24, L_ENOTTY = 25, L_EFBIG = 27, L_ESPIPE = 29,
    L_ERANGE = 34, L_ENAMETOOLONG = 36, L_ENOSYS = 38, L_ENOTEMPTY = 39,
    L_E2BIG = 7, L_ENOEXEC = 8, L_EINTR = 4, L_ENFILE = 23, L_EPIPE = 32,
};

#define O_ACCMODE     3
#define O_CREAT       0100
#define O_EXCL        0200
#define O_TRUNC       01000
#define O_APPEND      02000
#define O_NONBLOCK    04000
#define O_DIRECTORY   0200000
#define O_CLOEXEC     02000000
#define AT_FDCWD      (-100)
#define AT_REMOVEDIR  0x200
#define AT_EMPTY_PATH 0x1000
#define MAP_FIXED     0x10
#define MAP_ANONYMOUS 0x20

#define TERMIOS_SIZE 36
#define L_ICANON     0000002
#define L_ECHO       0000010
#define L_ISIG       0000001

enum fd_kind { FD_FREE, FD_CONSOLE, FD_NULL, FD_FILE, FD_DIR, FD_PIPE };

/* Otwarty plik. Kopie deskryptora (dup, fork) wskazuja ten sam obiekt,
 * wiec dziela pozycje w pliku - jak w Linuksie */
struct file {
    int refs;
    int kind;
    int flags;
    struct fs_node *node;
    uint64_t pos;
    struct pipe *pipe;              /* FD_PIPE: O_ACCMODE mowi, ktory koniec */
};

/* Terminal - wspolny dla procesu i jego dzieci */
struct tty {
    int refs;
    uint8_t termios[TERMIOS_SIZE] __attribute__((aligned(4)));
    char line[LINE_BUF];            /* wpisana linia czekajaca na read() */
    int line_len, line_pos;
    int peek;                       /* klawisz podejrzany przez poll() albo -1 */
    int esc;                        /* stan sekwencji ANSI na wyjsciu */
    int esc_value[8], esc_count;
    int fg, bold;
};

struct linux_state {
    struct file *fd[MAX_FDS];
    uint8_t cloexec[MAX_FDS];       /* zamknac przy execve */
    struct tty *tty;
    struct fs_node *cwd;
    uint64_t brk_start, brk;
    uint64_t mmap_next;
    char exe[FS_PATH_MAX];          /* plik biezacego programu (/proc/self/exe) */
    struct l_signals sig;
};

struct l_stat {
    uint64_t dev, ino, nlink;
    uint32_t mode, uid, gid, pad;
    uint64_t rdev;
    int64_t  size, blksize, blocks;
    int64_t  atime, atime_ns, mtime, mtime_ns, ctime, ctime_ns;
    int64_t  unused[3];
};

struct l_timespec { int64_t sec, nsec; };

/* ---------- dziennik diagnostyczny (QEMU: -debugcon file:...) ---------- */

static void debug_log(const char *what, uint64_t n)
{
    char buf[80];
    ksnprintf(buf, sizeof(buf), "linux: %s %u\n", what, (unsigned)n);
    for (const char *s = buf; *s; s++)
        outb(0xE9, (uint8_t)*s);
}

/* ---------- pamiec programu ---------- */

static void state_free(struct linux_state *lx);

/* Kazdy wskaznik od programu przechodzi przez te funkcje: musi lezec w jego
 * zmapowanych stronach, inaczej wywolanie zwraca -EFAULT */
static int user_ok(struct process *p, uint64_t ptr, uint64_t len)
{
    return paging_user_range_ok(p->dir, ptr, len);
}
#define copy_out linux_copy_out

int linux_copy_out(struct process *p, uint64_t dst, const void *src, uint64_t len)
{
    if (!user_ok(p, dst, len))
        return -L_EFAULT;
    memcpy((void *)dst, src, len);
    return 0;
}

static int user_string(struct process *p, uint64_t src, char *buf, size_t size)
{
    for (size_t i = 0; i < size; i++) {
        if (!user_ok(p, src + i, 1))
            return -L_EFAULT;
        if (!(buf[i] = *(const char *)(src + i)))
            return 0;
    }
    return -L_ENAMETOOLONG;
}

static void unmap_range(struct process *p, uint64_t from, uint64_t to)
{
    for (uint64_t page = from; page < to; page += PAGE_SIZE)
        paging_unmap_user(p->dir, page);
}

static int map_range(struct process *p, uint64_t from, uint64_t to)
{
    /* Program nie moze zabrac calej pamieci: dostaje ENOMEM, a system dziala dalej */
    uint64_t need = to > from ? (to - (from & PAGE_MASK) + PAGE_SIZE - 1) / PAGE_SIZE : 0;
    uint64_t avail = pmm_total_frames() - pmm_used_frames();
    if (avail < MEM_RESERVE || need > avail - MEM_RESERVE)
        return 0;
    for (uint64_t page = from & PAGE_MASK; page < to; page += PAGE_SIZE)
        if (!paging_map_user(p->dir, page))
            return 0;
    return 1;
}

/* ---------- ladowanie ELF ---------- */

struct elf_header {
    uint8_t  ident[16];
    uint16_t type, machine;
    uint32_t version;
    uint64_t entry, phoff, shoff;
    uint32_t flags;
    uint16_t ehsize, phentsize, phnum, shentsize, shnum, shstrndx;
} __attribute__((packed));

struct elf_phdr {
    uint32_t type, flags;
    uint64_t offset, vaddr, paddr, filesz, memsz, align;
} __attribute__((packed));

#define ET_EXEC   2
#define ET_DYN    3
#define PT_LOAD   1
#define PT_INTERP 3

/* "Linuksowy" = 64-bitowy ELF x86-64, ktory nie jest zwyklym programem NaszOS
 * (te sa typu ET_EXEC i zaczynaja sie od USER_BASE) */
int linux_is_elf(const uint8_t *data, uint64_t size)
{
    const struct elf_header *h = (const void *)data;
    if (size < sizeof(*h) || memcmp(h->ident, "\x7F" "ELF", 4) != 0 ||
        h->ident[4] != 2 || h->ident[5] != 1 || h->machine != 62)
        return 0;
    return h->type == ET_DYN || (h->type == ET_EXEC && h->entry < USER_BASE);
}

static int load_image(struct process *p, const uint8_t *data, uint64_t size,
                      uint64_t *entry, uint64_t *phdr_addr, uint64_t *end)
{
    const struct elf_header *h = (const void *)data;
    if (h->phentsize != sizeof(struct elf_phdr) || h->phoff > size ||
        h->phnum > (size - h->phoff) / sizeof(struct elf_phdr))
        return PROCESS_EFORMAT;

    const struct elf_phdr *ph = (const void *)(data + h->phoff);
    for (int i = 0; i < h->phnum; i++)
        if (ph[i].type == PT_INTERP)
            return PROCESS_EDYNAMIC;
    if (h->type != ET_DYN)
        return PROCESS_ENOTPIE;

    uint64_t room = BRK_LIMIT - LOAD_BASE - 0x1000000;    /* zostaje miejsce na sterte */
    uint64_t top = 0;
    *phdr_addr = 0;
    for (int i = 0; i < h->phnum; i++) {
        if (ph[i].type != PT_LOAD || ph[i].memsz == 0)
            continue;
        uint64_t va = ph[i].vaddr, mem = ph[i].memsz, file = ph[i].filesz;
        if (file > mem || ph[i].offset > size || file > size - ph[i].offset ||
            va >= room || mem > room - va)
            return PROCESS_EFORMAT;
        if (!map_range(p, LOAD_BASE + va, LOAD_BASE + va + mem))
            return PROCESS_ENOMEM;
        memcpy((void *)(LOAD_BASE + va), data + ph[i].offset, file);
        if (va + mem > top)
            top = va + mem;
        if (h->phoff >= ph[i].offset && h->phoff < ph[i].offset + file)
            *phdr_addr = LOAD_BASE + va + (h->phoff - ph[i].offset);
    }
    if (!top || !*phdr_addr || h->entry >= top)
        return PROCESS_EFORMAT;
    *entry = LOAD_BASE + h->entry;
    *end = LOAD_BASE + top;
    return 0;
}

/* ---------- stos startowy ---------- */

static uint64_t push_bytes(uint64_t *sp, const void *data, size_t len)
{
    *sp -= len;
    memcpy((void *)*sp, data, len);
    return *sp;
}

static uint64_t push_string(uint64_t *sp, const char *s)
{
    return push_bytes(sp, s, strlen(s) + 1);
}

/* Dzieli linie argumentow na slowa; "..." i '...' lacza slowa ze spacjami */
static int split_args(char *s, char **argv, int max)
{
    int n = 0;
    while (n < max) {
        while (*s == ' ')
            s++;
        if (!*s)
            break;
        char *out = s, quote = 0;
        argv[n++] = s;
        while (*s && (quote || *s != ' ')) {
            if (quote && *s == quote)
                quote = 0;
            else if (!quote && (*s == '"' || *s == '\''))
                quote = *s;
            else
                *out++ = *s;
            s++;
        }
        if (*s)
            s++;
        *out = 0;
    }
    return n;
}

static uint64_t random_word(void)
{
    static uint64_t state;
    uint32_t lo, hi;
    __asm__ volatile ("rdtsc" : "=a"(lo), "=d"(hi));
    state = (state ^ lo ^ ((uint64_t)hi << 32) ^ timer_ticks()) * 0x9E3779B97F4A7C15ull;
    state ^= state >> 29;
    return state;
}

static int build_stack(const char *path, char *const *argv, int argc, char *const *envp, int envc,
                       uint64_t entry, uint64_t phdr, int phnum, uint64_t *stack)
{
    uint64_t sp = USER_END - 16;
    uint64_t random[2] = { random_word(), random_word() };
    uint64_t random_addr = push_bytes(&sp, random, sizeof(random));
    uint64_t execfn = push_string(&sp, path);
    uint64_t arg_addr[MAX_ARGS], env_addr[MAX_ENV];
    for (int i = argc - 1; i >= 0; i--)
        arg_addr[i] = push_string(&sp, argv[i]);
    for (int i = envc - 1; i >= 0; i--)
        env_addr[i] = push_string(&sp, envp[i]);

    const uint64_t aux[][2] = {
        { 3, phdr },                    /* AT_PHDR */
        { 4, sizeof(struct elf_phdr) }, /* AT_PHENT */
        { 5, (uint64_t)phnum },         /* AT_PHNUM */
        { 6, PAGE_SIZE },               /* AT_PAGESZ */
        { 7, 0 },                       /* AT_BASE */
        { 8, 0 },                       /* AT_FLAGS */
        { 9, entry },                   /* AT_ENTRY */
        { 11, 0 }, { 12, 0 }, { 13, 0 }, { 14, 0 },   /* uid, euid, gid, egid */
        { 16, 0 },                      /* AT_HWCAP */
        { 17, 100 },                    /* AT_CLKTCK */
        { 23, 0 },                      /* AT_SECURE */
        { 25, random_addr },            /* AT_RANDOM */
        { 31, execfn },                 /* AT_EXECFN */
        { 0, 0 },                       /* AT_NULL */
    };
    uint64_t words = 1 + (uint64_t)argc + 1 + (uint64_t)envc + 1 + sizeof(aux) / 8;
    sp = (sp - words * 8) & ~15ull;     /* przy starcie rsp wyrownany do 16 */
    uint64_t *w = (uint64_t *)sp;
    *w++ = (uint64_t)argc;
    for (int i = 0; i < argc; i++)
        *w++ = arg_addr[i];
    *w++ = 0;
    for (int i = 0; i < envc; i++)
        *w++ = env_addr[i];
    *w++ = 0;
    memcpy(w, aux, sizeof(aux));
    *stack = sp;
    return 0;
}

/* Wspolne dla uruchomienia z powloki i dla execve: segmenty, stos, sterta */
static int load_program(struct process *p, struct linux_state *lx, const uint8_t *data, uint64_t size,
                        const char *path, char *const *argv, int argc, char *const *envp, int envc,
                        uint64_t *entry, uint64_t *stack)
{
    uint64_t phdr, end;
    int err = load_image(p, data, size, entry, &phdr, &end);
    if (err)
        return err;
    if (!map_range(p, STACK_BOTTOM, USER_END))
        return PROCESS_ENOMEM;
    err = build_stack(path, argv, argc, envp, envc, *entry, phdr,
                      ((const struct elf_header *)data)->phnum, stack);
    if (err)
        return err;
    lx->brk_start = lx->brk = (end + PAGE_SIZE - 1) & PAGE_MASK;
    lx->mmap_next = MMAP_START;
    return 0;
}

static struct file *file_new(int kind, int flags, struct fs_node *node)
{
    struct file *f = kzalloc(sizeof(*f));
    if (f) {
        f->refs = 1;
        f->kind = kind;
        f->flags = flags;
        f->node = node;
    }
    return f;
}

static void file_put(struct file *f)
{
    if (f && --f->refs == 0) {
        if (f->pipe)
            pipe_close(f->pipe, f->flags & O_ACCMODE);
        kfree(f);
    }
}

static void close_slot(struct linux_state *lx, int n)
{
    file_put(lx->fd[n]);
    lx->fd[n] = 0;
    lx->cloexec[n] = 0;
}

static void state_free(struct linux_state *lx)
{
    if (!lx)
        return;
    for (int i = 0; i < MAX_FDS; i++)
        close_slot(lx, i);
    if (lx->tty && --lx->tty->refs == 0)
        kfree(lx->tty);
    kfree(lx);
}

/* Kopia stanu dla dziecka (fork): te same otwarte pliki i terminal */
struct linux_state *linux_state_fork(const struct linux_state *src)
{
    struct linux_state *lx = kmalloc(sizeof(*lx));
    if (!lx)
        return 0;
    memcpy(lx, src, sizeof(*lx));
    for (int i = 0; i < MAX_FDS; i++)
        if (lx->fd[i])
            lx->fd[i]->refs++;
    lx->tty->refs++;
    return lx;
}

static struct tty *tty_new(void)
{
    struct tty *t = kzalloc(sizeof(*t));
    if (!t)
        return 0;
    t->refs = 1;
    t->peek = -1;
    t->fg = VGA_LIGHT_GREY;
    uint32_t *flags = (uint32_t *)t->termios;
    flags[0] = 0x500;                       /* c_iflag: ICRNL | IXON */
    flags[1] = 5;                           /* c_oflag: OPOST | ONLCR */
    flags[2] = 0xBF;                        /* c_cflag */
    flags[3] = L_ICANON | L_ECHO | 1;       /* c_lflag (1 = ISIG) */
    return t;
}

int linux_load(struct process *p, const uint8_t *data, uint64_t size,
               const char *path, const char *args, uint64_t *entry, uint64_t *stack)
{
    char buf[512], home[FS_PATH_MAX], env_home[FS_PATH_MAX + 8];
    char *argv[MAX_ARGS];
    size_t len = strlen(args);
    if (len >= sizeof(buf))
        return PROCESS_EFORMAT;
    memcpy(buf, args, len + 1);
    argv[0] = (char *)path;
    int argc = 1 + split_args(buf, argv + 1, MAX_ARGS - 1);
    user_home(home, sizeof(home));
    ksnprintf(env_home, sizeof(env_home), "HOME=%s", home);
    char *env[] = { env_home, "PATH=/programy:/bin", "TERM=linux", "SHELL=/programy/busybox" };

    struct linux_state *lx = kzalloc(sizeof(*lx));
    if (!lx)
        return PROCESS_ENOMEM;
    p->lx = lx;                             /* zwolni go linux_cleanup, takze po bledzie */
    if (!(lx->tty = tty_new()))
        return PROCESS_ENOMEM;
    lx->cwd = fs_node_valid(con_cur->cwd) ? con_cur->cwd : fs_root();
    struct file *console = file_new(FD_CONSOLE, 2, 0);
    if (!console)
        return PROCESS_ENOMEM;
    console->refs = 3;
    lx->fd[0] = lx->fd[1] = lx->fd[2] = console;
    struct fs_node *node;
    if (fs_lookup(lx->cwd, path, &node) == FS_OK)
        fs_path(node, lx->exe, sizeof(lx->exe));

    /* Czysty koprocesor i SSE */
    uint32_t mxcsr = 0x1F80;
    __asm__ volatile ("fninit; ldmxcsr %0" : : "m"(mxcsr));

    return load_program(p, lx, data, size, path, argv, argc, env, 4, entry, stack);
}

void linux_cleanup(struct process *p)
{
    state_free(p->lx);
    p->lx = 0;
}

/* Polecenia BusyBoksa widoczne jako /bin/<nazwa>, choc takich plikow nie ma
 * (NaszOS nie ma dowiazan). BusyBox rozpoznaje polecenie po argv[0] */
static const char applets[] =
    " ash awk basename cat chmod clear cmp cp cut date dd df diff dirname du echo env expr false"
    " find grep head hexdump id kill less ls md5sum mkdir mktemp more od printf ps pwd rm rmdir"
    " sed seq sh sha1sum sha256sum sleep sort stat tail tee test touch tr true uname uniq uptime"
    " vi wc which whoami xargs yes ";

static int is_applet(const char *name)
{
    size_t len = strlen(name);
    for (const char *s = applets; *s; s++)
        if (*s == ' ' && len && strlen(s + 1) > len && s[len + 1] == ' ' && !memcmp(s + 1, name, len))
            return 1;
    return 0;
}

static int find_node(struct fs_node *base, const char *path, struct fs_node **node)
{
    int err = fs_lookup(base, path, node);
    if (err && !memcmp(path, "/bin/", strlen(path) < 5 ? strlen(path) + 1 : 5) && is_applet(path + 5))
        err = fs_lookup(base, "/programy/busybox", node);
    return err;
}

/* ---------- execve ---------- */

/* Przepisuje tablice napisow programu do bufora jadra. Zwraca liczbe albo -errno */
static int64_t copy_strings(struct process *p, uint64_t array, char **out, int max,
                            char **buf, const char *end)
{
    if (!array)
        return 0;
    for (int n = 0;; n++) {
        uint64_t ptr;
        if (!user_ok(p, array + 8ull * (uint64_t)n, 8))
            return -L_EFAULT;
        memcpy(&ptr, (const void *)(array + 8ull * (uint64_t)n), 8);
        if (!ptr)
            return n;
        if (n >= max || *buf >= end)
            return -L_E2BIG;
        int err = user_string(p, ptr, *buf, (size_t)(end - *buf));
        if (err)
            return err == -L_ENAMETOOLONG ? -L_E2BIG : err;
        out[n] = *buf;
        *buf += strlen(*buf) + 1;
    }
}

static int64_t do_exec(struct process *p, struct regs *r, const char *path,
                       char *const *argv, int argc, char *const *envp, int envc)
{
    struct linux_state *lx = p->lx;
    struct fs_node *cwd = fs_node_valid(lx->cwd) ? lx->cwd : fs_root();
    struct fs_node *node = 0;
    const char *file = strcmp(path, "/proc/self/exe") == 0 ? lx->exe : path;
    if (find_node(cwd, file, &node) != FS_OK)
        return -L_ENOENT;
    if (node->is_dir)
        return -L_EISDIR;
    if (!linux_is_elf((const uint8_t *)node->data, node->size))
        return -L_ENOEXEC;

    uint64_t dir = paging_new_dir(), old = p->dir, entry, stack;
    if (!dir)
        return -L_ENOMEM;
    struct linux_state next = *lx;
    p->dir = dir;
    thread_set_address_space(dir, p);
    int err = load_program(p, &next, (const uint8_t *)node->data, node->size, path,
                           argv, argc, envp, envc, &entry, &stack);
    if (err) {                              /* nieudane: wracamy do starego programu */
        p->dir = old;
        thread_set_address_space(old, p);
        paging_free_dir(dir);
        return err == PROCESS_ENOMEM ? -L_ENOMEM : -L_ENOEXEC;
    }
    paging_free_dir(old);
    linux_signals_exec(&lx->sig);
    lx->brk_start = next.brk_start;
    lx->brk = next.brk;
    lx->mmap_next = next.mmap_next;
    fs_path(node, lx->exe, sizeof(lx->exe));
    for (int i = 0; i < MAX_FDS; i++)
        if (lx->cloexec[i])
            close_slot(lx, i);
    thread_set_fs_base(0);
    uint32_t mxcsr = 0x1F80;
    __asm__ volatile ("fninit; ldmxcsr %0" : : "m"(mxcsr));
    memset(r, 0, offsetof(struct regs, int_no));
    r->rip = entry;
    r->rsp = stack;
    return 0;
}

static int64_t sys_execve(struct process *p, struct regs *r, uint64_t upath, uint64_t uargv, uint64_t uenvp)
{
    char path[FS_PATH_MAX];
    int64_t err = user_string(p, upath, path, sizeof(path));
    if (err)
        return err;
    char *mem = kmalloc(EXEC_BYTES + (MAX_ARGS + MAX_ENV) * sizeof(char *));
    if (!mem)
        return -L_ENOMEM;
    char **argv = (char **)mem, **envp = argv + MAX_ARGS;
    char *buf = (char *)(envp + MAX_ENV), *end = buf + EXEC_BYTES;
    int64_t argc = copy_strings(p, uargv, argv, MAX_ARGS, &buf, end);
    int64_t envc = argc < 0 ? 0 : copy_strings(p, uenvp, envp, MAX_ENV, &buf, end);
    err = argc < 0 ? argc : envc < 0 ? envc :
          do_exec(p, r, path, argv, (int)argc, envp, (int)envc);
    kfree(mem);
    return err;
}

/* ---------- terminal ---------- */

/* Kolory ANSI (30-37) na kolory VGA */
static const uint8_t ansi_color[8] = {
    VGA_BLACK, VGA_RED, VGA_GREEN, VGA_BROWN, VGA_BLUE, VGA_MAGENTA, VGA_CYAN, VGA_LIGHT_GREY,
};

static void apply_sgr(struct tty *lx)
{
    for (int i = 0; i <= lx->esc_count; i++) {
        int v = lx->esc_value[i];
        if (v == 0) { lx->fg = VGA_LIGHT_GREY; lx->bold = 0; }
        else if (v == 1) lx->bold = 1;
        else if (v >= 30 && v <= 37) lx->fg = ansi_color[v - 30];
        else if (v == 39) lx->fg = VGA_LIGHT_GREY;
    }
    int c = lx->fg;
    if (lx->bold && c < 8)
        c = c == VGA_LIGHT_GREY ? VGA_WHITE : c + 8;
    vga_set_color((enum vga_color)c, VGA_BLACK);
}

/* Wyjscie programu: sekwencje ANSI "ESC [ ... m" to kolory, inne pomijamy */
static void term_putc(struct tty *lx, char ch)
{
    if (lx->esc == 1) {
        lx->esc = ch == '[' ? 2 : 0;
        lx->esc_count = 0;
        lx->esc_value[0] = 0;
        return;
    }
    if (lx->esc == 2) {
        if (ch >= '0' && ch <= '9') {
            int *v = &lx->esc_value[lx->esc_count];
            if (*v < 1000)
                *v = *v * 10 + (ch - '0');
        } else if (ch == ';') {
            if (lx->esc_count < 7)
                lx->esc_value[++lx->esc_count] = 0;
        } else if (ch >= 0x40 && ch <= 0x7E) {
            if (ch == 'm')
                apply_sgr(lx);
            else if (ch == 'J' && lx->esc_value[0] == 2)
                vga_clear();
            lx->esc = 0;
        }
        return;
    }
    if (ch == 27) {
        lx->esc = 1;
    } else if (ch == '\r') {
        unsigned x, y;
        vga_get_pos(&x, &y);
        vga_set_pos(0, y);
    } else if (ch) {
        vga_putc(ch);
    }
}

struct l_signals *linux_signals_of(struct process *p)
{
    return &p->lx->sig;
}

/* Ctrl+C przy wlaczonym ISIG: porzuc wpisywana linie i wyslij SIGINT calej
 * grupie. Powloka z edycja linii wylacza ISIG i dostaje zwykly znak */
static void tty_interrupt(struct process *p)
{
    struct tty *t = p->lx->tty;
    t->line_pos = t->line_len = 0;
    t->peek = -1;
    if (((const uint32_t *)t->termios)[3] & L_ECHO) {
        vga_putc('^');
        vga_putc('C');
        vga_putc('\n');
    }
    linux_signal_group(p->root, 2);
}

void linux_tty_check(struct process *p)
{
    if ((((const uint32_t *)p->lx->tty->termios)[3] & L_ISIG) && keyboard_take_ctrl_c())
        tty_interrupt(p);
}

/* Klawisz dla programu albo -1: najpierw ten podejrzany przez poll() */
static int tty_poll_key(struct process *p)
{
    struct tty *t = p->lx->tty;
    int k = t->peek;
    t->peek = -1;
    if (k < 0)
        k = process_poll_key();
    if (k == KEY_CTRL('c') && (((const uint32_t *)t->termios)[3] & L_ISIG)) {
        tty_interrupt(p);
        return -1;
    }
    return k;
}

/* Klawisz albo ujemny blad (-EINTR) */
static int wait_key(struct process *p)
{
    int k;
    for (;;) {
        linux_tty_check(p);
        if ((k = tty_poll_key(p)) >= 0)
            return k;
        int64_t err = linux_wait_step(p);
        if (err)
            return (int)err;
    }
}

static int64_t console_read(struct process *p, char *dst, uint64_t len)
{
    struct tty *t = p->lx->tty;
    uint32_t lflag = ((const uint32_t *)t->termios)[3];
    if (!len)
        return 0;
    if (!(lflag & L_ICANON)) {                  /* tryb "surowy": po jednym klawiszu */
        int k;
        do k = wait_key(p); while (k > 127);
        if (k < 0)
            return k;
        dst[0] = (char)k;
        return 1;
    }
    while (t->line_pos >= t->line_len) {        /* czytamy cala linie */
        t->line_pos = t->line_len = 0;
        for (;;) {
            int k = wait_key(p);
            if (k < 0) {
                t->line_len = 0;
                return k;
            }
            if (k == KEY_CTRL('d')) {
                if (!t->line_len)
                    return 0;                   /* koniec danych */
                break;
            }
            if (k == '\b') {
                if (t->line_len) {
                    t->line_len--;
                    if (lflag & L_ECHO)
                        vga_putc('\b');
                }
                continue;
            }
            if ((k != '\n' && k != '\t' && k < ' ') || k >= 127 ||
                (k != '\n' && t->line_len >= LINE_BUF - 1))
                continue;
            t->line[t->line_len++] = (char)k;
            if (lflag & L_ECHO)
                vga_putc((char)k);
            if (k == '\n')
                break;
        }
    }
    uint64_t n = 0;
    while (n < len && t->line_pos < t->line_len)
        dst[n++] = t->line[t->line_pos++];
    return (int64_t)n;
}

/* ---------- poll ---------- */

static int64_t do_poll(struct process *p, uint64_t fds, uint64_t count, int64_t ms)
{
    struct { int32_t fd; int16_t events, revents; } *list = (void *)fds;
    if (count > MAX_FDS)
        return -L_EINVAL;
    if (count && !user_ok(p, fds, count * 8))
        return -L_EFAULT;
    uint32_t start = timer_uptime_ms();
    for (;;) {
        int ready = 0;
        for (uint64_t i = 0; i < count; i++) {
            int n = list[i].fd;
            int16_t got = 0;
            if (n >= 0) {
                struct file *f = n < MAX_FDS ? p->lx->fd[n] : 0;
                if (!f) {
                    got = 0x20;                 /* POLLNVAL */
                } else if (f->kind == FD_CONSOLE) {
                    struct tty *t = p->lx->tty;
                    if (t->peek < 0)
                        t->peek = process_poll_key();
                    if (t->peek >= 0 || t->line_pos < t->line_len)
                        got = list[i].events & 1;       /* POLLIN */
                    got |= list[i].events & 4;          /* POLLOUT */
                } else if (f->kind == FD_PIPE) {
                    got = (int16_t)(pipe_poll(f->pipe, f->flags & O_ACCMODE) &
                                    (list[i].events | 0x18));   /* bledy zawsze */
                } else {
                    got = list[i].events & 5;
                }
            }
            list[i].revents = got;
            ready += got != 0;
        }
        if (ready || (ms >= 0 && timer_uptime_ms() - start >= (uint64_t)ms))
            return ready;
        int64_t err = linux_wait_step(p);
        if (err)
            return err;
    }
}

/* ---------- pliki ---------- */

static int64_t fs_to_errno(int err)
{
    switch (err) {
    case FS_OK:        return 0;
    case FS_ENOENT:    return -L_ENOENT;
    case FS_EEXIST:    return -L_EEXIST;
    case FS_ENOTDIR:   return -L_ENOTDIR;
    case FS_EISDIR:    return -L_EISDIR;
    case FS_ENOTEMPTY: return -L_ENOTEMPTY;
    case FS_ENOMEM:    return -L_ENOMEM;
    case FS_EBUSY:     return -L_EBUSY;
    default:           return -L_EINVAL;
    }
}

static struct file *get_fd(struct process *p, uint64_t fd)
{
    int n = (int32_t)fd;
    if (n < 0 || n >= MAX_FDS || !p->lx->fd[n])
        return 0;
    struct file *f = p->lx->fd[n];
    if ((f->kind == FD_FILE || f->kind == FD_DIR) && !fs_node_valid(f->node))
        return 0;                       /* plik usunieto z innego okna */
    return f;
}

static int free_fd(struct process *p, int from)
{
    for (int i = from < 0 ? 0 : from; i < MAX_FDS; i++)
        if (!p->lx->fd[i])
            return i;
    return -L_EMFILE;
}

static struct fs_node *current_dir(struct process *p)
{
    if (!fs_node_valid(p->lx->cwd))
        p->lx->cwd = fs_root();
    return p->lx->cwd;
}

/* Sciezka od programu + katalog, wzgledem ktorego ja rozumiec (dirfd) */
static int64_t get_path(struct process *p, uint64_t dirfd, uint64_t uptr,
                        char *path, struct fs_node **base)
{
    int err = user_string(p, uptr, path, FS_PATH_MAX);
    if (err)
        return err;
    *base = current_dir(p);
    if (path[0] != '/' && (int32_t)dirfd != AT_FDCWD) {
        struct file *f = get_fd(p, dirfd);
        if (!f)
            return -L_EBADF;
        if (f->kind != FD_DIR)
            return -L_ENOTDIR;
        *base = f->node;
    }
    return 0;
}

static int64_t lookup(struct fs_node *base, const char *path, struct fs_node **node)
{
    if (!*path)
        return -L_ENOENT;
    int err = find_node(base, path, node);
    if (err)
        return fs_to_errno(err);
    if (path[strlen(path) - 1] == '/' && !(*node)->is_dir)
        return -L_ENOTDIR;
    return 0;
}

static int64_t sys_openat(struct process *p, uint64_t dirfd, uint64_t uptr, uint64_t flags)
{
    char path[FS_PATH_MAX];
    struct fs_node *base, *n = 0;
    int64_t err = get_path(p, dirfd, uptr, path, &base);
    if (err)
        return err;
    int fd = free_fd(p, 0);
    if (fd < 0)
        return fd;
    int kind;

    if (strcmp(path, "/dev/null") == 0) {
        kind = FD_NULL;
        n = 0;
    } else if (strcmp(path, "/dev/tty") == 0) {
        kind = FD_CONSOLE;
    } else {
        err = lookup(base, path, &n);
        if (err == -L_ENOENT && (flags & O_CREAT))
            err = fs_to_errno(fs_create(base, path, 0, &n));
        else if (!err && (flags & O_CREAT) && (flags & O_EXCL))
            err = -L_EEXIST;
        if (err)
            return err;
        if (n->is_dir && (flags & O_ACCMODE))
            return -L_EISDIR;
        if (!n->is_dir && (flags & O_DIRECTORY))
            return -L_ENOTDIR;
        if (!n->is_dir && (flags & O_TRUNC) && (flags & O_ACCMODE))
            if ((err = fs_to_errno(fs_write(n, "", 0, 0))))
                return err;
        kind = n->is_dir ? FD_DIR : FD_FILE;
    }
    if (!(p->lx->fd[fd] = file_new(kind, (int)(flags & ~(uint64_t)O_CLOEXEC), n)))
        return -L_ENOMEM;
    p->lx->cloexec[fd] = !!(flags & O_CLOEXEC);
    return fd;
}

static int64_t sys_read(struct process *p, uint64_t fd, uint64_t buf, uint64_t len)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    if (len > 0x100000)
        len = 0x100000;                     /* krotszy odczyt jest dozwolony */
    if (len && !user_ok(p, buf, len))
        return -L_EFAULT;
    switch (f->kind) {
    case FD_CONSOLE:
        return console_read(p, (char *)buf, len);
    case FD_NULL:
        return 0;
    case FD_DIR:
        return -L_EISDIR;
    case FD_PIPE:
        if (f->flags & O_ACCMODE)
            return -L_EBADF;
        return pipe_read(p, f->pipe, (char *)buf, len, f->flags & O_NONBLOCK);
    }
    if ((f->flags & O_ACCMODE) == 1)
        return -L_EBADF;
    if (f->pos >= f->node->size)
        return 0;
    if (len > f->node->size - f->pos)
        len = f->node->size - f->pos;
    memcpy((void *)buf, f->node->data + f->pos, len);
    f->pos += len;
    return (int64_t)len;
}

static int64_t sys_write(struct process *p, uint64_t fd, uint64_t buf, uint64_t len)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    if (len > 0x10000)
        len = 0x10000;                      /* program sam dopisze reszte */
    if (len && !user_ok(p, buf, len))
        return -L_EFAULT;
    if (f->kind == FD_CONSOLE) {
        for (uint64_t i = 0; i < len; i++)
            term_putc(p->lx->tty, ((const char *)buf)[i]);
        return (int64_t)len;
    }
    if (f->kind == FD_NULL)
        return (int64_t)len;
    if (f->kind == FD_PIPE) {
        if (!(f->flags & O_ACCMODE))
            return -L_EBADF;
        int64_t n = pipe_write(p, f->pipe, (const char *)buf, len, f->flags & O_NONBLOCK);
        if (n == -L_EPIPE)
            linux_signal_post(p, 13);                   /* SIGPIPE */
        return n;
    }
    if (f->kind != FD_FILE || !(f->flags & O_ACCMODE))
        return -L_EBADF;
    if (!len)
        return 0;
    struct fs_node *n = f->node;
    if (f->flags & O_APPEND)
        f->pos = n->size;
    if (f->pos > MAX_FILE || len > MAX_FILE - f->pos)
        return -L_EFBIG;
    int err;
    if (f->pos == n->size) {
        err = fs_write(n, (const char *)buf, (uint32_t)len, 1);
    } else {                                /* zapis w srodku albo za koncem */
        uint64_t size = f->pos + len > n->size ? f->pos + len : n->size;
        char *tmp = kzalloc(size);
        if (!tmp)
            return -L_ENOMEM;
        memcpy(tmp, n->data, n->size);
        memcpy(tmp + f->pos, (const void *)buf, len);
        err = fs_write(n, tmp, (uint32_t)size, 0);
        kfree(tmp);
    }
    if (err)
        return fs_to_errno(err);
    f->pos += len;
    return (int64_t)len;
}

static int64_t sys_vector(struct process *p, uint64_t fd, uint64_t iov, uint64_t count, int writing)
{
    if (count > 1024)
        return -L_EINVAL;
    if (count && !user_ok(p, iov, count * 16))
        return -L_EFAULT;
    int64_t total = 0;
    for (uint64_t i = 0; i < count; i++) {
        uint64_t base = ((const uint64_t *)iov)[2 * i];
        uint64_t len = ((const uint64_t *)iov)[2 * i + 1];
        if (!len)
            continue;
        int64_t n = writing ? sys_write(p, fd, base, len) : sys_read(p, fd, base, len);
        if (n < 0)
            return total ? total : n;
        total += n;
        if ((uint64_t)n < len)
            break;
    }
    return total;
}

static void fill_stat(struct l_stat *st, int kind, const struct fs_node *n)
{
    memset(st, 0, sizeof(*st));
    st->dev = 1;
    st->nlink = 1;
    st->blksize = 4096;
    if (kind == FD_CONSOLE || kind == FD_NULL) {
        st->ino = 1;
        st->mode = 0020620;                 /* urzadzenie znakowe */
        st->rdev = kind == FD_NULL ? 0x103 : 0x500;
        return;
    }
    if (kind == FD_PIPE) {
        st->ino = 2;
        st->mode = 0010600;
        return;
    }
    st->ino = (uint64_t)(uintptr_t)n >> 4;
    /* NaszOS nie ma praw dostepu: "wykonywalne" sa tylko pliki ELF */
    int exec = !n->is_dir && n->size >= 4 && memcmp(n->data, "" "ELF", 4) == 0;
    st->mode = n->is_dir ? 0040755 : exec ? 0100755 : 0100644;
    st->nlink = n->is_dir ? 2 : 1;
    st->size = n->is_dir ? 4096 : n->size;
    st->blocks = (st->size + 511) / 512;
}

static int64_t sys_fstat(struct process *p, uint64_t fd, uint64_t out)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    struct l_stat st;
    fill_stat(&st, f->kind, f->node);
    return copy_out(p, out, &st, sizeof(st));
}

static int64_t sys_fstatat(struct process *p, uint64_t dirfd, uint64_t uptr, uint64_t out, uint64_t flags)
{
    char path[FS_PATH_MAX];
    struct fs_node *base, *n;
    int64_t err = get_path(p, dirfd, uptr, path, &base);
    if (err)
        return err;
    struct l_stat st;
    if (!*path && (flags & AT_EMPTY_PATH)) {
        if ((int32_t)dirfd != AT_FDCWD)
            return sys_fstat(p, dirfd, out);
        fill_stat(&st, FD_DIR, base);
    } else if (strcmp(path, "/dev/null") == 0) {
        fill_stat(&st, FD_NULL, 0);
    } else {
        if ((err = lookup(base, path, &n)))
            return err;
        fill_stat(&st, n->is_dir ? FD_DIR : FD_FILE, n);
    }
    return copy_out(p, out, &st, sizeof(st));
}

static int64_t sys_getdents64(struct process *p, uint64_t fd, uint64_t buf, uint64_t len)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    if (f->kind != FD_DIR)
        return -L_ENOTDIR;
    if (len > 0x10000)
        len = 0x10000;
    if (!user_ok(p, buf, len))
        return -L_EFAULT;

    /* Pozycja w katalogu to numer wpisu: 0 = ".", 1 = "..", dalej dzieci */
    uint64_t used = 0;
    const struct fs_node *child = f->node->children;
    for (uint64_t index = 0;; index++) {
        const struct fs_node *n;
        const char *name;
        if (index == 0) {
            n = f->node;
            name = ".";
        } else if (index == 1) {
            n = f->node->parent ? f->node->parent : f->node;
            name = "..";
        } else {
            if (!child)
                break;
            n = child;
            name = child->name;
            child = child->next;
        }
        if (index < f->pos)
            continue;
        size_t name_len = strlen(name);
        uint64_t rec = (19 + name_len + 1 + 7) & ~7ull;
        if (used + rec > len)
            return used ? (int64_t)used : -L_EINVAL;
        uint8_t *d = (uint8_t *)(buf + used);
        memset(d, 0, rec);
        uint64_t ino = (uint64_t)(uintptr_t)n >> 4, next = index + 1;
        uint16_t reclen = (uint16_t)rec;
        memcpy(d, &ino, 8);
        memcpy(d + 8, &next, 8);
        memcpy(d + 16, &reclen, 2);
        d[18] = n->is_dir ? 4 : 8;          /* DT_DIR, DT_REG */
        memcpy(d + 19, name, name_len);
        used += rec;
        f->pos = next;
    }
    return (int64_t)used;
}

static int64_t sys_lseek(struct process *p, uint64_t fd, int64_t off, uint64_t whence)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    if (f->kind == FD_CONSOLE || f->kind == FD_PIPE)
        return -L_ESPIPE;
    if (f->kind == FD_NULL)
        return 0;
    int64_t base = whence == 0 ? 0 : whence == 1 ? (int64_t)f->pos :
                   whence == 2 ? (f->kind == FD_FILE ? (int64_t)f->node->size : 0) : -1;
    if (base < 0 || off > (int64_t)MAX_FILE || off < -(int64_t)MAX_FILE || base + off < 0)
        return -L_EINVAL;
    f->pos = (uint64_t)(base + off);
    return (int64_t)f->pos;
}

/* Operacje na sciezce: m = mkdir, a = access, c = chdir, u = unlink/rmdir */
static int64_t sys_path_op(struct process *p, uint64_t dirfd, uint64_t uptr, int op, uint64_t flags)
{
    char path[FS_PATH_MAX];
    struct fs_node *base, *n;
    int64_t err = get_path(p, dirfd, uptr, path, &base);
    if (err)
        return err;
    if (op == 'm')
        return fs_to_errno(fs_create(base, path, 1, 0));
    if ((err = lookup(base, path, &n)))
        return err;
    if (op == 'a')
        return 0;
    if (op == 'c') {
        if (!n->is_dir)
            return -L_ENOTDIR;
        p->lx->cwd = n;
        return 0;
    }
    if (n->is_dir && !(flags & AT_REMOVEDIR))
        return -L_EISDIR;
    if (!n->is_dir && (flags & AT_REMOVEDIR))
        return -L_ENOTDIR;
    return fs_to_errno(fs_remove(base, path));
}

static int64_t sys_getcwd(struct process *p, uint64_t buf, uint64_t size)
{
    char path[FS_PATH_MAX];
    fs_path(current_dir(p), path, sizeof(path));
    uint64_t len = strlen(path) + 1;
    if (size < len)
        return -L_ERANGE;
    int err = copy_out(p, buf, path, len);
    return err ? err : (int64_t)len;
}

/* Kopia deskryptora: ten sam otwarty plik (wspolna pozycja) */
static int64_t sys_dup(struct process *p, uint64_t old, int target, int from, int cloexec)
{
    struct file *f = get_fd(p, old);
    if (!f)
        return -L_EBADF;
    if (target < 0 && (target = free_fd(p, from)) < 0)
        return target;
    if (target >= MAX_FDS)
        return -L_EBADF;
    if (target != (int32_t)old) {
        f->refs++;
        close_slot(p->lx, target);
        p->lx->fd[target] = f;
        p->lx->cloexec[target] = (uint8_t)cloexec;
    }
    return target;
}

static int64_t sys_fcntl(struct process *p, uint64_t fd, uint64_t cmd, uint64_t arg)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    int n = (int32_t)fd;
    switch (cmd) {
    case 0: case 1030:                      /* F_DUPFD, F_DUPFD_CLOEXEC */
        if (arg >= MAX_FDS)
            return -L_EINVAL;
        return sys_dup(p, fd, -1, (int)arg, cmd == 1030);
    case 1:                                 /* F_GETFD */
        return p->lx->cloexec[n];
    case 2:                                 /* F_SETFD */
        p->lx->cloexec[n] = arg & 1;
        return 0;
    case 3:                                 /* F_GETFL */
        return f->flags;
    case 4:                                 /* F_SETFL: O_APPEND i O_NONBLOCK */
        f->flags = (f->flags & ~(O_APPEND | O_NONBLOCK)) | ((int)arg & (O_APPEND | O_NONBLOCK));
        return 0;
    }
    return -L_EINVAL;
}

static int64_t sys_pipe(struct process *p, uint64_t out, uint64_t flags)
{
    if (flags & ~(uint64_t)(O_CLOEXEC | O_NONBLOCK))
        return -L_EINVAL;
    if (!user_ok(p, out, 8))
        return -L_EFAULT;
    int r = free_fd(p, 0);
    int w = r < 0 ? r : free_fd(p, r + 1);
    if (w < 0)
        return w;
    struct pipe *q = pipe_new();
    if (!q)
        return -L_ENFILE;
    int nonblock = (int)(flags & O_NONBLOCK);
    struct file *in = file_new(FD_PIPE, nonblock, 0);
    struct file *to = file_new(FD_PIPE, nonblock | 1, 0);
    if (!in || !to) {
        kfree(in);
        kfree(to);
        pipe_close(q, 0);
        pipe_close(q, 1);
        return -L_ENOMEM;
    }
    in->pipe = to->pipe = q;
    p->lx->fd[r] = in;
    p->lx->fd[w] = to;
    p->lx->cloexec[r] = p->lx->cloexec[w] = !!(flags & O_CLOEXEC);
    int32_t fds[2] = { r, w };
    memcpy((void *)out, fds, sizeof(fds));
    return 0;
}

static int64_t sys_ioctl(struct process *p, uint64_t fd, uint64_t cmd, uint64_t arg)
{
    struct file *f = get_fd(p, fd);
    if (!f)
        return -L_EBADF;
    if (f->kind != FD_CONSOLE)
        return -L_ENOTTY;
    switch ((uint32_t)cmd) {
    case 0x5401:                            /* TCGETS */
        return copy_out(p, arg, p->lx->tty->termios, TERMIOS_SIZE);
    case 0x5402: case 0x5403: case 0x5404:  /* TCSETS, TCSETSW, TCSETSF */
        if (!user_ok(p, arg, TERMIOS_SIZE))
            return -L_EFAULT;
        memcpy(p->lx->tty->termios, (const void *)arg, TERMIOS_SIZE);
        return 0;
    case 0x802C542Au: {                     /* TCGETS2 (nowsze glibc): termios + predkosci */
        uint8_t t2[TERMIOS_SIZE + 8] = { 0 };
        memcpy(t2, p->lx->tty->termios, TERMIOS_SIZE);
        return copy_out(p, arg, t2, sizeof(t2));
    }
    case 0x402C542Bu: case 0x402C542Cu: case 0x402C542Du:       /* TCSETS2, ..W2, ..F2 */
        if (!user_ok(p, arg, TERMIOS_SIZE + 8))
            return -L_EFAULT;
        memcpy(p->lx->tty->termios, (const void *)arg, TERMIOS_SIZE);
        return 0;
    case 0x5413: {                          /* TIOCGWINSZ */
        uint16_t ws[4] = { (uint16_t)(VGA_HEIGHT - VGA_TOP), (uint16_t)VGA_WIDTH, 0, 0 };
        return copy_out(p, arg, ws, sizeof(ws));
    }
    }
    debug_log("nieznany ioctl", cmd);
    return -L_ENOTTY;
}

/* ---------- pamiec: brk i mmap ---------- */

static int64_t sys_brk(struct process *p, uint64_t addr)
{
    struct linux_state *lx = p->lx;
    if (addr >= lx->brk_start && addr < BRK_LIMIT) {
        uint64_t old_end = (lx->brk + PAGE_SIZE - 1) & PAGE_MASK;
        uint64_t new_end = (addr + PAGE_SIZE - 1) & PAGE_MASK;
        if (new_end > old_end && !map_range(p, old_end, new_end)) {
            unmap_range(p, old_end, new_end);
            return (int64_t)lx->brk;        /* brak pamieci: zostaje po staremu */
        }
        if (new_end < old_end)
            unmap_range(p, new_end, old_end);
        lx->brk = addr;
    }
    return (int64_t)lx->brk;
}

/* Pierwszy wolny kawalek o podanej dlugosci w obszarze mmap (0 = brak) */
static uint64_t find_gap(struct process *p, uint64_t len)
{
    uint64_t start = p->lx->mmap_next;
    for (int pass = 0; pass < 2; pass++, start = MMAP_START) {
        uint64_t run = start;
        for (uint64_t page = start; page < MMAP_END; page += PAGE_SIZE) {
            if (user_ok(p, page, 1))
                run = page + PAGE_SIZE;
            else if (page + PAGE_SIZE - run >= len)
                return run;
        }
    }
    return 0;
}

static int64_t sys_mmap(struct process *p, uint64_t addr, uint64_t len, uint64_t flags)
{
    if (!(flags & MAP_ANONYMOUS))           /* mapowania plikow nie ma */
        return -L_ENODEV;
    if (!len)
        return -L_EINVAL;
    if (len > MMAP_END - MMAP_START)
        return -L_ENOMEM;
    len = (len + PAGE_SIZE - 1) & PAGE_MASK;
    if (flags & MAP_FIXED) {                /* dokladnie pod tym adresem */
        if ((addr & ~PAGE_MASK) || addr < LOAD_BASE || addr >= STACK_BOTTOM || len > STACK_BOTTOM - addr)
            return -L_EINVAL;
        unmap_range(p, addr, addr + len);
    } else {
        if (!(addr = find_gap(p, len)))
            return -L_ENOMEM;
        p->lx->mmap_next = addr + len;
    }
    if (!map_range(p, addr, addr + len)) {
        unmap_range(p, addr, addr + len);
        return -L_ENOMEM;
    }
    return (int64_t)addr;
}

static int64_t sys_munmap(struct process *p, uint64_t addr, uint64_t len)
{
    if ((addr & ~PAGE_MASK) || !len || addr < USER_BASE || addr >= USER_END || len > USER_END - addr)
        return -L_EINVAL;
    unmap_range(p, addr, addr + len);
    return 0;
}

/* ---------- czas i informacje o systemie ---------- */

/* Czas procesora zuzyty przez program (os.clock w Lua), co 10 ms */
static void get_cpu_time(struct process *p, struct l_timespec *t)
{
    t->sec = p->cpu_ticks / TIMER_HZ;
    t->nsec = (int64_t)(p->cpu_ticks % TIMER_HZ) * (1000000000 / TIMER_HZ);
}

static void get_time(int monotonic, struct l_timespec *t)
{
    uint32_t ms = timer_uptime_ms();
    if (monotonic) {
        t->sec = ms / 1000;
    } else {                                /* zegar RTC pokazuje czas lokalny */
        struct rtc_time now;
        rtc_read(&now);
        t->sec = rtc_to_unix(&now);
        t->sec -= rtc_poland_offset(t->sec);
    }
    t->nsec = (int64_t)(ms % 1000) * 1000000;
}

static int64_t sys_sleep(struct process *p, uint64_t req, uint64_t rem)
{
    struct l_timespec t;
    if (!user_ok(p, req, sizeof(t)))
        return -L_EFAULT;
    memcpy(&t, (const void *)req, sizeof(t));
    if (t.sec < 0 || t.nsec < 0 || t.nsec >= 1000000000)
        return -L_EINVAL;
    uint64_t ms = (uint64_t)(t.sec > 3600 ? 3600 : t.sec) * 1000 + (uint64_t)t.nsec / 1000000;
    uint32_t end = timer_ticks() + (uint32_t)((ms * TIMER_HZ + 999) / 1000);
    int32_t left;
    while ((left = (int32_t)(end - timer_ticks())) > 0) {
        int64_t err = linux_wait_step(p);
        if (err) {                          /* przerwane sygnalem: ile zostalo */
            t.sec = left / TIMER_HZ;
            t.nsec = (int64_t)(left % TIMER_HZ) * (1000000000 / TIMER_HZ);
            return rem && copy_out(p, rem, &t, sizeof(t)) ? -L_EFAULT : err;
        }
    }
    return 0;
}

static int64_t sys_uname(struct process *p, uint64_t out)
{
    static const char *const field[6] = { "Linux", "naszos", "5.15.0-naszos", "#1 NaszOS", "x86_64", "(none)" };
    char u[6][65];
    memset(u, 0, sizeof(u));
    for (int i = 0; i < 6; i++)
        memcpy(u[i], field[i], strlen(field[i]));
    return copy_out(p, out, u, sizeof(u));
}

static int64_t sys_arch_prctl(struct process *p, uint64_t code, uint64_t addr)
{
    (void)p;
    if (code != 0x1002)                     /* ARCH_SET_FS */
        return -L_EINVAL;
    /* Adres spoza obszaru programu moglby wywolac blad procesora w kernelu */
    if (addr && (addr < USER_BASE || addr >= USER_END))
        return -L_EPERM;
    thread_set_fs_base(addr);
    return 0;
}

/* ---------- rozdzielacz wywolan ---------- */

static int64_t dispatch(struct process *p, struct regs *r)
{
    uint64_t a = r->rdi, b = r->rsi, c = r->rdx, d = r->r10;
    const uint64_t cwd = (uint64_t)AT_FDCWD;
    struct l_timespec t;

    switch (r->rax) {
    case 0:   return sys_read(p, a, b, c);
    case 1:   return sys_write(p, a, b, c);
    case 2:   return sys_openat(p, cwd, a, b);
    case 3:                                 /* close */
        if ((int32_t)a < 0 || (int32_t)a >= MAX_FDS || !p->lx->fd[(int32_t)a])
            return -L_EBADF;
        close_slot(p->lx, (int32_t)a);
        return 0;
    case 7:   return do_poll(p, a, b, (int32_t)c);              /* poll */
    case 271:                               /* ppoll */
        if (!c)
            return do_poll(p, a, b, -1);
        if (!user_ok(p, c, sizeof(t)))
            return -L_EFAULT;
        memcpy(&t, (const void *)c, sizeof(t));
        return do_poll(p, a, b, t.sec < 0 || t.sec > 3600 ? 3600000 : t.sec * 1000 + t.nsec / 1000000);
    case 4: case 6: return sys_fstatat(p, cwd, a, b, 0);        /* stat, lstat */
    case 5:   return sys_fstat(p, a, b);
    case 8:   return sys_lseek(p, a, (int64_t)b, c);
    case 9:   return sys_mmap(p, a, b, d);
    case 10:  return 0;                     /* mprotect: strony sa zawsze RW */
    case 11:  return sys_munmap(p, a, b);
    case 12:  return sys_brk(p, a);
    case 13:  return linux_sigaction(p, a, b, c);               /* rt_sigaction */
    case 14:  return linux_sigprocmask(p, a, b, c, d);          /* rt_sigprocmask */
    case 15:  linux_sigreturn(p, r); return 0;                  /* rt_sigreturn */
    case 130: return linux_sigsuspend(p, a);                    /* rt_sigsuspend */
    case 62:  return linux_kill(p, (int32_t)a, (int32_t)b);     /* kill */
    case 200: return linux_kill(p, (int32_t)a, (int32_t)b);     /* tkill */
    case 234: return linux_kill(p, (int32_t)b, (int32_t)c);     /* tgkill */
    case 16:  return sys_ioctl(p, a, b, c);
    case 19:  return sys_vector(p, a, b, c, 0);                 /* readv */
    case 20:  return sys_vector(p, a, b, c, 1);                 /* writev */
    case 21:  return sys_path_op(p, cwd, a, 'a', 0);            /* access */
    case 22:  return sys_pipe(p, a, 0);                         /* pipe */
    case 293: return sys_pipe(p, a, b);                         /* pipe2 */
    case 24:  cpu_idle(); return 0;                             /* sched_yield */
    case 28:  return 0;                                         /* madvise */
    case 32:  return sys_dup(p, a, -1, 0, 0);
    case 33:                                                    /* dup2 */
        return sys_dup(p, a, (int32_t)b < 0 ? MAX_FDS : (int32_t)b, 0, 0);
    case 292:                                                   /* dup3 */
        if ((int32_t)a == (int32_t)b)
            return -L_EINVAL;
        return sys_dup(p, a, (int32_t)b < 0 ? MAX_FDS : (int32_t)b, 0, !!(c & O_CLOEXEC));
    case 35:  return sys_sleep(p, a, b);                        /* nanosleep */
    case 39: case 186: return p->pid;                           /* getpid, gettid */
    case 56:  return linux_fork(p, r, a, b, c, d);              /* clone */
    case 57: case 58: return linux_fork(p, r, 17, 0, 0, 0);     /* fork, vfork */
    case 59:  return sys_execve(p, r, a, b, c);
    case 61:  return linux_wait4(p, (int32_t)a, b, c, d);
    case 109: case 112: return 0;                               /* setpgid, setsid */
    case 121: case 124: return p->pid;                          /* getpgid, getsid */
    case 60: case 231: process_finish((int)(a & 255), 0);       /* exit, exit_group */
    case 63:  return sys_uname(p, a);
    case 72:  return sys_fcntl(p, a, b, c);
    case 74:  return 0;                     /* fsync */
    case 79:  return sys_getcwd(p, a, b);
    case 80:  return sys_path_op(p, cwd, a, 'c', 0);            /* chdir */
    case 83:  return sys_path_op(p, cwd, a, 'm', 0);            /* mkdir */
    case 84:  return sys_path_op(p, cwd, a, 'u', AT_REMOVEDIR); /* rmdir */
    case 87:  return sys_path_op(p, cwd, a, 'u', 0);            /* unlink */
    case 89: case 267: return -L_EINVAL;    /* readlink: nie ma dowiazan */
    case 95:  return 022;                   /* umask */
    case 96:                                /* gettimeofday */
        get_time(0, &t);
        t.nsec /= 1000;
        return a ? copy_out(p, a, &t, sizeof(t)) : 0;
    case 102: case 104: case 107: case 108: return 0;   /* uid, gid: zawsze 0 */
    case 105: case 106: return 0;           /* setuid, setgid */
    case 110: return p->ppid ? p->ppid : 1;                     /* getppid */
    case 111: return p->pid;                                    /* getpgrp */
    case 158: return sys_arch_prctl(p, a, b);
    case 201:                               /* time */
        get_time(0, &t);
        if (a && copy_out(p, a, &t.sec, 8))
            return -L_EFAULT;
        return t.sec;
    case 217: return sys_getdents64(p, a, b, c);
    case 218: return p->pid;                /* set_tid_address */
    case 228:                               /* clock_gettime */
        if (a == 2 || a == 3)               /* CPU procesu i watku */
            get_cpu_time(p, &t);
        else
            get_time(a == 1 || a == 4 || a == 7, &t);
        return copy_out(p, b, &t, sizeof(t));
    case 230: return b ? -L_EINVAL : sys_sleep(p, c, d);           /* clock_nanosleep (wzgledny) */
    case 257: return sys_openat(p, a, b, c);
    case 258: return sys_path_op(p, a, b, 'm', 0);
    case 262: return sys_fstatat(p, a, b, c, d);
    case 263: return sys_path_op(p, a, b, 'u', c);
    case 269: case 439: return sys_path_op(p, a, b, 'a', 0);    /* faccessat */
    case 318:                               /* getrandom */
        if (b > 4096)
            b = 4096;
        if (!user_ok(p, a, b))
            return -L_EFAULT;
        for (uint64_t i = 0; i < b; i++)
            ((uint8_t *)a)[i] = (uint8_t)(random_word() >> 32);
        return (int64_t)b;
    }
    debug_log("nieznane wywolanie", r->rax);
    return -L_ENOSYS;
}

void linux_syscall(struct regs *r)
{
    __asm__ volatile ("sti");               /* uslugi moga czekac */
    struct process *p = thread_process();
    if (!p)
        return;                             /* nie powinno sie zdarzyc */
    if (!p->lx)                             /* program NaszOS uzyl "syscall" */
        process_finish(PROCESS_CRASHED, "niedozwolona instrukcja syscall");
    if (con_cur->closed)
        process_finish(PROCESS_KILLED, 0);
    uint64_t number = r->rax;
    int64_t result = dispatch(p, r);
    if (number != 15 && (number != 59 || result))   /* inaczej rejestry sa nowe */
        r->rax = (uint64_t)result;
    linux_signal_deliver(p, r, (int64_t)number);
}

/* ---------- ustawienie instrukcji syscall ---------- */

static uint64_t rdmsr(uint32_t msr)
{
    uint32_t lo, hi;
    __asm__ volatile ("rdmsr" : "=a"(lo), "=d"(hi) : "c"(msr));
    return lo | (uint64_t)hi << 32;
}

static void wrmsr(uint32_t msr, uint64_t v)
{
    __asm__ volatile ("wrmsr" : : "c"(msr), "a"((uint32_t)v), "d"((uint32_t)(v >> 32)));
}

extern void syscall_entry(void);

void linux_init(void)
{
    wrmsr(0xC0000080, rdmsr(0xC0000080) | 1);               /* EFER.SCE */
    wrmsr(0xC0000081, (uint64_t)GDT_KERNEL_CODE << 32);     /* STAR: CS kernela */
    wrmsr(0xC0000082, (uintptr_t)syscall_entry);            /* LSTAR */
    wrmsr(0xC0000084, 0x47700);     /* FMASK: wylacz TF, IF, DF, IOPL, NT, AC */
}
