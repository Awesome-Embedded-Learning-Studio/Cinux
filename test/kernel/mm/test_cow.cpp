#include "cinux/addr.hpp"
#include "cinux/assert.hpp"
#include "cinux/literal_types.hpp"
#include "cinux/ptr.hpp"
#include "framework_kernel.hpp"
#include "kernel/arch/isr.hpp"
#include "kernel/arch/page_entry.hpp"
#include "kernel/arch/space_control.hpp"
#include "kernel/arch/x86_64/registers.hpp"
#include "kernel/mm/address_space.hpp"
#include "kernel/mm/cow.hpp"
#include "kernel/mm/layout.hpp"
#include "kernel/mm/page_walk.hpp"
#include "kernel/mm/pmm.hpp"
#include "kernel/mm/pmm_config.hpp"
#include "kernel/mm/vmm.hpp"
#include "test_assert.hpp"
#include "test_case.hpp"  // NOLINT(misc-include-cleaner) consumed by the TEST() macro body

namespace {

using cinux::base::operator""_KiB;

void arm_write_protect() {
    cinux::arch::WriteCr0(cinux::arch::ReadCr0() | cinux::arch::kCr0WriteProtect);
}

/// These cases write shared frames from kernel mode, where no task owns
/// the address, so the task-door resolver the production path seats would
/// decline. Seat the engine itself on the arch's page-fault door.
void seat_cow() {
    cinux::arch::isr::InstallPageFaultResolver(&cinux::mm::cow::TryResolvePageFault);
}

void map_shared(const cinux::mm::AddressSpace& space, unsigned long spot,
                const cinux::base::PhysAddr& frame) {
    cinux::base::safety::Check(space.map_user(spot, frame.raw), "cow test map failed");
    cinux::base::safety::Check(cinux::mm::cow::MarkPageShared(space.root(), spot),
                               "cow test mark failed");
}

/// The three terms one leaf's sharing state names, for the table below.
struct LeafWants {
    bool cow;
    bool writable;
    bool no_exec;
};

void assert_leaf_terms(unsigned long root, unsigned long spot, LeafWants wants) {
    cinux::mm::KernelTables       world;
    const cinux::mm::walk::SlotAt kSlot = cinux::mm::walk::FindSlot(world, root, spot);
    ASSERT_TRUE(kSlot.entry != nullptr);
    ASSERT_TRUE(kSlot.entry->has(cinux::arch::page::kCow) == wants.cow);
    ASSERT_TRUE(kSlot.entry->has(cinux::arch::page::kWritable) == wants.writable);
    ASSERT_TRUE(kSlot.entry->has(cinux::arch::page::kNoExec) == wants.no_exec);
}

TEST("cow: a shared write earns a private copy, company keeps the original") {
    seat_cow();
    arm_write_protect();
    auto&                   ledger  = cinux::mm::Pmm::self();
    const unsigned long     kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace space;
    ASSERT_TRUE(space.init());
    const cinux::base::PhysAddr kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame != cinux::base::PhysAddr{});
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(cinux::mm::DirectMapVirt(kFrame.raw)) = 0x1111ULL;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const unsigned long kSpotA = cinux::mm::kUserNullTop + 64_KiB;
    const unsigned long kSpotB = cinux::mm::kUserNullTop + 128_KiB;
    map_shared(space, kSpotA, kFrame);
    map_shared(space, kSpotB, kFrame);
    space.activate();
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(kSpotA) = 0xCAFEULL;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    ASSERT_EQ(*cinux::base::PtrAt<unsigned long long>(kSpotA), 0xCAFEULL);
    ASSERT_EQ(*cinux::base::PtrAt<unsigned long long>(kSpotB), 0x1111ULL);
    // A sibling may already have entered on the former read-only PTE.
    ASSERT_TRUE(cinux::mm::cow::TryResolvePageFault(
        kSpotA, cinux::arch::isr::kFaultWasWrite | cinux::arch::isr::kFaultProtection));
    ASSERT_FALSE(cinux::mm::cow::TryResolvePageFault(
        kSpotA, cinux::arch::isr::kFaultWasWrite | cinux::arch::isr::kFaultReserved));
    cinux::arch::LoadCr3(cinux::mm::KernelPageRoot());
    space.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

TEST("cow: the no-execute bit survives sharing and the private copy") {
    seat_cow();
    arm_write_protect();
    auto&                   ledger  = cinux::mm::Pmm::self();
    const unsigned long     kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace space;
    ASSERT_TRUE(space.init());
    const cinux::base::PhysAddr kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame != cinux::base::PhysAddr{});
    const unsigned long            kSpotA     = cinux::mm::kUserNullTop + 320_KiB;
    const unsigned long            kSpotB     = cinux::mm::kUserNullTop + 384_KiB;
    const cinux::arch::page::Entry kDataTerms = cinux::arch::page::UserLeafTerms(true, false);
    cinux::base::safety::Check(space.map_user(kSpotA, kFrame.raw, kDataTerms), "nx map failed");
    cinux::base::safety::Check(space.map_user(kSpotB, kFrame.raw, kDataTerms), "nx map failed");
    cinux::base::safety::Check(cinux::mm::cow::MarkPageShared(space.root(), kSpotA),
                               "nx mark failed");
    cinux::base::safety::Check(cinux::mm::cow::MarkPageShared(space.root(), kSpotB),
                               "nx mark failed");
    assert_leaf_terms(space.root(), kSpotA, {.cow = true, .writable = false, .no_exec = true});
    space.activate();
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(kSpotA) = 0xD00DULL;
    cinux::arch::LoadCr3(cinux::mm::KernelPageRoot());
    assert_leaf_terms(space.root(), kSpotA, {.cow = false, .writable = true, .no_exec = true});
    assert_leaf_terms(space.root(), kSpotB, {.cow = true, .writable = false, .no_exec = true});
    space.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

TEST("cow: the last sharer writes in place, no frame changes hands") {
    seat_cow();
    arm_write_protect();
    auto&                   ledger  = cinux::mm::Pmm::self();
    const unsigned long     kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace space;
    ASSERT_TRUE(space.init());
    const cinux::base::PhysAddr kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame != cinux::base::PhysAddr{});
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(cinux::mm::DirectMapVirt(kFrame.raw)) = 0x2222ULL;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    const unsigned long kSpot = cinux::mm::kUserNullTop + 192_KiB;
    ASSERT_TRUE(space.map_user(kSpot, kFrame.raw));
    ASSERT_TRUE(cinux::mm::cow::MarkPageShared(space.root(), kSpot));
    const unsigned long kSeeded = ledger.free_page_count();
    space.activate();
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    *cinux::base::PtrAt<unsigned long long>(kSpot) = 0xBEEFULL;
    // NOLINTNEXTLINE(clang-analyzer-optin.core.FixedAddressDereference)
    ASSERT_EQ(*cinux::base::PtrAt<unsigned long long>(kSpot), 0xBEEFULL);
    ASSERT_EQ(ledger.free_page_count(), kSeeded);
    ASSERT_EQ(space.translate(kSpot), kFrame.raw);
    cinux::arch::LoadCr3(cinux::mm::KernelPageRoot());
    space.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

TEST("cow: allocation failure leaves both mappings and references intact") {
    auto&                   ledger  = cinux::mm::Pmm::self();
    const auto              kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace space;
    ASSERT_TRUE(space.init());
    const auto kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame != cinux::base::PhysAddr{});
    const auto kFirst  = cinux::mm::kUserNullTop + 512_KiB;
    const auto kSecond = kFirst + 4_KiB;
    map_shared(space, kFirst, kFrame);
    map_shared(space, kSecond, kFrame);

