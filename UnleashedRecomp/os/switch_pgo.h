#pragma once

// The instrumented build's recorder (os/switch/pgo_switch.cpp).
namespace os::switch_pgo
{
#if defined(UNLEASHED_RECOMP_PGO_GENERATE) && defined(__SWITCH__)
    // The session's counts so far to the card, now.
    void DumpNow();
#else
    inline void DumpNow() {}
#endif
}
