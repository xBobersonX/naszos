/* Maly program linuksowy bez libc (static-PIE) do testow warstwy linux.c.
 * Bez argumentow: sprawdza wywolania. "crash" / "kernel": celowe bledy.
 * "zle": zle wskazniki, mnozenie procesow, sygnaly. "ramka": podrobiony sigreturn.
 * Budowanie: .\tools\test\linux\build.ps1  (wynik: linux-bin\ltest) */
typedef unsigned long u64;

static long sys6(long n, long a, long b, long c, long d, long e, long f)
{
    long r;
    register long r10 __asm__("r10") = d;
    register long r8 __asm__("r8") = e;
    register long r9 __asm__("r9") = f;
    __asm__ volatile ("syscall" : "=a"(r)
                      : "a"(n), "D"(a), "S"(b), "d"(c), "r"(r10), "r"(r8), "r"(r9)
                      : "rcx", "r11", "memory");
    return r;
}
#define sys(n, a, b, c) sys6(n, (long)(a), (long)(b), (long)(c), 0, 0, 0)

static u64 len(const char *s) { u64 n = 0; while (s[n]) n++; return n; }
static void put(const char *s) { sys(1, 1, s, len(s)); }
static int fails, passes;
static void check(const char *name, int ok)
{
    if (ok) passes++;
    else { fails++; put("BLAD: "); put(name); put("\n"); }
}

static volatile int got_signal;
static void on_signal(int sig)
{
    got_signal = sig;
    __asm__ volatile ("pxor %%xmm5, %%xmm5" : : : "xmm5");     /* ma wrocic po obsludze */
}
void restorer(void);
__asm__(".global restorer\n.hidden restorer\nrestorer:\n mov $15, %rax\n syscall\n");

#define K 0x100000                              /* adres w pamieci jadra */

static void bad_things(void)
{
    int fds[2], st = 0;
    check("pipe do jadra", sys(22, K, 0, 0) == -14);
    check("pipe2 pod 0", sys(293, 0, 0, 0) == -14);
    check("pipe", sys(22, fds, 0, 0) == 0);
    check("write z jadra do potoku", sys(1, fds[1], K, 16) == -14);
    check("write", sys(1, fds[1], "abc", 3) == 3);
    check("read z potoku do jadra", sys(0, fds[0], K, 3) == -14);
    check("sigaction z jadra", sys6(13, 2, K, 0, 8, 0, 0) == -14);
    check("sigaction do jadra", sys6(13, 2, 0, K, 8, 0, 0) == -14);
    check("sigprocmask z jadra", sys6(14, 0, K, 0, 8, 0, 0) == -14);
    check("sigprocmask do jadra", sys6(14, 0, 0, K, 8, 0, 0) == -14);
    check("sigsuspend z jadra", sys(130, K, 8, 0) == -14);
    check("execve z jadra", sys(59, K, 0, 0) == -14);
    check("execve argv z jadra", sys(59, "/programy/ltest", K, 0) == -14);
    check("wait4 do jadra", sys6(61, -1, K, 0, 0, 0, 0) == -14);
    check("kill nieznany", sys(62, 12345, 15, 0) == -3);
    check("kill zly numer", sys(62, 12345, 99, 0) == -22);

    /* Mnozenie procesow: dzieci czekaja w nieskonczonosc, az zabraknie miejsc */
    long n = 0, r;
    for (;;) {
        r = sys(57, 0, 0, 0);
        if (r == 0)
            for (;;)
                ;                               /* petla bez wywolan systemowych */
        if (r < 0)
            break;
        n++;
    }
    check("fork konczy sie EAGAIN", r == -11 && n >= 5 && n < 16);
    check("kill -1", sys(62, -1, 9, 0) == 0);
    long reaped = 0;
    while (sys6(61, -1, (long)&st, 0, 0, 0, 0) > 0)
        reaped += st == 9;
    check("wszystkie dzieci zabite i odebrane", reaped == n);

    /* Wlasna obsluga sygnalu i powrot z niej */
    struct { void (*handler)(int); u64 flags; void (*rest)(void); u64 mask; } act =
        { 0, 0x04000000, 0, 0 };
    act.handler = on_signal;            /* w czasie dzialania: nie ma relokacji */
    act.rest = restorer;
    check("sigaction", sys6(13, 10, (long)&act, 0, 8, 0, 0) == 0);
    u64 before = 0x1122334455667788ul, after = 0;
    long pid = sys(39, 0, 0, 0), res;
    __asm__ volatile ("movq %2, %%xmm5; mov $62, %%eax; syscall; movq %%xmm5, %1"
                      : "=&a"(res), "=r"(after) : "r"(before), "D"(pid), "S"(10l)
                      : "rcx", "r11", "xmm5", "memory");
    check("obsluga sygnalu", res == 0 && got_signal == 10 && after == before);
    put(fails ? "zle: BLEDY\n" : "zle: WSZYSTKO OK\n");
    sys(60, fails, 0, 0);
}

