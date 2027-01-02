#pragma once

// [Switch] The frame for hand-written natives of guest functions (docs/SWITCH-DEKO3D.md, "The scene's natives"), after section 3 of the base's
// docs/hand-and-machine-optimising-guide.md: rewritten from what a function computes, never its steps translated.
//
// A native is   template<class M> inline bool Native_82XXXXXX(M m, PPCContext& ctx)   in natives/n_82XXXXXX.h. It reads and writes guest memory and
// calls the game only through m: in the game (Fast) that is the plain load or store; in the checked build (Journal, UNLEASHED_NATIVE_GUARD) every
// store is written down, so that the original and the native can run on the same live state, be undone and compared: all memory they wrote, r3 to r10,
// f1 to f13, v0 to v13, and every call into the renderer with its arguments, in order. It returns false to refuse a call (the original then runs),
// and only before it has written or called anything.
//
// Results are bit for bit the original's. Free to differ: memory below r1 (the original's own frame), and registers that no caller reads, which
// have to be named in GUEST_NATIVE's line with the reason.

#include <arm_neon.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace guest_native
{
    using u8 = uint8_t;
    using u16 = uint16_t;
    using u32 = uint32_t;
    using u64 = uint64_t;
    using i32 = int32_t;

    // Loads are the same in both forms. Addresses are guest addresses (32 bits, as the original works them out). A "Raw" value is in the game's
    // byte order: compare it with constants swapped at compile time, and never swap what is only moved.
    struct Memory
    {
        u8* base;

        u8* At(u32 a) const { return base + a; }
        u8 U8(u32 a) const { return base[a]; }
        u16 U16(u32 a) const { return __builtin_bswap16(*reinterpret_cast<const Unaligned<u16>*>(base + a)); }
        u32 U32(u32 a) const { return __builtin_bswap32(Raw32(a)); }
        u64 U64(u32 a) const { return __builtin_bswap64(Raw64(a)); }
        u32 Raw32(u32 a) const { return *reinterpret_cast<const Unaligned<u32>*>(base + a); }
        u64 Raw64(u32 a) const { return *reinterpret_cast<const Unaligned<u64>*>(base + a); }
        float F32(u32 a) const { const u32 v = U32(a); float f; memcpy(&f, &v, 4); return f; }
        uint8x16_t Raw128(u32 a) const { return vld1q_u8(base + a); }
        float32x4_t V4(u32 a) const { return vreinterpretq_f32_u8(vrev32q_u8(Raw128(a))); } // lane k = the guest's word k
        // A prefetch never faults and changes nothing.
        void Ahead(u32 a) const { __builtin_prefetch(base + a, 0, 3); }

        template<typename T> using Unaligned [[gnu::aligned(1), gnu::may_alias]] = T;
    };

    struct Fast : Memory
    {
        static constexpr bool journal = false;

        void Put8(u32 a, u8 v) const { base[a] = v; }
        void Put16(u32 a, u16 v) const { *reinterpret_cast<Unaligned<u16>*>(base + a) = __builtin_bswap16(v); }
        void Put32(u32 a, u32 v) const { PutRaw32(a, __builtin_bswap32(v)); }
        void Put64(u32 a, u64 v) const { PutRaw64(a, __builtin_bswap64(v)); }
        void PutRaw32(u32 a, u32 v) const { *reinterpret_cast<Unaligned<u32>*>(base + a) = v; }
        void PutRaw64(u32 a, u64 v) const { *reinterpret_cast<Unaligned<u64>*>(base + a) = v; }
        void PutF32(u32 a, float f) const { u32 v; memcpy(&v, &f, 4); Put32(a, v); }
        void PutRaw128(u32 a, uint8x16_t v) const { vst1q_u8(base + a, v); }
        void PutV4(u32 a, float32x4_t v) const { PutRaw128(a, vrev32q_u8(vreinterpretq_u8_f32(v))); }
        // An interlocked add, as the original's lwarx/stwcx. loop: the value before it.
        u32 Add32(u32 a, i32 delta) const
        {
            auto* p = reinterpret_cast<u32*>(base + a); u32 old = __atomic_load_n(p, __ATOMIC_RELAXED);
            while (!__atomic_compare_exchange_n(p, &old, __builtin_bswap32(__builtin_bswap32(old) + u32(delta)), true, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) {}
            return __builtin_bswap32(old);
        }
    };

#ifdef UNLEASHED_NATIVE_GUARD
    struct Journal : Memory
    {
        static constexpr bool journal = true;

        static void Log(u8* base, u32 a, u32 size); // (native_scene.cpp: the bytes as they are, before they are written over)
        static u32 LogAdd(u8* base, u32 a, i32 delta);
        void Put8(u32 a, u8 v) const { Log(base, a, 1); Fast{ base }.Put8(a, v); }
        void Put16(u32 a, u16 v) const { Log(base, a, 2); Fast{ base }.Put16(a, v); }
        void Put32(u32 a, u32 v) const { Log(base, a, 4); Fast{ base }.Put32(a, v); }
        void Put64(u32 a, u64 v) const { Log(base, a, 8); Fast{ base }.Put64(a, v); }
        void PutRaw32(u32 a, u32 v) const { Log(base, a, 4); Fast{ base }.PutRaw32(a, v); }
        void PutRaw64(u32 a, u64 v) const { Log(base, a, 8); Fast{ base }.PutRaw64(a, v); }
        void PutF32(u32 a, float v) const { Log(base, a, 4); Fast{ base }.PutF32(a, v); }
        void PutRaw128(u32 a, uint8x16_t v) const { Log(base, a, 16); Fast{ base }.PutRaw128(a, v); }
        void PutV4(u32 a, float32x4_t v) const { Log(base, a, 16); Fast{ base }.PutV4(a, v); }
        u32 Add32(u32 a, i32 delta) const { return LogAdd(base, a, delta); }
    };

    void GuardIndirect(PPCContext& ctx, u8* base, u32 target); // the checker's form of a call through a pointer
#define GN_CALL(m, address, ctx) do { if constexpr (decltype(m)::journal) jt_sub_##address(ctx, (m).base); else sub_##address(ctx, (m).base); } while (0)
#define GN_INDIRECT(m, target, ctx) do { const uint32_t t_ = (target); if constexpr (decltype(m)::journal) guest_native::GuardIndirect(ctx, (m).base, t_); \
    else { uint8_t* const base = (m).base; PPC_CALL_INDIRECT_FUNC(t_); } } while (0)
    // A branch that real play takes rarely: the checker's report says how often each was taken, 0 as well.
#define GN_PATH(name) do { if constexpr (M::journal) { static uint32_t n_ = 0; static const bool b_ = (guest_native::GuardPath(__FILE__, name, &n_), true); (void)b_; n_++; } } while (0)
    void GuardPath(const char* file, const char* name, uint32_t* count);
#else
    // Calls a function of the game, or the port's own form of it: arguments and results in ctx, as the game's code does it.
#define GN_CALL(m, address, ctx) sub_##address(ctx, (m).base)
    // Calls through a pointer of the game.
#define GN_INDIRECT(m, target, ctx) do { uint8_t* const base = (m).base; const uint32_t t_ = (target); PPC_CALL_INDIRECT_FUNC(t_); } while (0)
#define GN_PATH(name) do {} while (0)
#endif
}
