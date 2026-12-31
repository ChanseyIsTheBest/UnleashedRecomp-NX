#pragma once
#include <cstdint>
#if defined(__aarch64__)
// The guest's time base, as this port has always read it (XenonUtils/ppc_context.h).
[[gnu::always_inline]] inline uint64_t __rdtsc() {
  uint64_t ticks;
  __asm__ __volatile__("mrs %0, cntpct_el0" : "=r"(ticks)::"memory");
  return ticks;
}
#endif
namespace rex::chrono {
[[gnu::always_inline]] inline uint64_t ReadGuestClock() { return __rdtsc(); }
}
