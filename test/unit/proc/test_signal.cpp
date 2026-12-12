#include <ucontext.h>

#include <sys/mman.h>

#include "cinux/assert.hpp"
#include "cinux/memory.hpp"
#include "cinux/ptr.hpp"
#include "cinux/port/signal_frame.hpp"
#include "cinux/shared.hpp"
#include "framework.hpp"
#include "kernel/arch/page.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/vma.hpp"
#include "kernel/proc/sched_class.hpp"
#include "kernel/proc/scheduler.hpp"
#include "kernel/proc/signals.hpp"
#include "kernel/proc/task.hpp"
#include "kernel/syscall/signal.hpp"
#include "kernel/syscall/signal/sys_signal.hpp"
#include "kernel/syscall/syscall.hpp"
#include "test_assert.hpp"

static_assert(offsetof(cinux::arch::SignalUserContext, registers) ==
              offsetof(ucontext_t, uc_mcontext.gregs));
static_assert(offsetof(cinux::arch::SignalUserContext, fpstate) ==
              offsetof(ucontext_t, uc_mcontext.fpregs));
static_assert(offsetof(cinux::arch::SignalUserContext, mask) == offsetof(ucontext_t, uc_sigmask));

namespace {

using cinux::proc::DefaultDisposition;
using cinux::proc::DeliverPendingSignals;
using cinux::proc::SendSignal;
using cinux::proc::SignalCatchable;
using cinux::proc::SignalDisposition;
using cinux::proc::SignalTrampolineAddress;
using cinux::proc::TaskState;
using cinux::syscall::SigAction;
using cinux::syscall::SigSet;
using cinux::syscall::SyscallFrame;
using cinux::syscall::kSaResethand;
using cinux::syscall::kSigChld;
using cinux::syscall::kSigCont;
using cinux::syscall::kSigInt;
using cinux::syscall::kSigKill;
using cinux::syscall::kSigStop;
using cinux::syscall::kSigTerm;
using cinux::syscall::kSigTstp;
using cinux::syscall::kSigTtin;
using cinux::syscall::kSigTtou;
using cinux::syscall::kSigUsr1;
using cinux::syscall::kSigUsr2;
using cinux::syscall::kSignalDefault;
using cinux::syscall::kSignalIgnore;

constexpr SigSet bit_for(int number) {
    return SigSet{1ULL << static_cast<unsigned>(number - 1)};
}

/// A delivery writes its context under the interrupted rsp, so the host
/// test plants real memory at a fake rsp inside the kernel's own stack
/// window: the engine's address arithmetic runs against the constants
/// the kernel actually uses. The window is planted at run time: the
/// host process keeps its own live stack up by the window's top end
/// (pinned there under sanitizers), so mapping starts mid-span and
/// steps upward over occupied ground instead of replacing those frames.
unsigned long long      g_fake_rsp   = 0;
constexpr unsigned long kHandlerWord = 0x0000000000401000UL;

struct World;

World* g_world = nullptr;

class ExitSink {
public:
    void switch_tasks(cinux::proc::Task& outgoing, cinux::proc::Task& incoming);
    void enter_from_main(cinux::proc::Task& incoming);
    void return_to_main(cinux::proc::Task& outgoing);
    void reclaim(cinux::proc::Task& dead);

private:
    void run_body_of(cinux::proc::Task& incoming);
};

struct World {
    ExitSink          sink;
    cinux::proc::Task kin;
    cinux::proc::Task alpha;
    cinux::proc::Task beta;
    cinux::proc::Task chief;
    cinux::proc::Task extra_a;
    cinux::proc::Task extra_b;
    SyscallFrame      frame{};
    void (*body)(World&)                = nullptr;
    cinux::proc::Task*        body_task = nullptr;
    bool                      rewrote   = false;
    cinux::proc::ChildReceipt first{};
    cinux::proc::ChildReceipt second{};
    cinux::proc::ChildReceipt third{};
    cinux::proc::ChildReceipt fourth{};
    bool                      first_ok  = false;
    bool                      second_ok = false;
    bool                      third_ok  = false;
    bool                      fourth_ok = false;

    explicit World(unsigned long long slot) {
        alpha.vmas = cinux::base::MakeShared<cinux::mm::VmaStore>();
        cinux::mm::VmaRegion stack{};
        stack.start    = cinux::mm::kUserStackBottom;
        stack.end      = cinux::mm::kUserStackTop;
        stack.kind     = cinux::mm::VmaKind::kStack;
        stack.readable = true;
        stack.writable = true;
        cinux::base::safety::Check(alpha.vmas->register_range(stack).ok(),
                                   "signal test stack refused");
        kin.name         = "kin";
        alpha.name       = "signal";
        alpha.stack_base = 0x1000ULL * slot;
        alpha.parent     = &kin;
        beta.name        = "signal";
        beta.stack_base  = 0x1000ULL * (slot + 1);
        beta.parent      = &kin;
        body_task        = &alpha;
        cinux::proc::Scheduler::self().init(sink);
        cinux::proc::Scheduler::self().install_class(cinux::proc::DefaultFifoClass());
        cinux::proc::Scheduler::self().seat(alpha);
        cinux::proc::Scheduler::self().seat(beta);
    }

