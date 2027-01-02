// The checked build of the scene's natives. tools/native_guard.py writes UnleashedRecompLib/ppc_guard/native_guard_code.inl: the recompiled text of each
// original and of all it calls, with every store written down and the renderer's functions noted instead of called. A checked call goes:
//   1. the original on the live state (stores noted), undone;  2. other words into the dead stack below r1;
//   3. the native on the same state, undone;  4. memory, registers and the renderer's calls compared;  5. the call itself, once, for real.
// Another thread may write in between: a difference counts only when it comes three times in a row.
#include <algorithm>
#include <atomic>
#include <chrono>
#include <csetjmp>
#include <map>
#include <mutex>
#include <vector>
#include <kernel/heap.h>

static constexpr uint32_t GUARD_FIRST = 20000;

namespace
{
    struct Stored { uint32_t address; uint32_t size; int32_t delta; uint8_t before[16]; }; // size 0: an interlocked add
    struct Noted { uint32_t target; uint32_t count; uint64_t r[8]; };
    struct Run
    {
        std::map<uint32_t, uint8_t> memory;    // every byte written, as it was left
        std::map<uint32_t, int32_t> adds;
        std::vector<Noted> calls;
        PPCContext ctx;
        uint32_t stopped = 0;                  // a call the checker cannot follow: the target
        bool refused = false;
    };
    struct Tally
    {
        uint64_t seen = 0, checked = 0, passing = 0, stopped = 0, refused = 0, moved = 0, different = 0;
        uint32_t printed = 0;
        std::map<uint32_t, uint64_t> stops;
        std::map<std::string, uint64_t> registers;
    };

    thread_local std::vector<Stored> t_stores;
    thread_local std::vector<Noted> t_calls;
    thread_local bool t_checking = false;
    thread_local uint32_t t_stop = 0;
    thread_local jmp_buf t_out;
    thread_local uint32_t t_heap = 0, t_taken = 0;
    constexpr uint32_t GUARD_HEAP = 256 * 1024;
    std::mutex g_tallyLock;
    std::map<std::string, Tally> g_tally;
    struct Path { const char* file; const char* name; uint32_t* count; };
    std::vector<Path> g_paths;
}

void guest_native::Journal::Log(uint8_t* base, uint32_t a, uint32_t size)
{
    Stored s{ a, size, 0, {} };
    memcpy(s.before, base + a, size);
    t_stores.push_back(s);
}

uint32_t guest_native::Journal::LogAdd(uint8_t* base, uint32_t a, int32_t delta)
{
    t_stores.push_back({ a, 0, delta, {} });
    return Fast{ base }.Add32(a, delta);
}

void guest_native::GuardPath(const char* file, const char* name, uint32_t* count)
{
    std::lock_guard lock(g_tallyLock);
    g_paths.push_back({ file, name, count });
}

[[noreturn]] static void GuardStop(uint32_t target)
{
    t_stop = target;
    longjmp(t_out, 1);
}

// 822C0328, a new block for the game's allocator when its pool has none (r7 = how large): the system's heap cannot be undone, so both runs get the same
// memory of the checker's own. What they write there is compared like the rest.
static void GuardTake(PPCContext& ctx)
{
    const uint32_t size = (ctx.r7.u32 + 15) & ~15u;
    if (t_heap == 0 || size > GUARD_HEAP - t_taken) GuardStop(0x822C0328);
    ctx.r3.u64 = t_heap + t_taken;
    t_taken += size;
}

static void GuardNote(PPCContext& ctx, uint32_t target, uint32_t count)
{
    const uint64_t r[8] = { ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, ctx.r6.u32, ctx.r7.u32, ctx.r8.u32, ctx.r9.u32, ctx.r10.u32 };
    Noted n{ target, count, {} };
    std::copy_n(r, count, n.r);
    t_calls.push_back(n);
}

