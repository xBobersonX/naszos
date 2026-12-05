/* Przejscie do trybu uzytkownika (ring 3) i "awaryjny powrot" do kernela. */

.section .text
.code64

/* void enter_user(uint64_t entry, uint64_t user_stack)
 * Procesor nie ma rozkazu "skocz do ring 3" - udajemy powrot z przerwania:
 * odkladamy na stos ramke taka, jaka zostawiloby przerwanie z ring 3
 * (SS, RSP, RFLAGS, CS, RIP) i robimy iretq. */
.global enter_user
enter_user:
    mov $0x23, %ax              /* segment danych uzytkownika (0x20 | ring 3) */
    mov %ax, %ds
    mov %ax, %es
    pushq $0x23                 /* SS */
    pushq %rsi                  /* RSP */
    pushfq
    popq %rax
    or $0x200, %rax             /* IF: przerwania wlaczone w programie */
    pushq %rax                  /* RFLAGS */
    pushq $0x1B                 /* CS: kod uzytkownika (0x18 | ring 3), 64-bitowy */
    pushq %rdi                  /* RIP */
    /* Program dostaje wyzerowane rejestry (Linux wymaga RDX = 0 przy starcie) */
    xor %eax, %eax
    xor %ebx, %ebx
    xor %ecx, %ecx
    xor %edx, %edx
    xor %esi, %esi
    xor %edi, %edi
    xor %ebp, %ebp
    xor %r8d, %r8d
    xor %r9d, %r9d
    xor %r10d, %r10d
    xor %r11d, %r11d
    xor %r12d, %r12d
    xor %r13d, %r13d
    xor %r14d, %r14d
    xor %r15d, %r15d
    iretq

/* void resume_user(const struct regs *r)
 * Wraca do ring 3 ze wszystkimi rejestrami z ramki - start procesu po fork */
.global resume_user
resume_user:
    cli
    mov $0x23, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %rdi, %rsp
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    add $16, %rsp
    iretq

/* Wejscie przez instrukcje "syscall" (programy linuksowe). Procesor zapisal
 * RIP w RCX i RFLAGS w R11, wylaczyl przerwania (MSR FMASK), ale stos to
 * nadal stos programu. Przechodzimy na stos kernela i budujemy taka sama
 * ramke "struct regs", jak przy przerwaniu. Wracamy przez iretq - rozkaz
 * sysret wymaga innego ukladu GDT i ma pulapki z adresami niekanonicznymi. */
.global syscall_entry
syscall_entry:
    mov %rsp, syscall_user_rsp(%rip)    /* jeden procesor, przerwania wylaczone */
    mov syscall_kernel_stack(%rip), %rsp
    pushq $0x23                         /* SS */
    pushq syscall_user_rsp(%rip)        /* RSP */
    pushq %r11                          /* RFLAGS */
    pushq $0x1B                         /* CS */
    pushq %rcx                          /* RIP */
    pushq $0                            /* kod bledu */
    pushq $256                          /* "numer przerwania" */
    pushq %rax
    pushq %rbx
    pushq %rcx
    pushq %rdx
    pushq %rsi
    pushq %rdi
    pushq %rbp
    pushq %r8
    pushq %r9
    pushq %r10
    pushq %r11
    pushq %r12
    pushq %r13
    pushq %r14
    pushq %r15
    cld
    mov %rsp, %rdi                      /* struct regs * (stos wyrownany do 16) */
    call linux_syscall
    cli
    popq %r15
    popq %r14
    popq %r13
    popq %r12
    popq %r11
    popq %r10
    popq %r9
    popq %r8
    popq %rbp
    popq %rdi
    popq %rsi
    popq %rdx
    popq %rcx
    popq %rbx
    popq %rax
    add $16, %rsp
    iretq

/* int kjmp_set(uint64_t buf[8]) - zapamietuje miejsce w kernelu (jak setjmp).
 * Zwraca 0; po kjmp_go "wraca drugi raz" z podana wartoscia. */
.global kjmp_set
kjmp_set:
    mov %rbx, 0(%rdi)
    mov %rbp, 8(%rdi)
    mov %r12, 16(%rdi)
    mov %r13, 24(%rdi)
    mov %r14, 32(%rdi)
    mov %r15, 40(%rdi)
    lea 8(%rsp), %rax           /* rsp po powrocie z tej funkcji */
    mov %rax, 48(%rdi)
    mov (%rsp), %rax            /* adres powrotu */
    mov %rax, 56(%rdi)
    xor %eax, %eax
    ret

/* void kjmp_go(uint64_t buf[8], int value) - wraca do miejsca z kjmp_set
 * (jak longjmp). Uzywane, gdy program sie konczy albo zostaje zamkniety:
 * porzucamy stos wywolania systemowego/wyjatku i wracamy do process_run. */
.global kjmp_go
kjmp_go:
    mov %esi, %eax
    mov 0(%rdi), %rbx
    mov 8(%rdi), %rbp
    mov 16(%rdi), %r12
    mov 24(%rdi), %r13
    mov 32(%rdi), %r14
    mov 40(%rdi), %r15
    mov 48(%rdi), %rsp
    jmp *56(%rdi)

.section .bss
.align 8
syscall_user_rsp:
    .skip 8