    /// Seats the task the wait scenarios run as; the ready queue hands
    /// out tasks in seat order, so a chief seated after the pair finds
    /// its children already zombies, and one seated before them finds
    /// them alive.
    void seat_chief(unsigned long long group) {
        chief.name   = "chief";
        chief.parent = &kin;
        chief.pgid   = group;
        cinux::proc::Scheduler::self().seat(chief);
    }

    /// Seats two extra children of the named parent under the group
    /// identities the scenario wants; the seats hand out the pids the
    /// waits answer with.
    void seed_pair(cinux::proc::Task& parent, unsigned long long a_group,
                   unsigned long long b_group) {
        extra_a.name   = "pairmate";
        extra_a.parent = &parent;
        extra_a.pgid   = a_group;
        extra_b.name   = "pairmate";
        extra_b.parent = &parent;
        extra_b.pgid   = b_group;
        cinux::proc::Scheduler::self().seat(extra_a);
        cinux::proc::Scheduler::self().seat(extra_b);
    }

    /// One wait from inside the running body task, recorded for the
    /// test body to judge after the dust settles.
    bool wait_into(long long wanted, bool no_hang, cinux::proc::ChildReceipt& into) {
        return cinux::proc::Scheduler::self().wait_child(wanted, no_hang, into);
    }

    void finish() { cinux::proc::Scheduler::self().exit_current(); }

    void run() {
        g_world = this;
        cinux::proc::Scheduler::self().run_until_done();
        g_world = nullptr;
    }

    /// The roll must go back empty: kin enters once and exits, and the
    /// exit detaches every child — zombies reclaimed, halts dropped —
    /// so no list node outlives this stack frame into the next test.
    ~World() {
        g_world                           = this;
        body                              = nullptr;
        cinux::proc::Task* const kTasks[] = {&alpha, &beta, &chief, &extra_a, &extra_b};
        for (cinux::proc::Task* task : kTasks) {
            if (task->state == TaskState::kStopped) {
                cinux::proc::Scheduler::self().resume(*task);
            }
        }
        cinux::proc::Scheduler::self().seat(kin);
        cinux::proc::Scheduler::self().run_until_done();
        g_world = nullptr;
    }
};

void ExitSink::run_body_of(cinux::proc::Task& incoming) {
    if (g_world->body != nullptr && &incoming == g_world->body_task) {
        g_world->body(*g_world);
        return;
    }
    cinux::proc::Scheduler::self().exit_current();
}

void ExitSink::enter_from_main(cinux::proc::Task& incoming) {
    run_body_of(incoming);
}

void ExitSink::switch_tasks(cinux::proc::Task& outgoing, cinux::proc::Task& incoming) {
    static_cast<void>(outgoing);
    run_body_of(incoming);
}

void ExitSink::return_to_main(cinux::proc::Task& outgoing) {
    static_cast<void>(outgoing);
}

void ExitSink::reclaim(cinux::proc::Task& dead) {
    static_cast<void>(dead);
}

bool frame_says(const SyscallFrame& frame, unsigned long long original_rsp) {
    const unsigned long long kContext =
        (original_rsp - 128 - sizeof(cinux::arch::SigReturnContext)) & ~0xFULL;
    const unsigned long long kReturnSlot = kContext - 8;
    const auto* const        kImage      = cinux::base::PtrAt<const cinux::arch::SigReturnContext>(
        static_cast<unsigned long>(kContext));
    const unsigned long long kSavedRsp =
        kImage->saved.user_rsp;  // NOLINT(clang-analyzer-optin.*) the window is mapped in main
    const bool kRegisters = frame.user_rsp == kReturnSlot && frame.rcx == kHandlerWord &&
                            frame.rdi == static_cast<unsigned long long>(kSigInt) && frame.rax == 0;
    const bool kStack = kSavedRsp == original_rsp && kImage->old_blocked.raw == 0 &&
                        *cinux::base::PtrAt<const unsigned long long>(
                            static_cast<unsigned long>(kReturnSlot)) == SignalTrampolineAddress();
    return kRegisters && kStack;
}

TEST("signal tables: the catchable set excludes kill, stop and the outside") {
    ASSERT_TRUE(!SignalCatchable(kSigKill));
    ASSERT_TRUE(!SignalCatchable(kSigStop));
    ASSERT_TRUE(!SignalCatchable(0));
    ASSERT_TRUE(!SignalCatchable(cinux::syscall::kSignalCount + 1));
    ASSERT_TRUE(SignalCatchable(kSigInt));
    ASSERT_TRUE(SignalCatchable(kSigTerm));
    ASSERT_TRUE(SignalCatchable(kSigChld));
}

TEST("signal tables: the blockable set answers the same two exceptions") {
    ASSERT_TRUE(!cinux::proc::SignalBlockable(kSigKill));
    ASSERT_TRUE(!cinux::proc::SignalBlockable(kSigStop));
    ASSERT_TRUE(cinux::proc::SignalBlockable(kSigUsr1));
}

TEST("signal tables: terminate and ignore split the default rows") {
    ASSERT_TRUE(DefaultDisposition(kSigInt) == SignalDisposition::kTerminate);
    ASSERT_TRUE(DefaultDisposition(kSigTerm) == SignalDisposition::kTerminate);
    ASSERT_TRUE(DefaultDisposition(kSigKill) == SignalDisposition::kTerminate);
    ASSERT_TRUE(DefaultDisposition(kSigChld) == SignalDisposition::kIgnore);
    ASSERT_TRUE(DefaultDisposition(kSigUsr1) == SignalDisposition::kIgnore);
    ASSERT_TRUE(DefaultDisposition(kSigUsr2) == SignalDisposition::kIgnore);
}

TEST("signal tables: continue and stop own the scheduling rows") {
    ASSERT_TRUE(DefaultDisposition(kSigCont) == SignalDisposition::kContinue);
    ASSERT_TRUE(DefaultDisposition(kSigStop) == SignalDisposition::kStop);
    ASSERT_TRUE(DefaultDisposition(kSigTstp) == SignalDisposition::kStop);
    ASSERT_TRUE(DefaultDisposition(kSigTtin) == SignalDisposition::kStop);
    ASSERT_TRUE(DefaultDisposition(kSigTtou) == SignalDisposition::kStop);
}

TEST("signal send: bad numbers refuse and zombies shrug") {
    cinux::proc::Task target;
    target.state = TaskState::kReady;
    ASSERT_TRUE(!SendSignal(target, 0));
    ASSERT_TRUE(!SendSignal(target, cinux::syscall::kSignalCount + 1));
    ASSERT_TRUE(target.signals->pending.raw == 0);

    target.state = TaskState::kZombie;
    ASSERT_TRUE(SendSignal(target, kSigKill));
    ASSERT_TRUE(target.signals->pending.raw == 0);
}

TEST("signal waits: default-ignored signals do not interrupt but caught signals do") {
    cinux::proc::Task target;
    target.state = TaskState::kReady;
    ASSERT_TRUE(SendSignal(target, kSigChld));
    ASSERT_TRUE(!cinux::proc::HasPendingSignal(target));
    ASSERT_TRUE(target.signals->pending.has(bit_for(kSigChld)));
    target.signals->actions[kSigChld - 1].handler = kHandlerWord;
    ASSERT_TRUE(cinux::proc::HasPendingSignal(target));
    target.signals->blocked = bit_for(kSigChld);
    ASSERT_TRUE(!cinux::proc::HasPendingSignal(target));
    target.signals->blocked = {};
    target.signals->actions[kSigChld - 1].handler = kSignalIgnore;
    ASSERT_TRUE(!cinux::proc::HasPendingSignal(target));
    ASSERT_TRUE(SendSignal(target, kSigTerm));
    ASSERT_TRUE(cinux::proc::HasPendingSignal(target));
}

TEST("signal send: an ignored signal drops, anything else parks a bit") {
    cinux::proc::Task target;
    target.state                                  = TaskState::kReady;
    target.signals->actions[kSigUsr1 - 1].handler = kSignalIgnore;
    ASSERT_TRUE(SendSignal(target, kSigUsr1));
    ASSERT_TRUE(target.signals->pending.raw == 0);

    ASSERT_TRUE(SendSignal(target, kSigInt));
    ASSERT_TRUE(target.signals->pending.has(bit_for(kSigInt)));
}

TEST("signal delivery: an ignored signal evaporates on the return path") {
    World world(700);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigUsr1 - 1].handler = kSignalIgnore;
        SendSignal(site.alpha, kSigUsr1);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(!world.rewrote);
    ASSERT_TRUE(world.alpha.signals->pending.raw == 0);
}