namespace guard_code
{
    using J = guest_native::Journal;
    static inline void St8(uint8_t* base, uint32_t a, uint8_t v) { J{ { base } }.Put8(a, v); }
    static inline void St16(uint8_t* base, uint32_t a, uint16_t v) { J{ { base } }.Put16(a, v); }
    static inline void St32(uint8_t* base, uint32_t a, uint32_t v) { J{ { base } }.Put32(a, v); }
    static inline void St64(uint8_t* base, uint32_t a, uint64_t v) { J{ { base } }.Put64(a, v); }
    static inline void St128(uint8_t* base, uint32_t a, simde__m128i v) { J::Log(base, a, 16); simde_mm_storeu_si128((simde__m128i*)(base + a), v); }
    static inline void Copy(uint8_t* base, uint32_t to, uint32_t from, uint32_t size)
    {
        for (uint32_t i = 0; i < size; i += 16) J::Log(base, to + i, std::min(16u, size - i));
        memcpy(base + to, base + from, size);
    }
    static inline void Fill(uint8_t* base, uint32_t to, int value, uint32_t size)
    {
        for (uint32_t i = 0; i < size; i += 16) J::Log(base, to + i, std::min(16u, size - i));
        memset(base + to, value, size);
    }
    static inline bool Cas32(uint8_t* base, uint32_t a, uint32_t expected, uint32_t desired) // both as they lie in memory
    {
        if (!PPCStoreConditional32(reinterpret_cast<uint32_t*>(base + a), expected, desired)) return false;
        t_stores.push_back({ a, 0, int32_t(__builtin_bswap32(desired) - __builtin_bswap32(expected)), {} });
        return true;
    }
}

#pragma push_macro("PPC_STORE_U8")
#pragma push_macro("PPC_STORE_U16")
#pragma push_macro("PPC_STORE_U32")
#pragma push_macro("PPC_STORE_U64")
#pragma push_macro("PPC_STORE_U8_D")
#pragma push_macro("PPC_STORE_U16_D")
#pragma push_macro("PPC_STORE_U32_D")
#pragma push_macro("PPC_STORE_U64_D")
#undef PPC_STORE_U8
#undef PPC_STORE_U16
#undef PPC_STORE_U32
#undef PPC_STORE_U64
#undef PPC_STORE_U8_D
#undef PPC_STORE_U16_D
#undef PPC_STORE_U32_D
#undef PPC_STORE_U64_D
#define PPC_STORE_U8(x, y) guard_code::St8(base, (x), (y))
#define PPC_STORE_U16(x, y) guard_code::St16(base, (x), (y))
#define PPC_STORE_U32(x, y) guard_code::St32(base, (x), (y))
#define PPC_STORE_U64(x, y) guard_code::St64(base, (x), (y))
#define PPC_STORE_U8_D(r, d, y) guard_code::St8(base, uint32_t(r) + int32_t(d), (y))
#define PPC_STORE_U16_D(r, d, y) guard_code::St16(base, uint32_t(r) + int32_t(d), (y))
#define PPC_STORE_U32_D(r, d, y) guard_code::St32(base, uint32_t(r) + int32_t(d), (y))
#define PPC_STORE_U64_D(r, d, y) guard_code::St64(base, uint32_t(r) + int32_t(d), (y))
#include <ppc_guard/native_guard_code.inl>
#pragma pop_macro("PPC_STORE_U8")
#pragma pop_macro("PPC_STORE_U16")
#pragma pop_macro("PPC_STORE_U32")
#pragma pop_macro("PPC_STORE_U64")
#pragma pop_macro("PPC_STORE_U8_D")
#pragma pop_macro("PPC_STORE_U16_D")
#pragma pop_macro("PPC_STORE_U32_D")
#pragma pop_macro("PPC_STORE_U64_D")

void guest_native::GuardIndirect(PPCContext& ctx, uint8_t* base, uint32_t target)
{
    if (PPCFunc* f = GuardFunction(target)) f(ctx, base); // (native_guard_code.inl)
    else GuardStop(target);
}

static void GuardUndo(uint8_t* base)
{
    for (size_t i = t_stores.size(); i-- > 0;)
    {
        const Stored& s = t_stores[i];
        if (s.size) memcpy(base + s.address, s.before, s.size);
        else guest_native::Fast{ base }.Add32(s.address, -s.delta);
    }
    t_stores.clear();
}

template<typename F>
static void GuardRun(Run& run, const PPCContext& start, uint8_t* base, F&& f)
{
    t_stores.clear();
    t_calls.clear();
    t_stop = 0;
    t_taken = 0;
    run.ctx = start;
    if (setjmp(t_out) == 0) f(run);
    run.stopped = t_stop;
    const uint32_t r1 = start.r1.u32;
    for (const Stored& s : t_stores)
    {
        if (!s.size) { run.adds[s.address] += s.delta; continue; }
        for (uint32_t i = 0; i < s.size; i++)
            if (const uint32_t a = s.address + i; a - (r1 - 0x20000) >= 0x20000) run.memory[a] = base[a];
    }
    run.calls = t_calls;
    GuardUndo(base);
}

