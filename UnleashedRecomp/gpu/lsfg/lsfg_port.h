#pragma once
// For the base's frame generation files alone: the few names of its engine that they use, over lsfg_port_keys.h.
#include "lsfg_port_keys.h"

#include <cstddef>
#include <fmt/format.h>

#define RENUT_LSFG_PREPARE 1 // The shader cache can be made on the console (lsfg_console_cache.h).

#define REXCVAR_GET(name) ::lsfg_port::name()
#define REXLOG_INFO(...) ::lsfg_port::Log(fmt::format(__VA_ARGS__))
#define REXLOG_WARN(...) ::lsfg_port::Log(fmt::format(__VA_ARGS__))

namespace banjo::renut_gpu
{
    inline bool ConsoleModeDocked() { return ::lsfg_port::g_docked.load(std::memory_order_relaxed); }
    inline void NameHostThread(const char*) {}
    // The base's in-run comparisons (one switch off for every other stretch of frames): this port has none.
    inline constexpr struct { int load(std::memory_order) const { return 0; } } g_ab_off;
    // A thread that lives until the program ends, on any core at the usual priority. false: none could be made.
    bool StartLongLivedThread(void (*function)(), size_t stackBytes, bool optional = false);
}
