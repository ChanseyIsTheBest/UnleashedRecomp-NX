// See os/switch_memory_trail.h. From the renut ultimate base's sdk/src/core/trail.cpp (commit 9dfccf46a, GPL-3.0; its ports 779,
// 792, 801, 838, 1481, 1513, 1514, 1900 and 1901), with this port's settings and log, and without the base's measuring aids and the
// parts that are off there. The follower itself (renut/rex/trail.h) is the base's file, unchanged.
#include <os/switch_memory_trail.h>

#ifdef UNLEASHED_RECOMP_PREDICTOR

#include <switch.h>
#include <malloc.h>

#include <algorithm>
#include <atomic>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <memory>
#include <mutex>
#include <new>
#include <utility>

#include "renut/rex/trail.h"

using namespace rex::trail;

// Half a megabyte on a megabyte, as every ring: the write in the recompiled code advances the pointer and clears bit 19.
extern "C" constinit uint32_t* g_rexTrailIdle = nullptr;

namespace
{
    constexpr int MOST_THREADS = 64;
    constexpr int MOST_TRAILS = 6;
    constexpr double PRIOR = 0.03;    // an unjudged thread's saving, for Judge::Worth
    constexpr uint32_t PAIRS = 12;    // the judge: so many pairs of phases a look
    constexpr double GAIN = 0.015;    // and so much less CPU a visit it wants
    constexpr uint64_t EVERY_S = 300; // seconds between two of its looks
    constexpr uint32_t LINES = 2000;  // lines asked for that the game has not come to yet
    constexpr uint32_t RING_AHEAD = 256;

    struct GameThread
    {
        uint32_t** trail = nullptr; // PPCContext::trail
        Handle handle = 0;
        u64 ticks = 0;    // its CPU time at the last look
        double share = 0; // of a core, over some seconds
        int followed = -1;
        float paid = -1;  // what the asks saved it a visit at its last verdict; below 0: never judged
        uint32_t function = 0;
    };

    struct One
    {
        uint32_t* ring = nullptr;
        std::atomic<uint32_t**> trail{ nullptr }; // whose it is
        std::atomic<bool> looked{ false };        // the helper is at it: the context must not go
        std::atomic<bool> follow{ false };
        bool first = false;        // the thread the asks are worth most to (the helper's thread only)
        bool quiet = false;        // judged: the asks did not pay, and the thread writes no trail until the next look (under g_mutex)
        uint32_t lastEnd = 0;      // where the helper last saw the writer
        bool held = false;         // not followed at the look before, as the helper is above its limit
        u64 unseen = 0;            // the visits it made meanwhile
        u64 visitsAt = 0;
        double visits = 0;         // a tick, over some seconds
        // The judge's
        Handle handle = 0;
        uint32_t** judged = nullptr; // whose figures these are
        u64 ticks0 = 0, visits0 = 0; // at the start of the phase
        double cost[2]{ -1, -1 };    // CPU ticks a visit, without the asks and with them, in this pair
        uint32_t pairs = 0;
        float ratios[Judge::kMostPairs]{};
        Follower::Counts said;
        Follower follower;
    };

    os::switch_memory_trail::Settings g_settings;
    const uint8_t* g_base = nullptr;
    std::mutex g_mutex; // g_threads, and which trail is whose
    GameThread g_threads[MOST_THREADS];
    One* g_trails[MOST_TRAILS]{}; // made in this order and kept: behind a null there is none
    Thread g_helper;
    bool g_started = false;
    std::atomic<bool> g_asking{ true }; // a measurement's phase may say no

    uint32_t* NewRing()
    {
        return static_cast<uint32_t*>(memalign(kSize * 8, kSize * 4));
    }

    double Weight(const GameThread& t)
    {
        const bool followed = t.followed >= 0 && g_trails[t.followed]->follow.load(std::memory_order_relaxed);
        return Judge::Worth(t.share, t.paid, followed, PRIOR);
    }