    struct Run {
        Run*                  next;
        cinux::base::PhysAddr physical;
        int                   order;
    };
    Run* held = nullptr;
    for (int order = cinux::mm::kMaxOrder; order >= 0; --order) {
        for (auto run = ledger.allocate_pages(order); run.raw != 0;
             run      = ledger.allocate_pages(order)) {
            auto* const kNode = cinux::base::PtrAt<Run>(cinux::mm::DirectMapVirt(run.raw));
            *kNode            = {.next = held, .physical = run, .order = order};
            held              = kNode;
        }
    }
    space.activate();
    const bool kRepaired = cinux::mm::cow::TryResolvePageFault(
        kFirst, cinux::arch::isr::kFaultWasWrite | cinux::arch::isr::kFaultFromUser);
    cinux::arch::LoadCr3(cinux::mm::KernelPageRoot());
    while (held != nullptr) {
        const Run kRun = *held;
        held           = kRun.next;
        ledger.free_pages(kRun.physical, kRun.order);
    }
    ASSERT_FALSE(kRepaired);
    ASSERT_EQ(ledger.frame_shares(kFrame), 2UL);
    ASSERT_EQ(space.translate(kFirst), kFrame.raw);
    ASSERT_EQ(space.translate(kSecond), kFrame.raw);
    space.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

TEST("cow: failed clone at the share limit keeps the parent reference") {
    auto&                   ledger  = cinux::mm::Pmm::self();
    const auto              kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace parent;
    ASSERT_TRUE(parent.init());
    const auto kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame != cinux::base::PhysAddr{});
    const auto kSpot = cinux::mm::kUserNullTop + 640_KiB;
    map_shared(parent, kSpot, kFrame);
    for (unsigned i = 1; i < cinux::mm::kShareCeiling; ++i) {
        ASSERT_TRUE(ledger.retain_frame(kFrame));
    }
    ASSERT_TRUE(cinux::mm::cow::CloneSharedSpace(parent) == nullptr);
    ASSERT_EQ(ledger.frame_shares(kFrame), cinux::mm::kShareCeiling);
    for (unsigned i = 1; i < cinux::mm::kShareCeiling; ++i) {
        static_cast<void>(ledger.release_frame(kFrame));
    }
    parent.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

cinux::base::PhysAddr g_retiring_frame{};
unsigned long         g_retiring_shares = 0;

void observe_retired_reference() {
    g_retiring_shares = cinux::mm::Pmm::self().frame_shares(g_retiring_frame);
}

TEST("cow: the retired frame stays referenced until the remote flush completes") {
    auto&                   ledger  = cinux::mm::Pmm::self();
    const auto              kBefore = ledger.free_page_count();
    cinux::mm::AddressSpace space;
    ASSERT_TRUE(space.init());
    const auto kFrame = ledger.allocate_page();
    ASSERT_TRUE(kFrame.raw != 0);
    const auto kFirst = cinux::mm::kUserNullTop + 704_KiB;
    map_shared(space, kFirst, kFrame);
    map_shared(space, kFirst + 4_KiB, kFrame);
    g_retiring_frame     = kFrame;
    g_retiring_shares    = 0;
    const auto kPrevious = cinux::arch::space::g_remote_flush;
    cinux::arch::space::InstallRemoteFlush(&observe_retired_reference);
    space.activate();
    const bool kRepaired =
        cinux::mm::cow::TryResolvePageFault(kFirst, cinux::arch::isr::kFaultWasWrite);
    cinux::arch::LoadCr3(cinux::mm::KernelPageRoot());
    cinux::arch::space::InstallRemoteFlush(kPrevious);
    ASSERT_TRUE(kRepaired);
    ASSERT_EQ(g_retiring_shares, 2UL);
    ASSERT_EQ(ledger.frame_shares(kFrame), 1UL);
    space.teardown();
    ASSERT_EQ(ledger.free_page_count(), kBefore);
}

TEST("cow: faults the engine cannot answer pass the question on") {
    const unsigned long      kUnmapped = cinux::mm::kUserNullTop + 256_KiB;
    const unsigned long long kUserWrite =
        cinux::arch::isr::kFaultWasWrite | cinux::arch::isr::kFaultFromUser;
    ASSERT_TRUE(!cinux::mm::cow::TryResolvePageFault(kUnmapped, kUserWrite));
    ASSERT_TRUE(!cinux::mm::cow::TryResolvePageFault(kUnmapped, 0));
    ASSERT_TRUE(!cinux::mm::cow::TryResolvePageFault(kUnmapped, cinux::arch::isr::kFaultWasWrite));
}

}  // namespace
