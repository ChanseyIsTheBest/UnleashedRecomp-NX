#include <os/switch_thread_shaker.h>

#if defined(__SWITCH__)

#include <os/switch_cpu_profiler.h>
#include <os/switch_stall_watch.h>

#include <switch.h>

#include <cstdio>
#include <cstring>

namespace
{
    constexpr size_t MAX_THREADS = 96;
    constexpr uint64_t LIST_EVERY = 64; // pauses between two looks at the list of threads

    Thread g_thread;
    bool g_started = false;
    int32_t g_perSecond = 0;
    uint64_t g_seed = 0;
    os::switch_cpu_profiler::ThreadInfo g_threads[MAX_THREADS];

    uint64_t Random() // (xorshift64*)
    {
        g_seed ^= g_seed >> 12;
        g_seed ^= g_seed << 25;
        g_seed ^= g_seed >> 27;
        return g_seed * 0x2545F4914F6CDD1Dull;
    }

    // Threads that run the game's own code; the port's (render, audio pump, compilers) are left alone.
    bool IsGameThread(const char* name)
    {
        return strncmp(name, "guest", 5) == 0 || strncmp(name, "main", 4) == 0;
    }

    void ShakeThread(void*)
    {
        const uint64_t between = 1'000'000'000ull / uint64_t(g_perSecond);
        size_t count = 0;
        uint64_t pauses = 0, refused = 0, pausedNs = 0;
        uint64_t lastReport = armGetSystemTick();

        // Until the stall watchdog has written its first report: from then on the threads are to be seen as they stand.
        while (!os::switch_stall_watch::HasReported())
        {
            if ((pauses + refused) % LIST_EVERY == 0 || count == 0)
            {
                const size_t all = os::switch_cpu_profiler::CopyThreads(g_threads, MAX_THREADS);
                count = 0;
                for (size_t i = 0; i < all; i++)
                {
                    if (g_threads[i].handle != 0 && IsGameThread(g_threads[i].name))
                        g_threads[count++] = g_threads[i];
                }
            }

            svcSleepThread(int64_t(between / 2 + Random() % between));
            if (count == 0)
                continue;

            // Seven of eight are short (20 to 220 us: two instructions of the thread drawn apart), the others up to 20 ms
            // (what a loaded machine does to it).
            const uint64_t length = (Random() & 7) != 0 ? 20'000 + Random() % 200'000 : 1'000'000 + Random() % 19'000'000;
            const uint32_t handle = g_threads[Random() % count].handle;

            // Nothing between pause and resume may allocate, lock or log.
            if (R_FAILED(svcSetThreadActivity(handle, ThreadActivity_Paused)))
            {
                refused++;
                continue;
            }
            svcSleepThread(int64_t(length));
            svcSetThreadActivity(handle, ThreadActivity_Runnable);
            pauses++;
            pausedNs += length;

            const uint64_t now = armGetSystemTick();
            if (armTicksToNs(now - lastReport) >= 30'000'000'000ull)
            {
                fprintf(stderr, "[shake] %llu pauses so far, %.1f s in all, %llu refused; %zu threads of the game\n",
                    (unsigned long long)pauses, double(pausedNs) / 1e9, (unsigned long long)refused, count);
                lastReport = now;
            }
        }

        fprintf(stderr, "[shake] over: the stall watchdog has reported (%llu pauses)\n", (unsigned long long)pauses);
    }
}

void os::switch_thread_shaker::Start(int32_t perSecond, uint64_t seed)
{
    if (g_started || perSecond <= 0)
        return;

    g_perSecond = perSecond > 2000 ? 2000 : perSecond;
    g_seed = seed != 0 ? seed : armGetSystemTick() | 1;

    // As far up as a program may go (0x1C; the game's threads: 0x1C to 0x30), or a busy one would keep it from its next pause.
    Result result = threadCreate(&g_thread, ShakeThread, nullptr, nullptr, 0x10000, 0x1C, -2);
    if (R_SUCCEEDED(result))
    {
        svcSetThreadCoreMask(g_thread.handle, -1, 0x7);
        result = threadStart(&g_thread);
    }
    if (R_FAILED(result))
    {
        fprintf(stderr, "[shake] NOT RUNNING: its thread could not be started (0x%X)\n", result);
        return;
    }

    g_started = true;
    fprintf(stderr, "[shake] threads of the game are paused at random, about %d times a second (a test: SwitchShakeThreads), seed %llu\n",
        g_perSecond, (unsigned long long)g_seed);
}

#endif
