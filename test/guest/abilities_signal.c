#define _GNU_SOURCE
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ucontext.h>
#include <unistd.h>

#include <sys/syscall.h>

static unsigned char         alternate[32768] __attribute__((aligned(16)));
static volatile sig_atomic_t delivered;
static volatile sig_atomic_t failure;
static volatile sig_atomic_t expected_code = SI_USER;
static pid_t                 own_pid;
static uid_t                 own_uid;
static const unsigned        mxcsr_handler = 0x3f80;

static void handler(int number, siginfo_t* info, void* opaque) {
    ucontext_t*   context = opaque;
    unsigned char local;
    uintptr_t     spot = (uintptr_t)&local;
    if (number != SIGUSR1 || info->si_signo != SIGUSR1 || info->si_code != expected_code ||
        info->si_pid != own_pid || info->si_uid != own_uid || spot < (uintptr_t)alternate ||
        spot >= (uintptr_t)alternate + sizeof(alternate) || context->uc_stack.ss_sp != alternate ||
        context->uc_stack.ss_size != sizeof(alternate) ||
        context->uc_mcontext.gregs[REG_RIP] == 0 || context->uc_mcontext.fpregs == NULL) {
        failure = 1;
    }
    stack_t old;
    if (sigaltstack(NULL, &old) || !(old.ss_flags & SS_ONSTACK))
        failure = 2;
    // The caller's complete x87/SSE image must survive these mutations.
    __asm__ volatile(
        "fninit\n\tldmxcsr %0\n\tpxor %%xmm0, %%xmm0\n\t"
        "pxor %%xmm7, %%xmm7\n\tpxor %%xmm15, %%xmm15"
        :
        : "m"(mxcsr_handler)
        : "xmm0", "xmm7", "xmm15", "memory");
    context->uc_mcontext.gregs[REG_RAX] = 123;
    sigaddset(&context->uc_sigmask, SIGUSR2);
    delivered++;
}

int main(void) {
    own_pid                 = getpid();
    own_uid                 = getuid();
    stack_t          stack  = {.ss_sp = alternate, .ss_size = sizeof(alternate)};
    struct sigaction action = {.sa_sigaction = handler, .sa_flags = SA_SIGINFO | SA_ONSTACK};
    sigemptyset(&action.sa_mask);
    if (sigaltstack(&stack, NULL) || sigaction(SIGUSR1, &action, NULL)) {
        perror("signal install");
        return 1;
    }
    unsigned char before[512] __attribute__((aligned(16))) = {0};
    unsigned char after[512] __attribute__((aligned(16)))  = {0};
    long          result;
    __asm__ volatile(
        "fninit\n\tfld1\n\tpcmpeqd %%xmm0, %%xmm0\n\t"
        "pcmpeqd %%xmm7, %%xmm7\n\tpcmpeqd %%xmm15, %%xmm15\n\t"
        "fxsave64 %0\n\tsyscall\n\tfxsave64 %1"
        : "=m"(before), "=m"(after), "=a"(result)
        : "a"((long)SYS_kill), "D"((long)own_pid), "S"((long)SIGUSR1)
        : "rcx", "r11", "xmm0", "xmm7", "xmm15", "memory");
    if (result != 123 || delivered != 1 || failure) {
        printf("delivery failed result=%ld delivered=%d failure=%d\n", result, delivered, failure);
        return 2;
    }
    int corrupted = memcmp(before, after, 5) || memcmp(before + 24, after + 24, 4) ||
                    memcmp(before + 160, after + 160, 256);
    // Each x87 register occupies 10 meaningful bytes in a 16-byte slot.
    // FXSAVE leaves reserved bytes unchanged; they are not processor state.
    for (unsigned reg = 0; reg < 8; ++reg) {
        corrupted |= memcmp(before + 32 + reg * 16, after + 32 + reg * 16, 10);
    }
    if (corrupted) {
        puts("signal FPU/SSE image corrupted");
        for (unsigned n = 0; n < sizeof(before); ++n) {
            if (before[n] != after[n])
                printf("byte %u: %02x -> %02x\n", n, before[n], after[n]);
        }
        return 3;
    }
    sigset_t mask;
    if (sigprocmask(SIG_BLOCK, NULL, &mask) || !sigismember(&mask, SIGUSR2) ||
        sigismember(&mask, SIGUSR1))
        return 6;
    expected_code = SI_TKILL;
    if (syscall(SYS_tgkill, own_pid, syscall(SYS_gettid), SIGUSR1) != 123 || delivered != 2 ||
        failure)
        return 7;
    stack_t old;
    if (sigaltstack(NULL, &old) || (old.ss_flags & SS_ONSTACK) || old.ss_sp != alternate)
        return 4;
    stack.ss_flags = SS_DISABLE;
    if (sigaltstack(&stack, NULL))
        return 5;
    puts("signal: glibc siginfo ucontext altstack x87 SSE roundtrip passed");
    return 0;
}