TEST("signal delivery: a blocked signal stays parked until the mask opens") {
    World world(800);
    world.body = [](World& site) {
        site.alpha.signals->blocked = bit_for(kSigInt);
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(!world.rewrote);
    ASSERT_TRUE(world.alpha.signals->pending.has(bit_for(kSigInt)));
}

TEST("signal delivery: a default terminate exits carrying the number") {
    World world(900);
    world.body = [](World& site) {
        SendSignal(site.alpha, kSigTerm);
        site.rewrote = DeliverPendingSignals(site.frame);
    };
    world.run();
    ASSERT_TRUE(!world.rewrote);
    ASSERT_TRUE(world.alpha.exit_code == kSigTerm);
}

TEST("signal delivery: masked wait delivers before restoring the caller mask") {
    World world(990);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigInt - 1].handler = kHandlerWord;
        site.frame.user_rsp                              = g_fake_rsp;
        SendSignal(site.alpha, kSigInt);
        cinux::proc::FinishSignalWait(site.alpha, bit_for(kSigInt));
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(!world.alpha.signals->wait_restore_pending);
    const auto  kContext = (g_fake_rsp - 128 - sizeof(cinux::arch::SigReturnContext)) & ~0xFULL;
    const auto* context  = cinux::base::PtrAt<const cinux::arch::SigReturnContext>(kContext);
    ASSERT_TRUE(context->old_blocked.has(bit_for(kSigInt)));
    ASSERT_TRUE(world.alpha.signals->blocked.has(bit_for(kSigInt)));
}

TEST("sigsuspend: validates arguments without changing the blocked set") {
    World world(995);
    world.body = [](World& site) {
        site.alpha.signals->blocked = bit_for(kSigInt);
        SyscallFrame call{};
        call.rsi = sizeof(SigSet) - 1;
        site.first_ok = cinux::syscall::HandleRtSigsuspend(call) == -cinux::syscall::kEinval;
        call.rsi = sizeof(SigSet);
        site.second_ok = cinux::syscall::HandleRtSigsuspend(call) == -cinux::syscall::kEfault &&
                         site.alpha.signals->blocked.raw == bit_for(kSigInt).raw;
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.second_ok);
}

