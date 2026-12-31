// The base's names in this port's words, for the code that tools/switch-base-rules.py writes; its rules' own macros follow.
#pragma once
#include <arm_neon.h>
#include <bit>
#include <cstdint>

typedef uint8_t u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;

#define REX_FUNC_PROLOGUE PPC_FUNC_PROLOGUE
#define REX_CALL_INDIRECT_FUNC PPC_CALL_INDIRECT_FUNC
#define REX_LOOP_BARRIER PPC_LOOP_BARRIER
#define REX_GUEST_SYNC PPC_SYNC
#define REX_GUEST_LWSYNC PPC_LWSYNC
#define REX_GUEST_CASStoreConditional32 PPCStoreConditional32
#define REX_GUEST_CASStoreConditional64 PPCStoreConditional64
#define REX_LOAD_U8 PPC_LOAD_U8
#define REX_LOAD_U16 PPC_LOAD_U16
#define REX_LOAD_U32 PPC_LOAD_U32
#define REX_LOAD_U64 PPC_LOAD_U64
#define REX_LOAD_D_U8 PPC_LOAD_U8_D
#define REX_LOAD_D_U16 PPC_LOAD_U16_D
#define REX_LOAD_D_U32 PPC_LOAD_U32_D
#define REX_LOAD_D_U64 PPC_LOAD_U64_D
#define REX_STORE_U8 PPC_STORE_U8
#define REX_STORE_U16 PPC_STORE_U16
#define REX_STORE_U32 PPC_STORE_U32
#define REX_STORE_U64 PPC_STORE_U64
#define REX_STORE_D_U8 PPC_STORE_U8_D
#define REX_STORE_D_U16 PPC_STORE_U16_D
#define REX_STORE_D_U32 PPC_STORE_U32_D
#define REX_STORE_D_U64 PPC_STORE_U64_D
#define REX_MM_LOAD_U8 PPC_MM_LOAD_U8
#define REX_MM_LOAD_U16 PPC_MM_LOAD_U16
#define REX_MM_LOAD_U32 PPC_MM_LOAD_U32
#define REX_MM_LOAD_U64 PPC_MM_LOAD_U64
#define REX_MM_STORE_U8 PPC_MM_STORE_U8
#define REX_MM_STORE_U16 PPC_MM_STORE_U16
#define REX_MM_STORE_U32 PPC_MM_STORE_U32
#define REX_MM_STORE_U64 PPC_MM_STORE_U64

namespace rex::ppc
{
    [[gnu::always_inline]] inline double SingleToDoubleAnyMode(u32 bits) noexcept { return PPCFloatToDoubleAnyMode(bits); }
}

// The 16 bytes of a guest vector the other way round (ppc_context.h's VectorMaskL, without loading a table).
[[gnu::always_inline]] inline simde__m128i REX_BSWAP128(simde__m128i value) noexcept
{
    const uint8x16_t halves = vrev64q_u8(simde__m128i_to_neon_u8(value));
    return simde__m128i_from_neon_u8(vextq_u8(halves, halves, 8));
}
#define REX_RAW_ADDR(address) (base + uint32_t(address))
#define REX_RAW_ADDR_W(address) (base + uint32_t(address)) // (of a vector store: the recorder below tells the two apart)

#ifdef UNLEASHED_RECOMP_PREDICTOR // the prefetches and trail writes that prefetch_ahead.py put into the code; else they are nothing
#define RENUT_PREFETCH_AHEAD
#endif

#ifdef UNLEASHED_RECOMP_MISS_TRACE
// The recorder of the memory predictor's rules (docs/SWITCH-DEKO3D.md, "The memory predictor"; cpu/miss_trace.cpp): while it
// is on, every guest access goes into a file in the format of the base's tools/miss_replay.cpp. A test build's, never a release's.
struct RexMissSite
{
    u32 line;
    u32 number;
};
extern "C" int g_rexMissTracing;
extern "C" void RexMissTrace(RexMissSite* site, const char* file, u32 address, u32 value, u32 kind) noexcept;
#define REX_MISS_(address, value, kind) \
    ({ \
        static RexMissSite rexMissSite_{ __LINE__, 0 }; \
        if (__builtin_expect(__atomic_load_n(&g_rexMissTracing, __ATOMIC_RELAXED), 0)) \
            RexMissTrace(&rexMissSite_, __FILE__, (address), (value), (kind)); \
    })
#define REX_MISS_LOAD_(address, value, ...) \
    ({ const u32 rexMissAddress_ = (u32)(address); const auto rexMissValue_ = __VA_ARGS__; REX_MISS_(rexMissAddress_, value, 0); rexMissValue_; })
#define REX_MISS_STORE_(address, ...) \
    ({ const u32 rexMissAddress_ = (u32)(address); __VA_ARGS__; REX_MISS_(rexMissAddress_, 0, 1); })