__asm__(".global _start\n_start:\n mov %rsp, %rdi\n and $-16, %rsp\n call lmain\n");

void lmain(u64 *sp)
{
    long argc = (long)sp[0];
    char **argv = (char **)(sp + 1), **envp = argv + argc + 1;
    check("rsp wyrownany", ((u64)sp & 15) == 0);
    if (argc > 1 && argv[1][0] == 'c') {            /* crash */
        put("pisze pod adresem 0...\n");
        *(volatile int *)0 = 1;
    }
    if (argc > 1 && argv[1][0] == 'k') {            /* kernel */
        check("write z pamieci jadra", sys(1, 1, 0x100000, 16) == -14);
        check("read do pamieci jadra", sys(0, 0, 0x100000, 16) == -14);
        check("uname do jadra", sys(63, 0x100000, 0, 0) == -14);
        check("fs na jadro", sys(158, 0x1002, 0x8000000000000000ul, 0) == -1);
        put(fails ? "jadro: BLEDY\n" : "jadro chronione, teraz czytam je wprost...\n");
        (void)*(volatile int *)0x100000;
    }
    if (argc > 1 && argv[1][0] == 'z')
        bad_things();
    if (argc > 1 && argv[1][0] == 'r') {            /* podrobiona ramka */
        put("sigreturn bez sygnalu...\n");
        sys(15, 0, 0, 0);
        put("BLAD: program przezyl\n");
        sys(60, 1, 0, 0);
    }
    char **e = envp;
    while (*e) e++;
    u64 *aux = (u64 *)(e + 1), phdr = 0, pagesz = 0, random = 0, entry = 0;
    for (; aux[0]; aux += 2) {
        if (aux[0] == 3) phdr = aux[1];
        if (aux[0] == 6) pagesz = aux[1];
        if (aux[0] == 9) entry = aux[1];
        if (aux[0] == 25) random = aux[1];
    }
    check("auxv", phdr && pagesz == 4096 && entry && random);

    /* TLS przez FS i SSE - maja przetrwac spanie (przelaczanie zadan) */
    static u64 tls[4] = { 0x1234 };
    check("arch_prctl", sys(158, 0x1002, tls, 0) == 0);
    u64 magic = 0x1122334455667788ul, back = 0, fsv = 0;
    __asm__ volatile ("movq %0, %%xmm7" : : "r"(magic));
    long ts[2] = { 0, 200000000 };
    check("nanosleep", sys(35, ts, 0, 0) == 0);
    __asm__ volatile ("movq %%xmm7, %0" : "=r"(back));
    __asm__ volatile ("movq %%fs:0, %0" : "=r"(fsv));
    check("xmm7", back == magic);
    check("fs:0", fsv == 0x1234);

    long brk0 = sys(12, 0, 0, 0);
    check("brk", sys(12, brk0 + 100000, 0, 0) == brk0 + 100000);
    ((char *)brk0)[99999] = 7;
    long m = sys6(9, 0, 65536, 3, 0x22, -1, 0);
    check("mmap", m > 0 && ((char *)m)[65535] == 0);
    ((char *)m)[0] = 1;
    check("munmap", sys(11, m, 65536, 0) == 0);
    check("write po munmap", sys(1, 1, m, 4) == -14);

    long fd = sys6(257, -100, (long)"ltest.tmp", 0101 | 01000, 0644, 0, 0);
    check("open zapis", fd >= 3 && sys(1, fd, "abcdef", 6) == 6 && sys(3, fd, 0, 0) == 0);
    char buf[512];
    fd = sys(2, "ltest.tmp", 0, 0);
    check("odczyt", sys(0, fd, buf, 100) == 6 && buf[5] == 'f' && sys(8, fd, 2, 0) == 2 &&
          sys(0, fd, buf, 1) == 1 && buf[0] == 'c');
    u64 st[18];
    check("fstat", sys(5, fd, st, 0) == 0 && st[6] == 6);
    sys(3, fd, 0, 0);
    check("unlink", sys(87, "ltest.tmp", 0, 0) == 0 && sys(2, "ltest.tmp", 0, 0) == -2);
    fd = sys(2, "/", 0200000, 0);
    check("getdents64", sys(217, fd, buf, sizeof(buf)) > 0);
    check("nieznane wywolanie", sys(999, 0, 0, 0) == -38);

    put("ltest: argumenty:");
    for (long i = 1; i < argc; i++) { put(" ["); put(argv[i]); put("]"); }
    put(fails ? "\nltest: SA BLEDY\n" : passes >= 14 ? "\nltest: WSZYSTKO OK\n" : "\nltest: za malo testow\n");
    sys(231, fails, 0, 0);
}