TEST("sigsuspend: pending signal uses temporary mask then sigreturn restores original") {
    World world(996);
    world.body = [](World& site) {
        site.alpha.signals->blocked = bit_for(kSigInt);
        site.alpha.signals->actions[kSigInt - 1].handler = kHandlerWord;
        SendSignal(site.alpha, kSigInt);
        const SigSet temporary = bit_for(kSigKill) | bit_for(kSigStop);
        SyscallFrame call{};
        call.rdi = reinterpret_cast<unsigned long long>(&temporary);
        call.rsi = sizeof(SigSet);
        site.first_ok = cinux::syscall::HandleRtSigsuspend(call) == -cinux::syscall::kEintr &&
                        site.alpha.signals->blocked.raw == 0 &&
                        site.alpha.signals->wait_restore_pending;
        site.frame.user_rsp = g_fake_rsp;
        site.frame.rax = static_cast<unsigned long long>(-cinux::syscall::kEintr);
        site.rewrote = DeliverPendingSignals(site.frame);
        const auto context = (g_fake_rsp - 128 - sizeof(cinux::arch::SigReturnContext)) & ~0xFULL;
        site.frame.user_rsp = context;
        site.second_ok = cinux::syscall::HandleRtSigreturn(site.frame) == -cinux::syscall::kEintr &&
                         site.alpha.signals->blocked.raw == bit_for(kSigInt).raw;
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.second_ok);
}

TEST("signal delivery: a custom handler rewrites the frame onto its stack") {
    World world(1000);
    world.body = [](World& site) {
        SigAction& action   = site.alpha.signals->actions[kSigInt - 1];
        action.handler      = kHandlerWord;
        action.mask         = bit_for(kSigUsr1);
        site.frame.user_rsp = g_fake_rsp;
        site.frame.rax      = 7;
        site.frame.rcx      = 0xDEADULL;
        site.frame.rdi      = 99;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(frame_says(world.frame, g_fake_rsp));
    ASSERT_TRUE(world.alpha.signals->pending.raw == 0);
    ASSERT_TRUE(world.alpha.signals->blocked.has(bit_for(kSigUsr1)));
    ASSERT_TRUE(world.alpha.signals->blocked.has(bit_for(kSigInt)));
}

TEST("signal delivery: an action promising a restorer returns to it, not the trampoline") {
    constexpr unsigned long kRestorerWord = 0x0000000000402000UL;
    World                   world(1025);
    world.body = [](World& site) {
        SigAction& action   = site.alpha.signals->actions[kSigInt - 1];
        action.handler      = kHandlerWord;
        action.flags        = cinux::syscall::kSaRestorer | cinux::syscall::kSaRestart;
        action.restorer     = kRestorerWord;
        site.frame.user_rsp = g_fake_rsp;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    const unsigned long long kContext =
        (g_fake_rsp - 128 - sizeof(cinux::arch::SigReturnContext)) & ~0xFULL;
    const unsigned long long kReturnSlot = kContext - 8;
    ASSERT_EQ(
        *cinux::base::PtrAt<const unsigned long long>(static_cast<unsigned long>(kReturnSlot)),
        kRestorerWord);
    ASSERT_EQ(world.frame.rcx, kHandlerWord);
    ASSERT_EQ(world.frame.user_rsp, kReturnSlot);
    ASSERT_NE(kRestorerWord, cinux::proc::SignalTrampolineAddress());
}

TEST("signal delivery: without the restorer flag the kernel trampoline keeps the slot") {
    World world(1037);
    world.body = [](World& site) {
        SigAction& action   = site.alpha.signals->actions[kSigInt - 1];
        action.handler      = kHandlerWord;
        action.flags        = cinux::syscall::kSaRestart;
        action.restorer     = 0x0000000000402000UL;
        site.frame.user_rsp = g_fake_rsp;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    const unsigned long long kContext =
        (g_fake_rsp - 128 - sizeof(cinux::arch::SigReturnContext)) & ~0xFULL;
    const unsigned long long kReturnSlot = kContext - 8;
    ASSERT_EQ(
        *cinux::base::PtrAt<const unsigned long long>(static_cast<unsigned long>(kReturnSlot)),
        cinux::proc::SignalTrampolineAddress());
}

TEST("signal delivery: handler return restores registers, mask and the interrupted red zone") {
    World world(1050);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigChld - 1].handler = kHandlerWord;
        site.frame.user_rsp                               = g_fake_rsp - 8;
        site.frame.rax                                    = 7;
        site.frame.rcx                                    = 0x401234;
        site.frame.r11                                    = 0x202;
        site.frame.rbx                                    = 0x12345678;
        site.alpha.signals->blocked                       = bit_for(kSigUsr1);
        const SyscallFrame kBefore                        = site.frame;
        auto* const        kRedZone = cinux::base::PtrAt<unsigned char>(site.frame.user_rsp - 128);
        cinux::base::SetBytes(kRedZone, 0xA5, 128);
        SendSignal(site.alpha, kSigChld);
        site.rewrote  = DeliverPendingSignals(site.frame);
        site.first_ok = true;
        for (unsigned int index = 0; index < 128; ++index) {
            site.first_ok = site.first_ok && kRedZone[index] == 0xA5;
        }
        // A normal handler may push below its return address. RET then
        // leaves rsp at the saved context, without a pointer indirection.
        *cinux::base::PtrAt<unsigned long long>(site.frame.user_rsp - 8) = 0xBAD;
        site.frame.user_rsp += 8;
        site.frame.rax            = 15;
        const long long kRestored = cinux::syscall::HandleRtSigreturn(site.frame);
        site.second_ok = kRestored == 7 &&
                         cinux::base::EqualBytes(&site.frame, &kBefore, sizeof(kBefore)) &&
                         site.alpha.signals->blocked.raw == bit_for(kSigUsr1).raw;
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.second_ok);
    ASSERT_EQ(world.alpha.exit_code, 0);
}

TEST("signal syscall: musl's four-word action preserves flags, restorer and mask") {
    World world(1075);
    world.body = [](World& site) {
        unsigned long long record[4] = {
            kHandlerWord,
            cinux::syscall::kSaRestart,
            0x402000,
            bit_for(kSigUsr1).raw,
        };
        unsigned long long old[4] = {};
        SyscallFrame       call{};
        call.rdi                = kSigChld;
        call.rsi                = reinterpret_cast<unsigned long long>(record);
        call.rdx                = reinterpret_cast<unsigned long long>(old);
        call.r10                = sizeof(SigSet);
        const long long  kSet   = cinux::syscall::HandleRtSigaction(call);
        const SigAction& action = site.alpha.signals->actions[kSigChld - 1];
        site.first_ok = kSet == 0 && action.handler == record[0] && action.flags == record[1] &&
                        action.restorer == record[2] && action.mask.raw == record[3];
        call.rsi      = 0;
        const long long kGet = cinux::syscall::HandleRtSigaction(call);
        site.second_ok       = kGet == 0 && cinux::base::EqualBytes(record, old, sizeof(record));
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.second_ok);
}

TEST("signal delivery: resethand reverts the action once it has run") {
    World world(1100);
    world.body = [](World& site) {
        SigAction& action   = site.alpha.signals->actions[kSigInt - 1];
        action.handler      = kHandlerWord;
        action.flags        = kSaResethand;
        site.frame.user_rsp = g_fake_rsp;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.alpha.signals->actions[kSigInt - 1].handler == kSignalDefault);
}

TEST("signal delivery: a delivery that cannot fit the stack window kills") {
    World world(1200);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigInt - 1].handler = kHandlerWord;
        site.frame.user_rsp                              = cinux::mm::kUserStackBottom - 0x100UL;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
    };
    world.run();
    ASSERT_TRUE(!world.rewrote);
    ASSERT_EQ(world.alpha.exit_code, cinux::syscall::kSigSegv);
}