// What differs, in words; empty: nothing.
static std::string GuardCompare(const Run& a, const Run& b, uint8_t* base, const char* freeRegisters, Tally& tally)
{
    char text[200];
    for (const auto& [x, y] : { std::pair{ &a, &b }, std::pair{ &b, &a } })
        for (const auto& [address, value] : x->memory)
        {
            const auto it = y->memory.find(address);
            const uint8_t other = it == y->memory.end() ? base[address] : it->second;
            if (other != value)
            {
                snprintf(text, sizeof(text), "memory %08X: the original %02X, the native %02X", address, x == &a ? value : other, x == &a ? other : value);
                return text;
            }
        }
    auto adds = a.adds;
    for (const auto& [address, delta] : b.adds) adds[address] -= delta;
    for (const auto& [address, delta] : adds)
        if (delta) { snprintf(text, sizeof(text), "interlocked %08X: the original adds %d more", address, delta); return text; }
    for (size_t i = 0; i < std::max(a.calls.size(), b.calls.size()); i++)
    {
        const Noted none{}, &x = i < a.calls.size() ? a.calls[i] : none, &y = i < b.calls.size() ? b.calls[i] : none;
        if (x.target != y.target || memcmp(x.r, y.r, sizeof(x.r)))
        {
            size_t k = 0;
            while (k < 7 && x.r[k] == y.r[k]) k++;
            snprintf(text, sizeof(text), "call %zu: the original %08X, the native %08X; r%zu %08X, %08X", i, x.target, y.target, k + 3, uint32_t(x.r[k]), uint32_t(y.r[k]));
            return text;
        }
    }
    const auto check = [&](const char* name, const void* x, const void* y, size_t size)
    {
        if (memcmp(x, y, size) == 0) return false;
        const std::string word = std::string(" ") + name + " ";
        if (strstr(freeRegisters, word.c_str())) return false;
        tally.registers[name]++;
        uint64_t p = 0, q = 0;
        memcpy(&p, x, std::min<size_t>(8, size)), memcpy(&q, y, std::min<size_t>(8, size));
        snprintf(text, sizeof(text), "%s: the original %016llX, the native %016llX", name, (unsigned long long)p, (unsigned long long)q);
        return true;
    };
#define GUARD_R(n) if (check("r" #n, &a.ctx.r##n.u64, &b.ctx.r##n.u64, 8)) return text;
#define GUARD_F(n) if (check("f" #n, &a.ctx.f##n.u64, &b.ctx.f##n.u64, 8)) return text;
#define GUARD_V(n) if (check("v" #n, &a.ctx.v##n, &b.ctx.v##n, 16)) return text;
    GUARD_R(1) GUARD_R(3) GUARD_R(4) GUARD_R(5) GUARD_R(6) GUARD_R(7) GUARD_R(8) GUARD_R(9) GUARD_R(10) GUARD_R(13)
    GUARD_F(1) GUARD_F(2) GUARD_F(3) GUARD_F(4) GUARD_F(5) GUARD_F(6) GUARD_F(7) GUARD_F(8) GUARD_F(9) GUARD_F(10) GUARD_F(11) GUARD_F(12) GUARD_F(13)
    GUARD_V(0) GUARD_V(1) GUARD_V(2) GUARD_V(3) GUARD_V(4) GUARD_V(5) GUARD_V(6) GUARD_V(7) GUARD_V(8) GUARD_V(9) GUARD_V(10) GUARD_V(11) GUARD_V(12) GUARD_V(13)
    return {};
}

// Registers a native may leave otherwise, from its line in native_list.inl.
static const char* GuardFree(uint32_t index)
{
#define GUEST_NATIVE(address, what, free) " " free " ",
    static const char* const FREE[] = {
#include "natives/native_list.inl"
        "" };
#undef GUEST_NATIVE
    return FREE[index];
}

static void GuardReport();