    // A trail anew: the ring emptied, the follower made again where it lies, and the judge's figures gone.
    void Begin(One& one)
    {
        std::memset(one.ring, 0, kSize * 4);
        std::destroy_at(&one.follower);
        ::new (static_cast<void*>(&one.follower)) Follower();
        one.follower.ahead = uint32_t(std::clamp(g_settings.ahead, 16, 4096));
        one.follower.lines = LINES;
        one.follower.once = true;
        one.follower.Start(one.ring);
        one.lastEnd = 0;
        one.held = false;
        one.unseen = one.visitsAt = 0;
        one.visits = 0;
        one.said = {};
        one.quiet = false;
        one.judged = nullptr;
        one.pairs = 0;
    }

    struct Ask
    {
        const uint8_t* base;
        [[gnu::always_inline]] void operator()(uint32_t line) const
        {
            __asm__ __volatile__("prfm pldl2keep, [%0]" : : "r"(base + (uint64_t(line) << 6)));
        }
    };

    // Once a second: the busiest threads are followed (over some seconds: a game's start is not its play), and one that is followed for
    // the first time gets its ring. One that is not followed any more keeps it and goes on writing: only the thread itself could stop that
    // safely, and it may be among the busiest again.
    void Choose(u64 passed)
    {
        std::lock_guard lock(g_mutex);
        const int most = std::clamp(g_settings.threads, 1, MOST_TRAILS);
        GameThread* best[MOST_TRAILS]{};
        for (GameThread& t : g_threads)
        {
            if (t.trail == nullptr)
                continue;
            u64 ticks = 0;
            if (R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, t.handle, u64(-1))))
                ticks = t.ticks;
            const double now = t.ticks != 0 && passed != 0 ? double(ticks - t.ticks) / double(passed) : 0.0;
            t.share = 0.75 * t.share + 0.25 * now;
            t.ticks = ticks;
            if (t.share < 0.03)
                continue;
            GameThread* in = &t;
            for (int k = 0; k < most && in != nullptr; k++)
            {
                if (best[k] == nullptr || Weight(*in) > Weight(*best[k]))
                    std::swap(in, best[k]);
            }
        }
        for (GameThread& t : g_threads)
        {
            if (t.trail != nullptr && t.followed >= 0)
                g_trails[t.followed]->follow.store(false, std::memory_order_relaxed);
        }

        Judge::Asker askers[MOST_TRAILS];
        One* whose[MOST_TRAILS];
        int count = 0;
        for (GameThread* t : best)
        {
            if (t == nullptr)
                continue;
            if (t->followed < 0)
            {
                int k = 0;
                while (k < MOST_TRAILS && g_trails[k] != nullptr && g_trails[k]->trail.load(std::memory_order_relaxed) != nullptr)
                    k++;
                if (k == MOST_TRAILS)
                    continue;
                if (g_trails[k] == nullptr)
                {
                    One* one = new (std::nothrow) One;
                    uint32_t* ring = one != nullptr ? NewRing() : nullptr;
                    if (ring == nullptr)
                    {
                        delete one;
                        continue;
                    }
                    one->ring = ring;
                    g_trails[k] = one;
                }
                One& one = *g_trails[k];
                Begin(one);
                one.handle = t->handle;
                t->followed = k;
                std::atomic_ref<uint32_t*>(*t->trail).store(one.ring, std::memory_order_release);
                one.trail.store(t->trail, std::memory_order_release);
                fprintf(stderr, "[trail] guest %08X (%.0f %% of a core) gets a trail\n", t->function, 100.0 * t->share);
            }
            One& one = *g_trails[t->followed];
            one.follow.store(true, std::memory_order_relaxed);
            const u64 visits = one.follower.counts.entries + one.unseen;
            const u64 more = visits - std::exchange(one.visitsAt, visits);
            if (passed != 0)
                one.visits = 0.75 * one.visits + 0.25 * double(more) / double(passed);
            askers[count] = { Weight(*t), one.visits, t->paid >= 0.0f, one.first };
            whose[count++] = &one;
        }
        One* const first = count != 0 ? whose[Judge::First(askers, count)] : nullptr;
        for (One* one : g_trails)
        {
            if (one != nullptr)
                one->first = one == first;
        }
        // A quiet thread's trail stays off (a visit under way when it was turned off writes the pointer back).
        for (One* one : g_trails)
        {
            if (uint32_t** trail = one != nullptr && one->quiet ? one->trail.load(std::memory_order_relaxed) : nullptr)
                std::atomic_ref<uint32_t*>(*trail).store(g_rexTrailIdle, std::memory_order_relaxed);
        }
    }

    // The judge. A look starts: the quiet threads write their trails again (anew: the look's first phase is not timed, a round to learn).
    void LookStarts()
    {
        std::lock_guard lock(g_mutex);
        for (One* one : g_trails)
        {
            if (one == nullptr)
                continue;
            uint32_t** trail = one->trail.load(std::memory_order_relaxed); // under the lock: a thread that ends waits for it
            if (one->quiet && trail != nullptr)
            {
                Begin(*one);
                std::atomic_ref<uint32_t*>(*trail).store(one->ring, std::memory_order_release);
            }
            one->judged = nullptr;
            one->pairs = 0;
        }
    }

    // A phase has ended (-1: the warm-up): each followed thread's CPU a visit in it, and a pair's ratio after its second half.
    // limited: the helper was above its limit in it, so the pair does not count.
    void PhaseEnds(int32_t phase, bool limited)
    {
        std::lock_guard lock(g_mutex);
        for (One* one : g_trails)
        {
            if (one == nullptr)
                continue;
            if (phase >= 0 && (phase & 1) == 0)
                one->cost[0] = one->cost[1] = -1;
            uint32_t** trail = one->trail.load(std::memory_order_relaxed);
            u64 ticks = 0;
            if (trail == nullptr || one->quiet || !one->follow.load(std::memory_order_relaxed) ||
                R_FAILED(svcGetInfo(&ticks, InfoType_ThreadTickCount, one->handle, u64(-1))))
            {
                one->judged = nullptr;
                continue;
            }
            const u64 visits = one->follower.counts.entries;
            if (phase >= 0 && one->judged == trail)
            {
                const u64 made = visits - one->visits0;
                one->cost[Judge::Asking(uint32_t(phase)) ? 1 : 0] = made >= 1000 && !limited ? double(ticks - one->ticks0) / double(made) : -1;
                if ((phase & 1) != 0 && one->cost[0] > 0 && one->cost[1] > 0 && one->pairs < Judge::kMostPairs)
                    one->ratios[one->pairs++] = float(one->cost[1] / one->cost[0]);
            }
            one->ticks0 = ticks;
            one->visits0 = visits;
            one->judged = trail;
        }
    }

    // The look's end: each followed thread's verdict.
    void LookEnds()
    {
        std::lock_guard lock(g_mutex);
        for (GameThread& t : g_threads)
        {
            if (t.trail == nullptr)
                continue;
            // A verdict older than this look counts half as much again, so a thread left out comes back in time to be judged anew.
            if (t.paid >= 0.0f)
                t.paid = float(0.5 * (double(t.paid) + PRIOR));
            if (t.followed < 0)
                continue;
            One& one = *g_trails[t.followed];
            if (one.trail.load(std::memory_order_relaxed) != t.trail || one.quiet)
                continue;
            const int keep = Judge::Keep(one.ratios, one.pairs, PAIRS / 2, GAIN);
            if (keep < 0)
            {
                if (one.pairs != 0 || one.follow.load(std::memory_order_relaxed))
                    fprintf(stderr, "[trail] judged guest %08X: %u pairs of %u timed, too few to say; it goes on\n", t.function, one.pairs, PAIRS);
                continue;
            }
            t.paid = std::max(0.0f, 1.0f - Judge::Median(one.ratios, one.pairs));
            fprintf(stderr, "[trail] judged guest %08X: its CPU a visit %+.1f %% with the asks (the median of %u pairs; wanted: %.1f %% or less): %s\n",
                t.function, 100.0 * (Judge::Median(one.ratios, one.pairs) - 1.0), one.pairs, -100.0 * GAIN,
                keep != 0 ? "they go on" : "no trail until the next look");
            if (keep == 0)
            {
                one.quiet = true;
                std::atomic_ref<uint32_t*>(*t.trail).store(g_rexTrailIdle, std::memory_order_relaxed);
            }
        }
    }

    void Say(double seconds)
    {
        std::lock_guard lock(g_mutex);
        for (const GameThread& t : g_threads)
        {
            if (t.trail == nullptr || t.followed < 0)
                continue;
            One& one = *g_trails[t.followed];
            const Follower::Counts c = one.follower.counts, o = one.said;
            one.said = c;
            const double n = double(c.entries - o.entries);
            if (n <= 0)
                continue;
            fprintf(stderr, "[trail] guest %08X: %.0f K visits a second, %.1f %% as the last time, %.1f %% found again, %.1f %% new; %.0f K lines asked for "
                "a second; %.2f %% passed before they were asked for\n", t.function, n / seconds / 1e3, 100.0 * double(c.same - o.same) / n,
                100.0 * double(c.found - o.found) / n, 100.0 * double(c.lost - o.lost) / n, double(c.asked - o.asked) / seconds / 1e3,
                100.0 * double(c.late - o.late) / n);
        }
    }

    // What the helper does once a second and at the judge's times.
    struct Pace
    {
        static constexpr int32_t IDLE = -2; // the judge between two looks; -1 is a look's warm-up, 0 to 2 * PAIRS - 1 are timed
        u64 second = 0, phaseLength = 0;
        s64 sleep = 0;
        int32_t phase = IDLE;
        bool asking = true;
        u64 due = 0, chosen = 0, said = 0, phaseAt = 0, nextLook = 0, partAt = 0;
        Limit limit;
        uint32_t held = 0;    // parts of a second it was above its limit, since the last report
        bool limited = false; // in this phase of the judge's
        u64 cpuSaid = 0;

        u64 JudgeDue() const { return phase == IDLE ? nextLook : phaseAt + phaseLength; }
        void SetDue()
        {
            due = chosen + second;
            if (g_settings.judge && int64_t(JudgeDue() - due) < 0)
                due = JudgeDue();
            if (int64_t(partAt - due) < 0)
                due = partAt;
        }
    };

    // The helper's own CPU time so far (0 where the kernel does not say: then there is no limit).
    u64 OwnTime()
    {
        u64 ticks = 0;
        return R_SUCCEEDED(svcGetInfo(&ticks, InfoType_ThreadTickCount, CUR_THREAD_HANDLE, UINT64_MAX)) ? ticks : 0;
    }

    [[gnu::noinline]] void Begins(Pace& p)
    {
        p.second = armGetSystemTickFreq();
        p.sleep = s64(std::clamp(g_settings.lookUs, 2, 1000)) * 1000;
        const u64 now = armGetSystemTick();
        p.chosen = p.said = p.phaseAt = now;
        p.phaseLength = p.second / 2;
        p.nextLook = now + 30 * p.second; // a game's first half minute is its loading
        p.cpuSaid = OwnTime();
        p.limit.Begin(now, p.cpuSaid);
        p.partAt = now + p.second / rex::runahead::Share::kParts;
        p.SetDue();
    }

    // more: the followers have not caught up yet, and only the clocks of the judge and the limit count.
    [[gnu::noinline]] void Due(Pace& p, u64 now, bool more)
    {
        if (int64_t(now - p.partAt) >= 0)
        {
            p.partAt = now + p.second / rex::runahead::Share::kParts;
            const uint32_t step = p.limit.Part(now, OwnTime(), uint32_t(std::clamp(g_settings.maxPercent, 0, 100)), true);
            p.held += step != 0;
            p.limited |= step != 0;
        }
        if (g_settings.judge && int64_t(now - p.JudgeDue()) >= 0)
        {
            if (p.phase == Pace::IDLE)
            {
                LookStarts();
                p.phase = -1;
                p.phaseAt = now;
                p.asking = true;
                p.limited = false;
            }
            else
            {
                PhaseEnds(p.phase, p.limited);
                p.phaseAt = now;
                p.limited = p.limit.step != 0;
                if (++p.phase == int32_t(2 * PAIRS))
                {
                    LookEnds();
                    p.phase = Pace::IDLE;
                    p.nextLook = now + EVERY_S * p.second;
                    p.asking = true;
                }
                else
                {
                    p.asking = Judge::Asking(uint32_t(p.phase));
                }
            }
        }
        if (!more && now - p.chosen >= p.second)
        {
            if (p.phase == Pace::IDLE) // during a look the same threads are followed: a pair needs both its halves
                Choose(now - p.chosen);
            p.chosen = now;
            if (now - p.said >= 30 * p.second)
            {
                const double seconds = double(now - p.said) / double(p.second);
                Say(seconds);
                const u64 cpu = OwnTime();
                fprintf(stderr, "[trail] the helper used %.1f %% of a core; above its limit (%d %%) for %.1f s of %.0f\n",
                    100.0 * double(cpu - p.cpuSaid) / double(now - p.said), g_settings.maxPercent, double(p.held) / rex::runahead::Share::kParts, seconds);
                p.cpuSaid = cpu;
                p.held = 0;
                p.said = now;
            }
        }
        p.SetDue();
    }

    void Main(void*)
    {
        Pace p;
        Begins(p);
        const u64 quiet = p.second / 2000; // 500 us
        u64 worked = armGetSystemTick();
        for (;;)
        {
            uint32_t took = 0, gone = 0; // gone: visits of threads it does not follow now
            bool more = false;
            for (One* one : g_trails)
            {
                if (one == nullptr)
                    break;
                if (!one->follow.load(std::memory_order_relaxed) || one->quiet)
                    continue;
                one->looked.store(true, std::memory_order_seq_cst);
                if (uint32_t** trail = one->trail.load(std::memory_order_seq_cst))
                {
                    const uint32_t* at = std::atomic_ref<uint32_t*>(*trail).load(std::memory_order_acquire);
                    // One outside this ring is the idle ring's: the thread's write under way when the ring was handed to it stored its old
                    // place back. The ring is handed over again where the helper last saw its writer, so the follower goes on.
                    const uintptr_t into = uintptr_t(at) - uintptr_t(one->ring);
                    if (into >= uintptr_t(kSize) * 4) [[unlikely]]
                    {
                        std::atomic_ref<uint32_t*>(*trail).store(one->ring + one->lastEnd, std::memory_order_release);
                    }
                    else
                    {
                        const uint32_t end = uint32_t(into / 4), before = one->lastEnd;
                        one->lastEnd = end;
                        uint32_t n;
                        if (!p.limit.Asks(one->first)) // left alone while the helper is above its limit, but for the ring's lines below
                        {
                            n = (end - before) & kMask;
                            one->held = true;
                            one->unseen += n;
                            gone += n;
                        }
                        else
                        {
                            if (one->held) [[unlikely]]
                            {
                                one->held = false;
                                one->follower.Learn(end);
                            }
                            bool left;
                            n = one->follower.Follow(end, 1024, &left);
                            // The judge's side without the asks follows the same: the two sides differ by the prefetches alone.
                            left |= p.asking && g_asking.load(std::memory_order_relaxed) ? one->follower.AskAhead(256, Ask{ g_base }) : one->follower.AskAhead(256, [](uint32_t) {});
                            // The last round's words that the next looks will read, into the L2.
                            one->follower.RingAhead(RING_AHEAD, [](const uint32_t* word) { __asm__ __volatile__("prfm pldl2keep, [%0]" : : "r"(word)); });
                            took += n;
                            more |= left;
                        }
                        // The ring's lines the thread will write next, into the L2 to be written: no trip to the memory for them.
                        for (uint32_t k = 0; k < n; k += 16)
                            __asm__ __volatile__("prfm pstl2keep, [%0]" : : "r"(&one->ring[(end + 256 + k) & kMask]));
                    }
                }
                one->looked.store(false, std::memory_order_release);
            }
            const u64 now = armGetSystemTick();
            if (int64_t(now - p.due) >= 0)
                Due(p, now, more);
            if (took != 0 || more || gone != 0)
                worked = now;
            if (more)
                continue;
            // Nothing written for half a millisecond: the thread waits for something. For a twentieth of a second: a loading screen.
            const u64 still = now - worked;
            svcSleepThread(still < quiet && !(gone != 0 && took == 0) ? p.sleep : still < 100 * quiet ? 4 * p.sleep : std::max<s64>(4 * p.sleep, 1000000));
        }
    }
}