TEST("signal delivery: SIGCHLD returns through a stack slid below the old window") {
    World                   world(1250);
    constexpr unsigned long kSlide      = 4UL * 1024UL * 1024UL;
    const unsigned long     kShiftedRsp = g_fake_rsp - kSlide;
    const unsigned long     kPage       = kShiftedRsp & ~(cinux::arch::page::kSize - 1);
    void* const             kWindow = cinux::base::PtrAt<void>(kPage - cinux::arch::page::kSize);
    constexpr unsigned long kWindowBytes = 2 * cinux::arch::page::kSize;
    ASSERT_TRUE(mmap(kWindow, kWindowBytes, PROT_READ | PROT_WRITE,
                     MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == kWindow);
    world.alpha.vmas->teardown();
    cinux::mm::VmaRegion stack{};
    stack.start    = cinux::mm::kUserStackBottom - kSlide;
    stack.end      = cinux::mm::kUserStackTop - kSlide;
    stack.kind     = cinux::mm::VmaKind::kStack;
    stack.readable = true;
    stack.writable = true;
    ASSERT_TRUE(world.alpha.vmas->register_range(stack).ok());
    world.frame.user_rsp = kShiftedRsp;
    world.body           = [](World& site) {
        site.alpha.signals->actions[kSigChld - 1].handler = kHandlerWord;
        const auto kBefore                                = site.frame.user_rsp;
        SendSignal(site.alpha, kSigChld);
        site.rewrote = DeliverPendingSignals(site.frame);
        if (site.rewrote) {
            site.first_ok = site.frame.rdi == kSigChld && (site.frame.user_rsp & 0xFULL) == 8;
            site.frame.user_rsp += sizeof(unsigned long long);
            site.second_ok = cinux::syscall::HandleRtSigreturn(site.frame) == 0 &&
                             site.frame.user_rsp == kBefore;
            site.finish();
        }
    };
    world.run();
    munmap(kWindow, kWindowBytes);
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.second_ok);
    ASSERT_EQ(world.alpha.exit_code, 0);
}

TEST("signal delivery: the registered guard rejects SIGCHLD with SIGSEGV") {
    World world(1275);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigChld - 1].handler = kHandlerWord;
        site.frame.user_rsp = cinux::mm::kUserStackBottom + cinux::arch::page::kSize;
        SendSignal(site.alpha, kSigChld);
        site.rewrote = DeliverPendingSignals(site.frame);
    };
    world.run();
    ASSERT_FALSE(world.rewrote);
    ASSERT_EQ(world.alpha.exit_code, cinux::syscall::kSigSegv);
}

TEST("signal return: an aligned context on the registered guard is rejected") {
    World world(1280);
    world.body = [](World& site) {
        site.frame.user_rsp = cinux::mm::kUserStackBottom;
        cinux::syscall::HandleRtSigreturn(site.frame);
    };
    world.run();
    ASSERT_EQ(world.alpha.exit_code, cinux::syscall::kSigSegv);
}

