// A recording of the guest code's memory accesses, in the format of the renut ultimate base's tools/miss_replay.cpp (GPL-3.0),
// which runs it through a model of the Switch's caches with any prefetch rules. The base's own recorder models the caches while
// the game runs and keeps a kilobyte for every load and store; a million of them do not fit beside the game on a Switch, so
// this one only writes the accesses down. The macros that call it: tools/renut/base_rules.h.
#include <cpu/miss_trace.h>

#ifdef UNLEASHED_RECOMP_MISS_TRACE

#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include <user/config.h>
#include <user/paths.h>

struct RexMissSite
{
    uint32_t line;
    uint32_t number;
};

extern "C" int g_rexMissTracing;
int g_rexMissTracing = 0;

namespace
{
    // what: the site's number (20 bits), 1 << 20 a store, 2 << 20 the game's own prefetch, the thread << 24.
    struct Access
    {
        uint32_t address;
        uint32_t value;
        uint32_t what;
    };
    static_assert(sizeof(Access) == 12);

    constexpr size_t BLOCK = 2048;
    constexpr size_t MOST = size_t(36) << 20;
    constexpr size_t BUFFER = 8 * 1024 * 1024;

    // A thread's accesses, given to the file a block at a time: the file has them in the order in which the blocks filled up.
    struct Block
    {
        Access accesses[BLOCK];
        size_t count = 0;
        uint32_t thread = 0;
        int recording = 0;
    };

    std::mutex g_mutex; // everything below but the atomics
    FILE* g_file = nullptr;
    FILE* g_sites = nullptr;
    std::unique_ptr<char[]> g_buffer;
    size_t g_written = 0;
    uint32_t g_siteCount = 0;
    uint32_t g_threadCount = 0;
    std::atomic<int> g_recording = 0;
    int g_recordings = 0;
    thread_local std::unique_ptr<Block> t_block;

    std::string PathOf(const char* name)
    {
        return (GetUserPath() / name).string();
    }

    void Stop()
    {
        __atomic_store_n(&g_rexMissTracing, 0, __ATOMIC_RELAXED);
        if (g_file != nullptr)
        {
            const bool failed = ferror(g_file) != 0;
            const bool closed = fclose(g_file) == 0;
            g_file = nullptr;
            fprintf(stderr, "[trace] recording %d: %zu accesses, %u places, %u threads%s\n", g_recordings, g_written, g_siteCount, g_threadCount,
                failed || !closed ? ", THE FILE COULD NOT BE WRITTEN" : "");
        }
        if (g_sites != nullptr)
            fflush(g_sites);
        g_buffer.reset();
    }

    void Flush(Block& block)
    {
        std::lock_guard lock(g_mutex);
        if (g_file != nullptr && block.recording == g_recording.load(std::memory_order_relaxed))
        {
            fwrite(block.accesses, sizeof(Access), block.count, g_file);
            g_written += block.count;
            if (g_written + BLOCK > MOST)
                Stop();
        }
        block.count = 0;
    }
}

extern "C" void RexMissTrace(RexMissSite* site, const char* file, uint32_t address, uint32_t value, uint32_t kind) noexcept
{
    if (t_block == nullptr)
    {
        t_block = std::make_unique<Block>();
        std::lock_guard lock(g_mutex);
        t_block->thread = ++g_threadCount;
    }
    Block& block = *t_block;
    const int recording = g_recording.load(std::memory_order_relaxed);
    if (block.recording != recording)
    {
        block.recording = recording;
        block.count = 0;
    }
    uint32_t number = __atomic_load_n(&site->number, __ATOMIC_RELAXED);
    if (number == 0)
    {
        std::lock_guard lock(g_mutex);
        number = site->number;
        if (number == 0)
        {
            number = ++g_siteCount;
            const char* name = strrchr(file, '/');
            if (g_sites != nullptr)
                fprintf(g_sites, "%u %s %u\n", number, name != nullptr ? name + 1 : file, site->line);
            __atomic_store_n(&site->number, number, __ATOMIC_RELAXED);
        }
    }
    block.accesses[block.count++] = { address, value, (number & 0xFFFFF) | (kind << 20) | (block.thread << 24) };
    if (block.count == BLOCK)
        Flush(block);
}

void AdvanceMissTrace(uint64_t frame)
{
    static const std::vector<uint64_t> s_frames = []
    {
        std::vector<uint64_t> frames;
        const std::string text = Config::SwitchMissTrace;
        for (const char* at = text.c_str(); *at != 0;)
        {
            char* end;
            const uint64_t value = strtoull(at, &end, 10);
            if (end == at)
                break;
            frames.push_back(value);
            at = end + strspn(end, " ,");
        }
        return frames;
    }();
    static size_t s_next = 0;
    if (s_next >= s_frames.size() || frame < s_frames[s_next])
        return;

    std::lock_guard lock(g_mutex);
    if (g_file != nullptr)
        return; // the one before is still running: this one starts behind it
    s_next++;
    g_recordings++;
    if (g_sites == nullptr)
        g_sites = fopen(PathOf("miss_trace_sites.txt").c_str(), "w");
    g_file = fopen(PathOf(("miss_trace_" + std::to_string(g_recordings) + ".bin").c_str()).c_str(), "wb");
    if (g_file == nullptr || g_sites == nullptr)
    {
        fprintf(stderr, "[trace] no file for recording %d\n", g_recordings);
        if (g_file != nullptr)
            fclose(g_file);
        g_file = nullptr;
        return;
    }
    g_buffer = std::make_unique_for_overwrite<char[]>(BUFFER);
    setvbuf(g_file, g_buffer.get(), _IOFBF, BUFFER);
    g_written = 0;
    g_recording.store(g_recordings, std::memory_order_relaxed);
    fprintf(stderr, "[trace] recording %d starts at frame %llu\n", g_recordings, (unsigned long long)frame);
    __atomic_store_n(&g_rexMissTracing, 1, __ATOMIC_RELAXED);
}

#else

void AdvanceMissTrace(uint64_t)
{
}

#endif
