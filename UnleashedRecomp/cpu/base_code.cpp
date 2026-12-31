// What the game code of the base's generator (UNLEASHED_RECOMP_SWITCH_BASE_CODE, docs/SWITCH-DEKO3D.md, "The base's generator") asks of the
// program around it. In the base these stand in its SDK (function_dispatcher.cpp, atomic_posix.cpp, xthread.cpp) and its checks.
#ifdef UNLEASHED_RECOMP_BASE_CODE

#include <cpu/ppc_context.h>
#include <kernel/memory.h>
#include <os/logger.h>

#include <unleashed_context_check.h>

#include <atomic>
#include <cstdlib>

#ifdef UNLEASHED_RECOMP_PREDICTOR
#include <os/switch_memory_trail.h>
#endif

extern "C"
{
    // The compare-and-swap and the fences of the game's code as the PowerPC orders them (the base's defaults: 0, 0, 0).
    __attribute__((visibility("hidden"))) unsigned char g_rex_atomic_legacy_barrier = 0;
    __attribute__((visibility("hidden"))) unsigned char g_rex_guest_cas_seq_cst = 0;
    __attribute__((visibility("hidden"))) unsigned char g_rex_guest_fence_full = 0;
    __attribute__((visibility("hidden"))) unsigned char g_rex_site_cache_dirty = 0;
    // The base's store cards tell its renderer which pages the game wrote. They are off here (REX_STORE_CARDS_OFF): only the shared routines name this.
    __attribute__((visibility("hidden"))) unsigned char rex_card_groups[0x4000]{};
}

namespace
{
    std::atomic<uint32_t> g_invalidTarget{ 0 };

    // A call through a pointer that is no function of the game. The Xbox 360 would run into whatever lies there.
    [[noreturn]] void InvalidTarget(PPCContext& __restrict ctx, uint8_t*)
    {
        LOGFN_ERROR("Call of 0x{:08X}, which is no function of the game (r3 0x{:08X}, lr 0x{:08X}).",
            g_invalidTarget.load(std::memory_order_relaxed), ctx.r3.u32, uint32_t(ctx.lr));
        std::abort();
    }
}

namespace rex::runtime
{
    // A target outside the table, or without a function in it: the way out only.
    [[gnu::cold]] PPCFunc* ResolveIndirectFunction(uint32_t target)
    {
        g_invalidTarget.store(target, std::memory_order_relaxed);
        return &InvalidTarget;
    }
}

// The Xenon's hint in a loop that waits (db16cyc). This port has always left it out of the game's code: the processor's own hint, nothing more.
extern "C" void rex_spin_hint(void)
{
    __asm__ __volatile__("yield");
}

// The checked build (UNLEASHED_RECOMP_SWITCH_BASE_CODE_VERIFY): a constant the rules took out of the game's read-only data against the memory.
extern "C" void RexRoMismatch(unsigned address) noexcept
{
    static std::atomic<uint32_t> count{ 0 };
    if (count.fetch_add(1, std::memory_order_relaxed) < 16)
        LOGFN_ERROR("[base code] DIFFERENCE: 0x{:08X} does not hold the constant the game's code uses.", address);
}

#endif