void os::switch_memory_trail::Init(const Settings& settings, const uint8_t* base)
{
    g_settings = settings;
    g_base = base;
    g_rexTrailIdle = NewRing();
    if (g_rexTrailIdle == nullptr)
        std::abort(); // half a megabyte before the game starts: there is no game without it
}

void os::switch_memory_trail::ThreadStarts(uint32_t** trail, uint32_t guestFunction)
{
    *trail = g_rexTrailIdle;
    if (!g_settings.enabled)
        return;
    std::lock_guard lock(g_mutex);
    for (GameThread& t : g_threads)
    {
        if (t.trail != nullptr)
            continue;
        t = {};
        t.trail = trail;
        t.handle = threadGetCurHandle();
        t.function = guestFunction;
        break;
    }
    if (g_started)
        return;
    g_started = true;
    if (R_FAILED(threadCreate(&g_helper, Main, nullptr, nullptr, 0x10000, 0x3B, -2)))
    {
        fprintf(stderr, "[trail] no helper thread: the game runs without it\n");
        return;
    }
    u64 cores = 0;
    if (R_FAILED(svcGetInfo(&cores, InfoType_CoreMask, CUR_PROCESS_HANDLE, 0)) || cores == 0)
        cores = 0x7;
    svcSetThreadCoreMask(g_helper.handle, -1, u32(cores));
    threadStart(&g_helper);
}

void os::switch_memory_trail::SetAsking(bool asking)
{
    g_asking.store(asking, std::memory_order_relaxed);
}

void os::switch_memory_trail::ThreadEnds(uint32_t** trail)
{
    std::lock_guard lock(g_mutex);
    for (GameThread& t : g_threads)
    {
        if (t.trail != trail)
            continue;
        std::atomic_ref<uint32_t*>(*trail).store(g_rexTrailIdle, std::memory_order_release); // this thread's own: nothing is written after it
        if (t.followed >= 0)
        {
            One& one = *g_trails[t.followed];
            one.trail.store(nullptr, std::memory_order_seq_cst);
            one.follow.store(false, std::memory_order_relaxed);
            while (one.looked.load(std::memory_order_seq_cst))
                svcSleepThread(50000);
        }
        t = {};
    }
}

#else

extern "C" uint32_t* g_rexTrailIdle = nullptr;

void os::switch_memory_trail::Init(const Settings&, const uint8_t*)
{
}

void os::switch_memory_trail::ThreadStarts(uint32_t**, uint32_t)
{
}

void os::switch_memory_trail::ThreadEnds(uint32_t**)
{
}

void os::switch_memory_trail::SetAsking(bool)
{
}

#endif