void check_registry_identity(cinux::proc::Task& expected) {
    bool       matches  = false;
    const bool kVisited = cinux::proc::Scheduler::self().with_task(
        expected.pid, [&](cinux::proc::Task& target) { matches = &target == &expected; });
    ASSERT_TRUE(kVisited);
    ASSERT_TRUE(matches);
}

TEST("signal scheduler: guarded lookup visits seated tasks and nobody else") {
    World world(1300);
    check_registry_identity(world.alpha);
    check_registry_identity(world.beta);
    bool visited = false;
    ASSERT_FALSE(cinux::proc::Scheduler::self().with_task(
        9999, [&]([[maybe_unused]] cinux::proc::Task& target) { visited = true; }));
    ASSERT_FALSE(visited);
}

TEST("signal pairs: an exit marks the parent's pending chld") {
    World world(1400);
    world.run();
    ASSERT_TRUE(world.kin.signals->pending.has(bit_for(kSigChld)));
    ASSERT_TRUE(world.kin.signals->actions[kSigChld - 1].handler == kSignalDefault);
}

TEST("wait groups: wanted zero keeps to the caller's own group") {
    World world(1500);
    world.seed_pair(world.chief, 0, 7777);
    world.seat_chief(0);
    world.chief.pgid   = world.chief.pid;
    world.extra_a.pgid = world.chief.pid;
    world.body_task    = &world.chief;
    world.body         = [](World& site) {
        site.first_ok = site.wait_into(0, false, site.first);
        site.third_ok = site.wait_into(0, true, site.third);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_EQ(world.first.pid, world.extra_a.pid);
    ASSERT_TRUE(!world.third_ok);
}

TEST("wait groups: below minus one names the group at minus wanted") {
    World world(1600);
    world.seed_pair(world.chief, 8888, 7777);
    world.seat_chief(9999);
    world.body_task = &world.chief;
    world.body      = [](World& site) {
        site.first_ok  = site.wait_into(-8888, false, site.first);
        site.third_ok  = site.wait_into(-8888, true, site.third);
        site.second_ok = site.wait_into(-1, false, site.second);
        site.fourth_ok = site.wait_into(-8888, true, site.fourth);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_EQ(world.first.pid, world.extra_a.pid);
    ASSERT_TRUE(!world.third_ok);
    ASSERT_TRUE(world.second_ok);
    ASSERT_EQ(world.second.pid, world.extra_b.pid);
    ASSERT_TRUE(!world.fourth_ok);
}

TEST("wait no-hang: a living child answers zero instead of parking") {
    World world(1700);
    world.seat_chief(5);
    world.seed_pair(world.chief, 5, 5);
    world.body_task = &world.chief;
    world.body      = [](World& site) {
        site.first_ok = site.wait_into(-1, true, site.first);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_EQ(world.first.pid, 0ULL);
}

TEST("stop and cont: a queued task stands stopped the moment stop lands") {
    World world(1800);
    world.body = [](World& site) {
        SendSignal(site.beta, kSigStop);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.beta.state == TaskState::kStopped);
    ASSERT_TRUE(world.beta.signals->pending.has(bit_for(kSigStop)));
}

TEST("stop and cont: a continue puts the halted task back on the queue") {
    World world(1900);
    world.body = [](World& site) {
        SendSignal(site.beta, kSigStop);
        SendSignal(site.beta, kSigCont);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.beta.state == TaskState::kZombie);
    ASSERT_TRUE(world.beta.signals->pending.has(bit_for(kSigCont)));
    ASSERT_TRUE(world.kin.signals->pending.has(bit_for(kSigChld)));
}

TEST("stop and cont: a continue sweeps the pending stop-class bits") {
    World world(2000);
    world.body = [](World& site) {
        SendSignal(site.beta, kSigStop);
        SendSignal(site.beta, kSigTstp);
        SendSignal(site.beta, kSigTtin);
        SendSignal(site.beta, kSigTtou);
        SendSignal(site.beta, kSigCont);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(!world.beta.signals->pending.has(bit_for(kSigStop)));
    ASSERT_TRUE(!world.beta.signals->pending.has(bit_for(kSigTstp)));
    ASSERT_TRUE(!world.beta.signals->pending.has(bit_for(kSigTtin)));
    ASSERT_TRUE(!world.beta.signals->pending.has(bit_for(kSigTtou)));
    ASSERT_TRUE(world.beta.signals->pending.has(bit_for(kSigCont)));
    ASSERT_TRUE(world.beta.state == TaskState::kZombie);
}

TEST("stop and cont: kill wakes the halted task, a plain term stays parked") {
    World world(2100);
    world.body = [](World& site) {
        SendSignal(site.beta, kSigStop);
        SendSignal(site.beta, kSigTerm);
        SendSignal(site.beta, kSigKill);
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.beta.signals->pending.has(bit_for(kSigTerm)));
    ASSERT_TRUE(world.beta.signals->pending.has(bit_for(kSigKill)));
    ASSERT_TRUE(world.beta.state == TaskState::kZombie);
}

TEST("stop delivery: the halting stop consumes itself and halts mid-delivery") {
    World world(2200);
    world.body = [](World& site) {
        SendSignal(site.alpha, kSigStop);
        site.rewrote = DeliverPendingSignals(site.frame);
    };
    world.run();
    ASSERT_TRUE(!world.rewrote);
    ASSERT_TRUE(world.alpha.signals->pending.raw == 0);
    ASSERT_TRUE(world.alpha.state == TaskState::kStopped);
    ASSERT_TRUE(world.beta.state == TaskState::kZombie);
}

TEST("signal tables: a forked state copies actions and mask, not pending") {
    cinux::proc::SignalState parent;
    parent.actions[kSigInt - 1].handler = kSignalIgnore;
    parent.blocked                      = bit_for(kSigUsr1);
    parent.pending                      = bit_for(kSigChld);
    auto child                          = cinux::proc::CloneSignalState(parent);
    ASSERT_TRUE(child.holds());
    ASSERT_TRUE(child->actions[kSigInt - 1].handler == kSignalIgnore);
    ASSERT_TRUE(child->blocked.has(bit_for(kSigUsr1)));
    ASSERT_TRUE(child->pending.raw == 0);
    child->blocked = {};
    ASSERT_TRUE(parent.blocked.has(bit_for(kSigUsr1)));
}

TEST("signal tables: a CLONE_SIGHAND pair answers one action table") {
    cinux::proc::Task maker;
    cinux::proc::Task member;
    member.signals                              = maker.signals;
    maker.signals->actions[kSigInt - 1].handler = kSignalIgnore;
    ASSERT_TRUE(member.signals->actions[kSigInt - 1].handler == kSignalIgnore);
    member.signals->blocked = bit_for(kSigUsr1);
    ASSERT_TRUE(maker.signals->blocked.has(bit_for(kSigUsr1)));
}

}  // namespace

int main() {
    constexpr unsigned long kWindowBytes = 2UL * cinux::arch::page::kSize;
    constexpr unsigned long kStep        = 64UL * 1024UL;
    constexpr unsigned long kKeepClear   = 64UL * 1024UL;
    for (unsigned long top = cinux::mm::kUserStackBottom + kStep;
         top <= cinux::mm::kUserStackTop - kKeepClear; top += kStep) {
        void* const kWindow = cinux::base::PtrAt<void>(top - kWindowBytes);
        if (mmap(kWindow, kWindowBytes, PROT_READ | PROT_WRITE,
                 MAP_FIXED_NOREPLACE | MAP_PRIVATE | MAP_ANONYMOUS, -1, 0) == kWindow) {
            g_fake_rsp = static_cast<unsigned long long>(top - 0x400UL);
            return cinux::test::RunAll();
        }
    }
    return 3;
}

TEST("signal delivery: SA_NODEFER leaves the delivered signal unblocked") {
    World world(992);
    world.body = [](World& site) {
        auto& action        = site.alpha.signals->actions[kSigInt - 1];
        action.handler      = kHandlerWord;
        action.flags        = cinux::syscall::kSaNodefer;
        site.frame.user_rsp = g_fake_rsp;
        SendSignal(site.alpha, kSigInt);
        site.rewrote = DeliverPendingSignals(site.frame);
        cinux::proc::Scheduler::self().exit_current();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_FALSE(world.alpha.signals->blocked.has(bit_for(kSigInt)));
}

TEST("signal delivery: siginfo has sender identity and Linux ucontext edits survive sigreturn") {
    World world(1500);
    world.body = [](World& site) {
        auto& action        = site.alpha.signals->actions[kSigUsr1 - 1];
        action.handler      = kHandlerWord;
        action.flags        = cinux::syscall::kSaSiginfo;
        site.alpha.uid      = 123;
        site.frame.user_rsp = g_fake_rsp;
        site.frame.rcx      = 0x401234;
        site.frame.r11      = 0x202;
        site.frame.rax      = 7;
        SendSignal(site.alpha, kSigUsr1);
        site.rewrote = DeliverPendingSignals(site.frame);
        if (site.frame.rsi == 0 || site.frame.rdx == 0) {
            site.finish();
            return;
        }
        auto* info    = reinterpret_cast<const unsigned int*>(site.frame.rsi);
        auto* context = reinterpret_cast<cinux::arch::SignalUserContext*>(site.frame.rdx);
        site.first_ok = info[0] == kSigUsr1 && info[2] == 0 && info[4] == site.alpha.tgid &&
                        info[5] == 123 && context->registers[15] == g_fake_rsp &&
                        context->registers[16] == 0x401234;
        context->registers[13] = 99;
        context->mask[0]       = bit_for(kSigUsr2).raw;
        site.frame.user_rsp += 8;
        site.second_ok = cinux::syscall::HandleRtSigreturn(site.frame) == 99 &&
                         site.frame.rax == 99 && site.frame.rcx == 0x401234 &&
                         site.alpha.signals->blocked.raw == bit_for(kSigUsr2).raw;
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.second_ok);
}

TEST("signal delivery: alternate stack nests and cannot be replaced while executing on it") {
    World world(1501);
    world.body = [](World& site) {
        alignas(16) unsigned char alternate[16384]{};
        struct Stack {
            unsigned long long pointer;
            unsigned           flags, padding;
            unsigned long long size;
        };
        Stack stack{reinterpret_cast<unsigned long long>(alternate), 0, 0, sizeof(alternate)};
        Stack old{};
        SyscallFrame call{};
        call.rdi            = reinterpret_cast<unsigned long long>(&stack);
        call.rsi            = reinterpret_cast<unsigned long long>(&old);
        call.user_rsp       = g_fake_rsp;
        site.first_ok       = cinux::syscall::HandleSigaltstack(call) == 0 && old.flags == 2;
        auto& action        = site.alpha.signals->actions[kSigUsr1 - 1];
        action.handler      = kHandlerWord;
        action.flags        = cinux::syscall::kSaOnstack | cinux::syscall::kSaNodefer;
        site.frame.user_rsp = g_fake_rsp;
        SendSignal(site.alpha, kSigUsr1);
        site.rewrote     = DeliverPendingSignals(site.frame);
        const auto outer = site.frame.user_rsp;
        site.second_ok   = cinux::proc::OnSignalStack(site.alpha, outer);
        call.user_rsp    = outer;
        call.rdi         = 0;
        site.second_ok =
            site.second_ok && cinux::syscall::HandleSigaltstack(call) == 0 && old.flags == 1;
        call.rdi = reinterpret_cast<unsigned long long>(&stack);
        site.second_ok =
            site.second_ok && cinux::syscall::HandleSigaltstack(call) == -cinux::syscall::kEperm;
        SendSignal(site.alpha, kSigUsr1);
        site.third_ok = DeliverPendingSignals(site.frame) && site.frame.user_rsp < outer &&
                        cinux::proc::OnSignalStack(site.alpha, site.frame.user_rsp);
        site.frame.user_rsp += 8;
        cinux::syscall::HandleRtSigreturn(site.frame);
        site.third_ok = site.third_ok && site.frame.user_rsp == outer;
        site.frame.user_rsp += 8;
        cinux::syscall::HandleRtSigreturn(site.frame);
        site.fourth_ok =
            site.frame.user_rsp == g_fake_rsp && site.alpha.signal_stack.size == sizeof(alternate);
        stack.flags    = 2;
        call.user_rsp  = g_fake_rsp;
        site.fourth_ok = site.fourth_ok && cinux::syscall::HandleSigaltstack(call) == 0 &&
                         site.alpha.signal_stack.size == 0;
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.second_ok);
    ASSERT_TRUE(world.third_ok);
    ASSERT_TRUE(world.fourth_ok);
}

TEST("signal delivery: sigreturn restores the interrupted FPU image and refuses reserved MXCSR") {
    World world(1502);
    world.body = [](World& site) {
        auto& action        = site.alpha.signals->actions[kSigUsr1 - 1];
        action.handler      = kHandlerWord;
        site.frame.user_rsp = g_fake_rsp;
        cinux::arch::SaveFpu(site.alpha.entry_fpu);
        site.alpha.entry_fpu.words[20] = 0x123456789abcdefULL;
        site.alpha.fpu_gate_depth      = 1;
        SendSignal(site.alpha, kSigUsr1);
        site.rewrote                   = DeliverPendingSignals(site.frame);
        site.alpha.entry_fpu.words[20] = 0;
        site.frame.user_rsp += 8;
        cinux::syscall::HandleRtSigreturn(site.frame);
        site.first_ok = site.alpha.entry_fpu.words[20] == 0x123456789abcdefULL;
        SendSignal(site.alpha, kSigUsr1);
        DeliverPendingSignals(site.frame);
        auto* image = reinterpret_cast<cinux::arch::SigReturnContext*>(site.frame.user_rsp + 8);
        image->fpu.words[3] |= 0x80000000ULL;
        site.frame.user_rsp += 8;
        cinux::syscall::HandleRtSigreturn(site.frame);
    };
    world.run();
    ASSERT_TRUE(world.rewrote);
    ASSERT_TRUE(world.first_ok);
    ASSERT_EQ(world.alpha.exit_code, static_cast<long long>(cinux::syscall::kSigSegv));
}

TEST("signal delivery: SIGCHLD identifies exited killed stopped and continued children") {
    World world(1503);
    world.body = [](World& site) {
        site.alpha.signals->actions[kSigChld - 1].handler = kHandlerWord;
        site.alpha.signals->actions[kSigChld - 1].flags   = cinux::syscall::kSaSiginfo;
        cinux::proc::Task child;
        child.tgid    = 1234;
        child.uid     = 456;
        site.first_ok = true;
        for (const int code : {1, 2, 5, 6}) {
            child.state            = code == 5   ? TaskState::kStopped
                                     : code == 6 ? TaskState::kReady
                                                 : TaskState::kZombie;
            child.wait_stop_signal = kSigTstp;
            child.wait_continued   = code == 6;
            child.exit_code        = code == 1 ? 77 << 8 : kSigTerm;
            site.frame.user_rsp    = g_fake_rsp;
            cinux::proc::SendChildSignal(site.alpha, child);
            if (!DeliverPendingSignals(site.frame)) {
                site.first_ok = false;
                break;
            }
            const auto*    info   = reinterpret_cast<const unsigned int*>(site.frame.rsi);
            const unsigned status = code == 1   ? 77
                                    : code == 2 ? kSigTerm
                                    : code == 5 ? kSigTstp
                                                : kSigCont;
            site.first_ok         = site.first_ok && info[0] == kSigChld &&
                                    info[2] == static_cast<unsigned>(code) && info[4] == 1234 &&
                                    info[5] == 456 && info[6] == status;
            site.frame.user_rsp += 8;
            cinux::syscall::HandleRtSigreturn(site.frame);
        }
        site.finish();
    };
    world.run();
    ASSERT_TRUE(world.first_ok);
}