#undef REX_LOAD_U8
#undef REX_LOAD_U16
#undef REX_LOAD_U32
#undef REX_LOAD_U64
#undef REX_LOAD_D_U8
#undef REX_LOAD_D_U16
#undef REX_LOAD_D_U32
#undef REX_LOAD_D_U64
#undef REX_STORE_U8
#undef REX_STORE_U16
#undef REX_STORE_U32
#undef REX_STORE_U64
#undef REX_STORE_D_U8
#undef REX_STORE_D_U16
#undef REX_STORE_D_U32
#undef REX_STORE_D_U64
#undef REX_RAW_ADDR
#undef REX_RAW_ADDR_W
#undef PPC_PREFETCH
#undef PPC_PREFETCH_STORE
#define REX_LOAD_U8(x) REX_MISS_LOAD_(x, 0, PPC_LOAD_U8(x))
#define REX_LOAD_U16(x) REX_MISS_LOAD_(x, 0, PPC_LOAD_U16(x))
#define REX_LOAD_U32(x) REX_MISS_LOAD_(x, rexMissValue_, PPC_LOAD_U32(x))
#define REX_LOAD_U64(x) REX_MISS_LOAD_(x, 0, PPC_LOAD_U64(x))
#define REX_LOAD_D_U8(r, d) REX_MISS_LOAD_((u32)(r) + (d), 0, PPC_LOAD_U8_D(r, d))
#define REX_LOAD_D_U16(r, d) REX_MISS_LOAD_((u32)(r) + (d), 0, PPC_LOAD_U16_D(r, d))
#define REX_LOAD_D_U32(r, d) REX_MISS_LOAD_((u32)(r) + (d), rexMissValue_, PPC_LOAD_U32_D(r, d))
#define REX_LOAD_D_U64(r, d) REX_MISS_LOAD_((u32)(r) + (d), 0, PPC_LOAD_U64_D(r, d))
#define REX_STORE_U8(x, y) REX_MISS_STORE_(x, PPC_STORE_U8(x, y))
#define REX_STORE_U16(x, y) REX_MISS_STORE_(x, PPC_STORE_U16(x, y))
#define REX_STORE_U32(x, y) REX_MISS_STORE_(x, PPC_STORE_U32(x, y))
#define REX_STORE_U64(x, y) REX_MISS_STORE_(x, PPC_STORE_U64(x, y))
#define REX_STORE_D_U8(r, d, y) REX_MISS_STORE_((u32)(r) + (d), PPC_STORE_U8_D(r, d, y))
#define REX_STORE_D_U16(r, d, y) REX_MISS_STORE_((u32)(r) + (d), PPC_STORE_U16_D(r, d, y))
#define REX_STORE_D_U32(r, d, y) REX_MISS_STORE_((u32)(r) + (d), PPC_STORE_U32_D(r, d, y))
#define REX_STORE_D_U64(r, d, y) REX_MISS_STORE_((u32)(r) + (d), PPC_STORE_U64_D(r, d, y))
#define REX_RAW_ADDR(x) ({ const u32 rexMissAddress_ = (u32)(x); REX_MISS_(rexMissAddress_, 0, 0); base + rexMissAddress_; })
#define REX_RAW_ADDR_W(x) ({ const u32 rexMissAddress_ = (u32)(x); REX_MISS_(rexMissAddress_, 0, 1); base + rexMissAddress_; })
#define PPC_PREFETCH(x) REX_MISS_((u32)(x) & ~127u, 0, 2)
#define PPC_PREFETCH_STORE(x) REX_MISS_((u32)(x) & ~127u, 0, 2)
#endif

#ifdef UNLEASHED_RECOMP_BASE_RULES_VERIFY
// Every value a rule put in place of a load is compared with the load; the load's is used (gpu-less checks: main log).
#define REX_STACK_FWD_VERIFY
extern "C" void RexRoMismatch(unsigned address) noexcept;
extern "C" volatile unsigned long long g_rex_ro_checked;
template <typename T>
[[gnu::always_inline]] inline T RexRoCheck(T memory, T constant, unsigned address) noexcept
{
    g_rex_ro_checked = g_rex_ro_checked + 1;
    if (memory != constant) [[unlikely]]
        RexRoMismatch(address);
    return memory;
}
#define REX_RO_U8(a, v) RexRoCheck<u8>(PPC_LOAD_U8(a), (u8)(v), (a))
#define REX_RO_U16(a, v) RexRoCheck<u16>(PPC_LOAD_U16(a), (u16)(v), (a))
#define REX_RO_U32(a, v) RexRoCheck<u32>(PPC_LOAD_U32(a), (u32)(v), (a))
#define REX_RO_U64(a, v) RexRoCheck<u64>(PPC_LOAD_U64(a), (u64)(v), (a))
[[gnu::always_inline]] inline simde__m128i RexRoCheckV128(simde__m128i memory, simde__m128i constant, unsigned address) noexcept
{
    g_rex_ro_checked = g_rex_ro_checked + 1;
    if (simde_mm_movemask_epi8(simde_mm_cmpeq_epi8(memory, constant)) != 0xFFFF) [[unlikely]]
        RexRoMismatch(address);
    return memory;
}
#define REX_RO_V128(a, hi, lo) RexRoCheckV128(REX_BSWAP128(simde_mm_load_si128((simde__m128i*)REX_RAW_ADDR(a))), \
    simde_mm_set_epi64x((int64_t)(hi), (int64_t)(lo)), (a))
#define REX_RO_CFG_U8(a, v, load) RexRoCheck<u8>((u8)(load), (u8)(v), (a))
#define REX_RO_CFG_U16(a, v, load) RexRoCheck<u16>((u16)(load), (u16)(v), (a))
#define REX_RO_CFG_U32(a, v, load) RexRoCheck<u32>((u32)(load), (u32)(v), (a))
#define REX_RO_CFG_U64(a, v, load) RexRoCheck<u64>((u64)(load), (u64)(v), (a))
#endif
