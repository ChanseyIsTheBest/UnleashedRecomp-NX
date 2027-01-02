// [Switch] The hand-written natives of natives/ (guest_native.h says what they are): their hooks, their switches, and the checked build.
//   SwitchNativeScene      all of them on or off; SwitchNativeSceneOff "82XXXXXX 82YYYYYY" turns single ones off. A phase of
//                          SwitchDeko3DGpuPhases can turn all off and on in one run ("nosceneNatives": gpu/scene_passes.inl).
//   UNLEASHED_NATIVE_GUARD (cmake -DUNLEASHED_RECOMP_SWITCH_NATIVE_GUARD=ON, after tools/native_guard.py): each native's first calls and then one in
//                          SwitchVerifyEvery run twice more on the same live state, as the original and as the native, and are compared.
#include <stdafx.h>

#if defined(__SWITCH__)

#include <kernel/memory.h>
#include <user/config.h>
#include "native_scene.h"
#include "natives/guest_native.h"

#include <atomic>

using namespace guest_native;

bool g_sceneNatives = false;

namespace
{
    struct Native
    {
        const char* address;
        const char* what;
        bool on;
        std::atomic<uint32_t> refused;
    };
}

#define GUEST_NATIVE(address, what, free) PPC_FUNC_IMPL(__imp__sub_##address);
#include "natives/native_list.inl"
#undef GUEST_NATIVE
#ifdef UNLEASHED_NATIVE_GUARD
#include "native_scene_guard.inl"
#endif


#define GUEST_NATIVE(address, what, free) N_##address,
enum : uint32_t
{
#include "natives/native_list.inl"
    N_COUNT
};
#undef GUEST_NATIVE

#define GUEST_NATIVE(address, what, free) { #address, what, true, 0 },
static Native g_natives[] =
{
#include "natives/native_list.inl"
    { nullptr, nullptr, false, 0 }
};
#undef GUEST_NATIVE

// The natives themselves, one file each.
#include "natives/native_all.h"

template<uint32_t Index, typename F>
[[gnu::always_inline]] static inline void RunNative(PPCContext& ctx, uint8_t* base, PPCFunc* original, F native)
{
    if (!g_sceneNatives || !g_natives[Index].on) [[unlikely]]
    {
        original(ctx, base);
        return;
    }

    if (!native(Fast{ base }, ctx)) [[unlikely]]
    {
        g_natives[Index].refused.fetch_add(1, std::memory_order_relaxed);
        original(ctx, base);
    }
}

#ifdef UNLEASHED_NATIVE_GUARD
#define GN_RUN(address) \
    { \
        if (!GuardNative(#address, N_##address, ctx, base, jt_sub_##address, \
                [](PPCContext& c, uint8_t* b) { return Native_##address(Journal{ { b } }, c); })) return; \
        RunNative<N_##address>(ctx, base, __imp__sub_##address, [](Fast m, PPCContext& c) { return Native_##address(m, c); }); \
    }
#else
#define GN_RUN(address) { RunNative<N_##address>(ctx, base, __imp__sub_##address, [](Fast m, PPCContext& c) { return Native_##address(m, c); }); }
#endif

// The hooks. (Written out, one a line: tools/base-codegen/port_hooks.py finds the functions this port replaces by these lines. 82E29020 and 82E2C1B8,
// which gpu/unseen_walk.inl hooks, would be called from there.)
#include "natives/native_hooks.inl"
#ifdef GN_HAS_82E29020 // (native_all.h)
void SceneNative_82E29020(PPCContext& __restrict ctx, uint8_t* base) GN_RUN(82E29020)
#else
PPC_FUNC_IMPL(__imp__sub_82E29020);
void SceneNative_82E29020(PPCContext& __restrict ctx, uint8_t* base) { __imp__sub_82E29020(ctx, base); }
#endif
#ifdef GN_HAS_82E2C1B8
void SceneNative_82E2C1B8(PPCContext& __restrict ctx, uint8_t* base) GN_RUN(82E2C1B8)
#else
PPC_FUNC_IMPL(__imp__sub_82E2C1B8);
void SceneNative_82E2C1B8(PPCContext& __restrict ctx, uint8_t* base) { __imp__sub_82E2C1B8(ctx, base); }
#endif

void InitSceneNatives()
{
    g_sceneNatives = Config::SwitchNativeScene;
    const std::string off = Config::SwitchNativeSceneOff;
    uint32_t count = 0;
    for (uint32_t i = 0; i < N_COUNT; i++)
    {
        g_natives[i].on = off.find(g_natives[i].address) == std::string::npos;
        count += g_natives[i].on;
    }

    fprintf(stderr, "[native] the scene's natives: %s, %u of %u\n", g_sceneNatives ? "on" : "off", count, uint32_t(N_COUNT));
#ifdef UNLEASHED_NATIVE_GUARD
    fprintf(stderr, "[native] GUARD: each is run against the original (1 call in %u after the first %u)\n", uint32_t(std::max<int32_t>(1, Config::SwitchVerifyEvery)), GUARD_FIRST);
#endif
}

// The calls each native refused since the last report (they ran as the original): one line every 30 seconds, nothing when there were none.
void ReportSceneNatives()
{
    for (uint32_t i = 0; i < N_COUNT; i++)
        if (const uint32_t n = g_natives[i].refused.exchange(0, std::memory_order_relaxed))
            fprintf(stderr, "[native] %s refused %u calls\n", g_natives[i].address, n);
#ifdef UNLEASHED_NATIVE_GUARD
    GuardReport();
#endif
}

#else

void InitSceneNatives() {}
void ReportSceneNatives() {}
bool g_sceneNatives = false;

#endif
