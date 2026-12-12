#include <api/syscall.hpp>

#include "cinux/literal_types.hpp"
#include "common/output.hpp"
#include "kernel/syscall/syscall.hpp"

namespace {

using cinux::base::operator""_KiB;
constexpr auto kThreadStackBytes = 16_KiB;

/// Shared world: both threads and the maker see every word here.
unsigned long long g_counter       = 0;
char               g_letterbox[32] = {};
unsigned long long g_tls_a         = 0xA11CEULL;
unsigned long long g_tls_b         = 0xB0B05ULL;

/// The join words: clone's CHILD_SETTID writes each thread's tid
/// here, its death zeroes the word and wakes the parked joiner.
unsigned int g_tid_word_a = 0;
unsigned int g_tid_word_b = 0;

/// What each thread hands back, parked here before it exits —
/// pthread_join's return value travels the same way.
long long g_result_a = 0;
long long g_result_b = 0;

alignas(16) unsigned char g_stack_a[kThreadStackBytes];
alignas(16) unsigned char g_stack_b[kThreadStackBytes];

/// Reads the quadword at fs:0 — the slot the thread's own base names.
unsigned long long read_fs_slot() {
    unsigned long long value = 0;  // NOLINT(misc-const-correctness) written by the asm output
    __asm__ volatile("movq %%fs:0, %0" : "=r"(value));
    return value;
}

void report_thread(const char* label) {
    user::Put(label);
    user::PutSigned(user::Gettid());
    user::Put(" getpid=");
    user::PutSigned(user::Getpid());
    user::Put(" fs:0=");
    user::PutSigned(static_cast<long long>(read_fs_slot()));
    user::Put("\n");
}

void worker_a(void* /*arg*/) {
    report_thread("[thr a] tid=");
    for (unsigned long index = 0; index + 1 < sizeof(g_letterbox); ++index) {
        g_letterbox[index] = static_cast<char>('a' + static_cast<char>(index % 26));
    }
    g_counter += 100;
    char borrowed[8] = {};
    static_cast<void>(user::Read(3, borrowed, sizeof(borrowed)));
    user::Put("[thr a] borrowed 8 bytes through the shared descriptor\n");
    g_result_a = 65;
    user::Exit(65);
}

void worker_b(void* /*arg*/) {
    report_thread("[thr b] tid=");
    g_counter += 155;
    g_result_b = 34;
    user::Exit(34);
}

/// Parks on one thread's join word until its death wakes this side.
/// A thread that left before the park answers -11 (the word moved on);
/// that is a join too, and reading the zero confirms it.
long long join_by_tid(unsigned long long word_address, unsigned int tid) {
    const long long kAnswer = user::FutexWait(word_address, tid);
    if (kAnswer == 0 || kAnswer == -11) {
        return 0;
    }
    return kAnswer;
}

}  // namespace

// NOLINTNEXTLINE(readability-identifier-naming)
extern "C" void UserMain() {
    user::Put("[thr] main pid=");
    user::PutSigned(user::Getpid());
    user::Put(" tid=");
    user::PutSigned(user::Gettid());
    user::Put("\n");

    const long long kFd = user::Open("/etc/motd", 0);
    user::Put("[thr] motd descriptor=");
    user::PutSigned(kFd);
    user::Put("\n");

    constexpr auto kShareFlags =
        cinux::syscall::kCloneVm | cinux::syscall::kCloneFiles | cinux::syscall::kCloneThread |
        cinux::syscall::kCloneSetTls | cinux::syscall::kCloneChildClearTid |
        cinux::syscall::kCloneChildSetTid;
    const long long kTidA = user::Clone(
        kShareFlags, g_stack_a + kThreadStackBytes, reinterpret_cast<unsigned long long>(&g_tls_a),
        &worker_a, nullptr, 0, reinterpret_cast<unsigned long long>(&g_tid_word_a));
    const long long kTidB = user::Clone(
        kShareFlags, g_stack_b + kThreadStackBytes, reinterpret_cast<unsigned long long>(&g_tls_b),
        &worker_b, nullptr, 0, reinterpret_cast<unsigned long long>(&g_tid_word_b));
    user::Put("[thr] clone answered a=");
    user::PutSigned(kTidA);
    user::Put(" b=");
    user::PutSigned(kTidB);
    user::Put("\n");
    user::Put("[thr] tid words after clone: a=");
    user::PutSigned(g_tid_word_a);
    user::Put(" b=");
    user::PutSigned(g_tid_word_b);
    user::Put("\n");

    const long long kJoinA = join_by_tid(reinterpret_cast<unsigned long long>(&g_tid_word_a),
                                         static_cast<unsigned int>(kTidA));
    const long long kJoinB = join_by_tid(reinterpret_cast<unsigned long long>(&g_tid_word_b),
                                         static_cast<unsigned int>(kTidB));
    user::Put("[thr] joined a: wait=");
    user::PutSigned(kJoinA);
    user::Put(" word=");
    user::PutSigned(g_tid_word_a);
    user::Put(" code=");
    user::PutSigned(g_result_a);
    user::Put("\n");
    user::Put("[thr] joined b: wait=");
    user::PutSigned(kJoinB);
    user::Put(" word=");
    user::PutSigned(g_tid_word_b);
    user::Put(" code=");
    user::PutSigned(g_result_b);
    user::Put("\n");

    int             code_word    = 0;
    const long long kNotWaitable = user::Wait4(kTidA, &code_word);
    user::Put("[thr] wait4 on a thread answers ");
    user::PutSigned(kNotWaitable);
    user::Put(" (a thread is not a waitable child)\n");

    user::Put("[thr] counter=");
    user::PutSigned(static_cast<long long>(g_counter));
    user::Put(" letterbox[0]=");
    user::PutSigned(static_cast<long long>(g_letterbox[0]));
    user::Put("\n");

    char            after[8] = {};
    const long long kGot = user::Read(static_cast<unsigned long long>(kFd), after, sizeof(after));
    user::Put("[thr] main read ");
    user::PutSigned(kGot);
    user::Put(" bytes from the shared descriptor after the join: ");
    user::Write(1, after, sizeof(after));
    user::Put("\n");

    user::Exit(0);
}
