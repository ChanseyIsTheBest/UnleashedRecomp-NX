#pragma once

#include <cstdint>

// [Switch] The renut ultimate base's memory predictor, its trail (docs/SWITCH-DEKO3D.md, "The memory predictor"): the
// recompiled code writes down where its slowest loads are (REX_PF_TRAIL, one word a visit), and a thread of the lowest priority
// follows the busiest of the game's threads through what they did a frame ago and fetches what comes next there into the L2
// cache, which the cores share. It only asks for memory: it can never change what the game does, and nothing waits for it.
//
// Only in a build with UNLEASHED_RECOMP_SWITCH_PREDICTOR; else these do nothing.
namespace os::switch_memory_trail
{
    struct Settings
    {
        bool enabled = true;    // [Switch] SwitchMemoryTrail
        int32_t threads = 2;    // SwitchMemoryTrailThreads: how many of the game's threads it follows at a time
        int32_t ahead = 1500;   // SwitchMemoryTrailAhead: visits
        int32_t lookUs = 100;   // SwitchMemoryTrailLookUs: its sleep between two looks
        int32_t maxPercent = 20; // SwitchMemoryTrailMaxPercent: the most it may use of a core
        bool judge = true;      // SwitchMemoryTrailJudge: it times its own work and leaves a thread alone that it does not help
    };

    // Before the first guest thread.
    void Init(const Settings& settings, const uint8_t* base);

    // On the thread itself: its context's PPCContext::trail, from its start to its end.
    void ThreadStarts(uint32_t** trail, uint32_t guestFunction);
    void ThreadEnds(uint32_t** trail);

    // A measurement's phases ("trail", "notrail"): off, the helper follows the threads the same but asks for no memory.
    void SetAsking(bool asking);
}

// The ring of every thread that nobody follows: its writes go there and nobody reads them, so that a write needs no test.
extern "C" uint32_t* g_rexTrailIdle;
