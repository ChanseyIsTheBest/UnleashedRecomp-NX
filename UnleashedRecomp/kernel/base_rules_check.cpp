// The checks of a build with UNLEASHED_RECOMP_SWITCH_BASE_RULES_VERIFY (tools/renut/base_rules.h): every value that a rule of
// tools/switch-base-rules.py puts in place of a guest load is compared with the load, and the load's value is used. A game
// played with such a build is the proof of the rules on this game; it is slow.
#include <stdafx.h>
#include "base_rules_check.h"

#ifdef UNLEASHED_RECOMP_BASE_RULES_VERIFY
#include <atomic>
#include <chrono>
#include <cstdio>
#include <thread>

extern "C"
{
    // (Counted without locks: a few counts are lost between threads, no difference is.)
    volatile unsigned long long g_rex_ro_checked = 0;
    volatile unsigned long long g_rex_stack_fwd_checked = 0;
    volatile unsigned long long g_rex_call_fwd_checked = 0;
}

static std::atomic<uint32_t> g_mismatches[3];

static bool Report(uint32_t kind) noexcept
{
    return g_mismatches[kind].fetch_add(1, std::memory_order_relaxed) < 40;
}

extern "C" void RexRoMismatch(unsigned address) noexcept
{
    if (Report(0))
        fprintf(stderr, "[base rules] read-only word %08X is not what the executable holds\n", address);
}

extern "C" void RexStackFwdMismatch(unsigned address) noexcept
{
    if (Report(1))
        fprintf(stderr, "[base rules] the vector at %08X is not what was stored there\n", address);
}

extern "C" void RexCallFwdMismatch(unsigned address, unsigned long long kept, unsigned long long loaded) noexcept
{
    if (Report(2))
        fprintf(stderr, "[base rules] %08X: %llX kept over a call, %llX loaded\n", address, kept, loaded);
}

void StartBaseRulesCheck()
{
    // Never detached and never destroyed: detach() throws on Horizon (perf_switch.cpp).
    static std::thread* reporter = new std::thread([]
    {
        for (;;)
        {
            std::this_thread::sleep_for(std::chrono::seconds(10));
            fprintf(stderr, "[base rules] read-only %llu checked, %u wrong; stack vectors %llu, %u; over calls %llu, %u\n", g_rex_ro_checked,
                g_mismatches[0].load(), g_rex_stack_fwd_checked, g_mismatches[1].load(), g_rex_call_fwd_checked, g_mismatches[2].load());
        }
    });
    (void)reporter;
}
#endif