template<typename F>
static bool GuardNative(const char* name, uint32_t index, PPCContext& ctx, uint8_t* base, PPCFunc* original, F native)
{
    if (t_checking || !g_sceneNatives) return true;
    // SwitchVerifyAfterSeconds: the menus at their usual speed, so that a route made for the plain build finds the stage.
    static const auto s_from = std::chrono::steady_clock::now() + std::chrono::seconds(std::max<int32_t>(0, Config::SwitchVerifyAfterSeconds));
    if (std::chrono::steady_clock::now() < s_from) return true;
    if (t_heap == 0) t_heap = g_memory.MapVirtual(g_userHeap.AllocPhysical(size_t(GUARD_HEAP), 128));
    Tally* tally;
    {
        std::lock_guard lock(g_tallyLock);
        tally = &g_tally[name];
        if (++tally->seen > GUARD_FIRST && tally->seen % uint64_t(std::max<int32_t>(1, Config::SwitchVerifyEvery)) != 0) return true;
        tally->checked++;
    }

    t_checking = true;
    std::string difference;
    bool again = false;
    for (uint32_t pass = 0; pass < 3; pass++)
    {
        Run a, b;
        GuardRun(a, ctx, base, [&](Run& run) { original(run.ctx, base); });
        // Words nobody wrote for this call, where the natives must not look.
        static thread_local uint32_t s_seed = 1;
        uint8_t kept[2048];
        uint8_t* const dead = base + ctx.r1.u32 - sizeof(kept);
        memcpy(kept, dead, sizeof(kept));
        for (uint32_t i = 0; i < sizeof(kept); i += 4) { s_seed = s_seed * 1664525 + 1013904223; memcpy(dead + i, &s_seed, 4); }
        GuardRun(b, ctx, base, [&](Run& run) { run.refused = !native(run.ctx, base); });
        memcpy(dead, kept, sizeof(kept));

        std::lock_guard lock(g_tallyLock);
        if (b.refused) { tally->refused++; difference.clear(); break; }
        if (a.stopped || b.stopped)
        {
            tally->stops[a.stopped ? a.stopped : b.stopped]++;
            tally->stopped++;
            difference.clear();
            break;
        }
        difference = GuardCompare(a, b, base, GuardFree(index), *tally);
        if (difference.empty()) { tally->passing++; tally->moved += again; break; }
        again = true;
    }
    t_checking = false;
    // (Every ten seconds: the presents that ask for a report as well are few in this build.)
    static std::atomic<int64_t> s_next{ 0 };
    const int64_t now = std::chrono::duration_cast<std::chrono::seconds>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (int64_t next = s_next.load(std::memory_order_relaxed); now >= next && s_next.compare_exchange_strong(next, now + 10) && next != 0) GuardReport();

    if (!difference.empty())
    {
        std::lock_guard lock(g_tallyLock);
        if (++tally->different <= 12 || tally->different % 4096 == 0)
            fprintf(stderr, "[native] DIFFERENT %s (%llu): %s; r3 %08X r4 %08X r5 %08X lr %08X\n", name, (unsigned long long)tally->different, difference.c_str(),
                ctx.r3.u32, ctx.r4.u32, ctx.r5.u32, uint32_t(ctx.lr));
        // The original then: what follows in the game must not come from a wrong native.
        PPCFunc* const originals[] = {
#define GUEST_NATIVE(address, what, free) __imp__sub_##address,
#include "natives/native_list.inl"
#undef GUEST_NATIVE
            nullptr };
        originals[index](ctx, base);
        return false;
    }
    return true;
}

static void GuardReport()
{
    std::lock_guard lock(g_tallyLock);
    for (auto& [name, t] : g_tally)
    {
        fprintf(stderr, "[native] guard %s: %llu calls, %llu checked, %llu equal, %llu DIFFERENT, %llu refused, %llu not followed, %llu equal only when repeated",
            name.c_str(), (unsigned long long)t.seen, (unsigned long long)t.checked, (unsigned long long)t.passing, (unsigned long long)t.different,
            (unsigned long long)t.refused, (unsigned long long)t.stopped, (unsigned long long)t.moved);
        for (const auto& [target, n] : t.stops) fprintf(stderr, "; stopped at %08X %llu", target, (unsigned long long)n);
        for (const auto& [r, n] : t.registers) fprintf(stderr, "; %s %llu", r.c_str(), (unsigned long long)n);
        fputc('\n', stderr);
    }
    for (const Path& p : g_paths)
    {
        const char* file = strrchr(p.file, '/');
        fprintf(stderr, "[native] path %s \"%s\": %u\n", file ? file + 1 : p.file, p.name, *p.count);
    }
}
