/* Maly program linuksowy bez libc (static-PIE) do testow warstwy linux.c.
 * Bez argumentow: sprawdza wywolania. "crash" / "kernel": celowe bledy.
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
