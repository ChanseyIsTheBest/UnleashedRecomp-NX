#pragma once

#if defined(__SWITCH__)

#include <cstdint>

// [Switch] Thread shaker ([Switch] SwitchShakeThreads, a test, off): a thread of its own pauses one of the game's threads
// after the other, chosen at random, for a random time (mostly 20 to 220 us, one in eight up to 20 ms), about that many times
// a second. A fault in the order of two threads that shows once in dozens of runs on a loaded machine shows sooner this way.
// It ends with the stall watchdog's first report (SwitchStallWatchSeconds, SwitchStallWatchLoadingSeconds), which then
// finds every thread where the fault left it.
namespace os::switch_thread_shaker
{
    // perSecond: 0 = off. seed: 0 = a new one every start (it is written to stderr.log).
    void Start(int32_t perSecond, uint64_t seed);
}

#endif
