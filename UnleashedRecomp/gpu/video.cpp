#include "video.h"

#include "imgui/imgui_common.h"
#include "imgui/imgui_snapshot.h"
#include "imgui/imgui_font_builder.h"

#include <app.h>
#include <bc_diff.h>
#include <cpu/guest_thread.h>
#include <decompressor.h>
#include <hid/input_script.h>
#include <cpu/miss_trace.h>
#include <kernel/function.h>
#include <kernel/heap.h>
#include <hid/hid.h>
#include <kernel/memory.h>
#include <kernel/xdbf.h>
#include <res/bc_diff/button_bc_diff.bin.h>
#include <res/font/im_font_atlas.dds.h>
#include <shader/shader_cache.h>
#include <SWA.h>
#include <ui/achievement_menu.h>
#include <ui/achievement_overlay.h>
#include <ui/button_guide.h>
#include <ui/fader.h>
#include <ui/imgui_utils.h>
#include <ui/installer_wizard.h>
#include <ui/message_window.h>
#include <ui/options_menu.h>
#include <ui/game_window.h>
#include <ui/black_bar.h>
#include <patches/aspect_ratio_patches.h>
#include <user/config.h>
#include <user/paths.h>
#include <sdl_listener.h>
#include <xxHashMap.h>
#include <os/process.h>
#include <version.h>

#if defined(ASYNC_PSO_DEBUG) || defined(PSO_CACHING)
#include <magic_enum/magic_enum.hpp>
#endif

#if defined(__SWITCH__)
#include <condition_variable>
#include <cstdarg>
#include <os/switch_overlay.h>
#include <os/switch_cpu_profiler.h>
#include <os/switch_memory_trail.h>
#include <os/switch_stall_watch.h>
#include <switch_build_id.h>

// Minimal libnx declarations (avoids pulling <switch.h> macros into this TU).
extern "C"
{
    void svcSleepThread(int64_t nano);
    uint32_t svcSetThreadPriority(uint32_t handle, uint32_t priority);
    uint32_t svcSetThreadCoreMask(uint32_t handle, int32_t preferredCore, uint32_t affinityMask);
    uint32_t svcGetInfo(uint64_t* out, uint32_t id0, uint32_t handle, uint64_t id1);
    uint32_t threadGetCurHandle(void);
}

// [Switch] SwitchHostThreadCores: the port's busy threads start on a core of their own (the render thread on
// core 1, pipeline compilation on core 2) instead of the process's default core 0, where the game's main
// thread runs; they may still run on every core of the process. Set once the configuration is loaded
// (CreateHostDevice): the render and pipeline task threads start during static initialisation.
static std::atomic<bool> g_hostThreadCoresReady{ false };

static void SetHostThreadCore(int32_t core)
{
    if (!Config::SwitchHostThreadCores)
        return;

    uint64_t processCores = 0;
    if (svcGetInfo(&processCores, 0 /* InfoType_CoreMask */, 0xFFFF8001 /* CUR_PROCESS_HANDLE */, 0) != 0 || processCores == 0)
        processCores = 0x7;

    if ((processCores & (uint64_t(1) << core)) != 0)
        svcSetThreadCoreMask(threadGetCurHandle(), core, uint32_t(processCores));
}
#endif

#define UNLEASHED_RECOMP
#include "../../tools/XenosRecomp/XenosRecomp/shader_common.h"

#ifdef UNLEASHED_RECOMP_D3D12
#include "shader/blend_color_alpha_ps.hlsl.dxil.h"
#include "shader/copy_vs.hlsl.dxil.h"
#include "shader/copy_color_ps.hlsl.dxil.h"
#include "shader/copy_depth_ps.hlsl.dxil.h"
#include "shader/csd_filter_ps.hlsl.dxil.h"
#include "shader/csd_no_tex_vs.hlsl.dxil.h"
#include "shader/csd_vs.hlsl.dxil.h"
#include "shader/enhanced_motion_blur_ps.hlsl.dxil.h"
#include "shader/gamma_correction_ps.hlsl.dxil.h"
#include "shader/gaussian_blur_3x3.hlsl.dxil.h"
#include "shader/gaussian_blur_5x5.hlsl.dxil.h"
#include "shader/gaussian_blur_7x7.hlsl.dxil.h"
#include "shader/gaussian_blur_9x9.hlsl.dxil.h"
#include "shader/imgui_ps.hlsl.dxil.h"
#include "shader/imgui_vs.hlsl.dxil.h"
#include "shader/movie_ps.hlsl.dxil.h"
#include "shader/movie_vs.hlsl.dxil.h"
#include "shader/resolve_msaa_color_2x.hlsl.dxil.h"
#include "shader/resolve_msaa_color_4x.hlsl.dxil.h"
#include "shader/resolve_msaa_color_8x.hlsl.dxil.h"
#include "shader/resolve_msaa_depth_2x.hlsl.dxil.h"
#include "shader/resolve_msaa_depth_4x.hlsl.dxil.h"
#include "shader/resolve_msaa_depth_8x.hlsl.dxil.h"
#endif

#if defined(__SWITCH__)
// [deko3d] Made by tools/deko3d/app_shaders.py.
#include <gpu/deko3d_port.h>
#include <gpu/deko3d_cmaa2.h>
#include <gpu/deko3d_smooth.h>
#include <gpu/deko3d_dynamic_scale.h>
#include <gpu/deko3d_fsr3.h>
#include <gpu/deko3d_scene_scale.h>
#include <gpu/deko3d_upscale.h>
#include <plume_deko3d.h>
#include <gpu/lsfg/dynamic_budget.h>
#include <gpu/lsfg/lsfg_port_keys.h>
#include <gpu/lsfg/lsfg_present.h>
#include <gpu/lsfg/lsfg_status.h>
#include "shader/blend_color_alpha_ps.hlsl.deko3d.h"
#include "shader/copy_vs.hlsl.deko3d.h"
#include "shader/copy_conditional_vs.hlsl.deko3d.h"
#include "shader/copy_color_ps.hlsl.deko3d.h"
#include "shader/copy_depth_ps.hlsl.deko3d.h"
#include "shader/csd_filter_ps.hlsl.deko3d.h"
#include "shader/csd_no_tex_vs.hlsl.deko3d.h"
#include "shader/csd_vs.hlsl.deko3d.h"
#include "shader/enhanced_motion_blur_ps.hlsl.deko3d.h"
#include "shader/gamma_correction_ps.hlsl.deko3d.h"
#include "shader/gaussian_blur_3x3.hlsl.deko3d.h"
#include "shader/gaussian_blur_5x5.hlsl.deko3d.h"
#include "shader/gaussian_blur_7x7.hlsl.deko3d.h"
#include "shader/gaussian_blur_9x9.hlsl.deko3d.h"
#include "shader/imgui_ps.hlsl.deko3d.h"
#include "shader/imgui_vs.hlsl.deko3d.h"
#include "shader/movie_ps.hlsl.deko3d.h"
#include "shader/movie_vs.hlsl.deko3d.h"
#include "shader/resolve_msaa_color_2x.hlsl.deko3d.h"
#include "shader/resolve_msaa_color_4x.hlsl.deko3d.h"
#include "shader/resolve_msaa_color_8x.hlsl.deko3d.h"
#include "shader/resolve_msaa_depth_2x.hlsl.deko3d.h"
#include "shader/resolve_msaa_depth_4x.hlsl.deko3d.h"
#include "shader/resolve_msaa_depth_8x.hlsl.deko3d.h"
#include "shader/deko3d/ui_rects_vs.h"
#include "shader/deko3d/ui_start_ps.h"
#include "shader/deko3d/post_dof_alpha_ps.h"
#include "shader/deko3d/post_dof_alpha_short_ps.h"
#include "shader/deko3d/post_dof_alpha_sky_ps.h"
#include "shader/deko3d/post_dof_alpha_sky_short_ps.h"
#include "shader/deko3d/post_dof_mix_focus_ps.h"
#include "shader/deko3d/post_dof_mix_ps.h"
#include "shader/deko3d/post_dof_mix_sky_focus_ps.h"
#include "shader/deko3d/post_dof_mix_sky_ps.h"
#include "shader/deko3d/post_downsample_24_ps.h"
#include "shader/deko3d/post_downsample_48_ps.h"
#include "shader/deko3d/post_downsample_96_ps.h"
#include "shader/deko3d/post_glow_dof_ps.h"
#include "shader/deko3d/post_glow_dof_short_ps.h"
#include "shader/deko3d/post_glow_dof_sky_ps.h"
#include "shader/deko3d/post_glow_dof_sky_short_ps.h"
#include "shader/deko3d/post_light_shaft_ps.h"
#include "shader/deko3d/post_light_shaft_regs_ps.h"
#include "shader/deko3d/post_motion_blur_every_ps.h"
#include "shader/deko3d/post_motion_blur_ps.h"
#include "shader/deko3d/post_motion_blur_regs_ps.h"
#include "shader/deko3d/post_motion_blur_unseen_ps.h"
#include "shader/deko3d/post_star_12_regs_ps.h"
#include "shader/deko3d/post_star_15_regs_ps.h"
#endif

#ifdef _WIN32
extern "C"
{
    __declspec(dllexport) unsigned long NvOptimusEnablement = 0x00000001;
    __declspec(dllexport) int AmdPowerXpressRequestHighPerformance = 1;
}
#endif

#ifdef UNLEASHED_RECOMP_D3D12
namespace plume
{
    extern std::unique_ptr<RenderInterface> CreateD3D12Interface();
}
#endif

#if defined(__SWITCH__) && defined(SPEC_CONSTANT_CONSTANTS_UBO)
// Shader constants in uniform buffers (set 4), a hardware constant bank on the Switch's GPU.
#define UNLEASHED_RECOMP_CONSTANTS_UBO
static constexpr uint32_t CONSTANTS_UBO_SET_INDEX = 4;
static RenderDescriptorSetBuilder g_constantsUboSetBuilder;
#endif

#if defined(__SWITCH__) && defined(SPEC_CONSTANT_TEXTURE_SIZE)
// SPEC_CONSTANT_TEXTURE_SIZE and/or SPEC_CONSTANT_TEXTURE_SIZE_VERIFY, ORed into every pipeline.
static uint32_t g_textureSizeSpecBits = 0;
#endif

#if defined(__SWITCH__) && defined(SPEC_CONSTANT_SHADOW_GATHER)
// Translator features of XenosRecomp-switch-perf.patch that the renderer switches per pipeline. All
// are decided once in CreateHostDevice. See docs/SWITCH-PERFORMANCE.md.
#define UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// SPEC_CONSTANT_SHADOW_GATHER and/or SPEC_CONSTANT_SHADOW_GATHER_VERIFY, ORed into every pipeline.
static uint32_t g_shadowGatherSpecBits = 0;
// Pipelines of vertex shaders that branch on mrgHasBone get a variant for the value of the draw.
static bool g_bonesSpecialization = false;
// [deko3d] SwitchDeko3DDarkLights: bits of the pixel shader's constant (tools/deko3d/port_passes.py, pass dark; pack_shaders.py puts them
// into the masks of the shaders that test them). The eye light's colours are black in this draw; and how many of the four local lights are,
// counted from the last one.
static constexpr uint32_t SPEC_CONSTANT_EYE_LIGHT_DARK = 1u << 26;
static constexpr uint32_t SPEC_CONSTANT_LOCAL_LIGHTS_DARK_SHIFT = 27;
static constexpr uint32_t SPEC_CONSTANT_DARK_LIGHTS = SPEC_CONSTANT_EYE_LIGHT_DARK | 7u << SPEC_CONSTANT_LOCAL_LIGHTS_DARK_SHIFT;
static bool g_darkLights = false;
static uint32_t g_darkLightBits = 0; // Of the pixel constants now set.
static bool IsBlack(uint32_t pixelConstant);
static uint32_t DarkLightBits();
// Unused oC0 components (SPEC_CONSTANT_UNUSED_COLOR_SHIFT) and vertex outputs (constants 1-3).
static bool g_trimPixelOutputs = false;
static bool g_trimVertexOutputs = false;
// SwitchPrecompileBonesVariants: loading screens also build the mrgHasBone variant a model will use.
static bool g_precompileBonesVariants = false;
#endif

#if defined(__SWITCH__)
// [Switch] SwitchStreamingBuffers, decided once in CreateHostDevice (see StreamBuffer).
static bool g_streamingBuffers = false;
// [Switch] SwitchLazyResolves, SwitchResolveHandOver, SwitchKeepResolvesPending (see TryResolveHandOver)
// and SwitchSkipUnusedPixelConstants, decided once in CreateHostDevice.
static bool g_lazyResolves = false;
static bool g_resolveHandOver = false;
static bool g_keepResolvesPending = false;
static bool g_skipUnusedPixelConstants = false;
// Between ProcBeginCommandList and the end of ProcExecuteCommandList (render thread).
static bool g_commandListOpen = false;
// [Switch] SwitchCoverageHandOver (TryCoverageHandOver), SwitchTrimConstantUploads (ConstantBytesToUpload)
// and SwitchAlphaTestEarlyOut (the SPEC_CONSTANT_ALPHA_TEST_EARLY_OUT bit ORed into every pipeline).
static bool g_coverageHandOver = false;
static bool g_trimConstantUploads = false;
static uint32_t g_alphaTestEarlyOutBit = 0;
// Bytes of each constant block uploaded last in the frame (ConstantBytesToUpload).
static uint32_t g_vertexConstantBytesUploaded = 0;
static uint32_t g_pixelConstantBytesUploaded = 0;
// [Switch] SwitchSparseConstantCopies (EnqueueShaderConstants), SwitchShadowGatherSpecialization
// (SpecializationBits) and SwitchEagerSampleTransitions (FlushRenderStateForRenderThread).
static bool g_sparseConstantCopies = false;
static bool g_shadowGatherSpecialization = false;
static bool g_eagerSampleTransitions = false;
// [Switch] SwitchBatchSeveralDraws (LocalRenderCommandQueue::submit, game thread).
static bool g_batchSeveralDraws = false;
// The colour surface of the previous draw (render thread; reset every frame).
static struct GuestSurface* g_lastColorSurface = nullptr;
// [Switch] Round 7, decided once in CreateHostDevice (docs/SWITCH-PERFORMANCE.md):
//  SwitchSingleCopyTriangle: the port's full-screen passes (resolve copies, coverage fix-ups, the gamma
//    pass) draw the one triangle copy_vs builds, instead of that triangle and a second one over half of it.
//  SwitchExactCoverage: a hand-over at a draw that provably covers the whole target (IsExactFullScreenDraw)
//    needs neither the coverage stencil marks nor the fix-up.
//  SwitchSkipOverwrittenClears: a colour clear such a draw overwrites entirely is not made (DeferredClear).
//  SwitchSkipNoOpDraws: a draw that writes no colour channel and no depth is not sent.
//  SwitchAlphaTestSink, SwitchSkipTransparentPixels: SPEC_CONSTANT_ALPHA_TEST_SINK and _BLEND_SKIP_*.
//  SwitchSkipRedundantRenderStates, SwitchSkipRedundantSamplerStates: the game thread does not send a render
//    or sampler state again when the render thread already has that value (StateFilter).
//  SwitchPipelineLookupCache, SwitchSamplerCache: render thread lookups kept for states seen before.
static bool g_singleCopyTriangle = false;
static bool g_exactCoverage = false;
static bool g_skipOverwrittenClears = false;
static bool g_skipNoOpDraws = false;
static bool g_skipRestoreDraws = false;
static uint32_t g_alphaTestSinkBit = 0;
static uint32_t g_alphaTestQuadSinkBit = 0;
static bool g_skipTransparentPixels = false;
static bool g_skipRedundantRenderStates = false;
static bool g_skipRedundantSamplerStates = false;
static bool g_pipelineLookupCache = false;
static bool g_samplerCache = false;
// [Switch] Round 9 GPU (docs/SWITCH-PERFORMANCE.md):
//  SwitchCarryClears: a deferred colour clear (DeferredClear) also waits through target changes, depth clears and
//    draws into other targets, which do not touch its surface, so it is made in the pass that next draws into it.
//  SwitchSkipOverwrittenDepthClears: a depth clear waits the same way (DeferredDepthClear); when the next draw
//    into that depth buffer writes every one of its pixels regardless of the old values, the clear is not made.
//  SwitchEagerDepthTransitions: SwitchEagerSampleTransitions for depth buffers left with pending resolves.
static bool g_carryClears = false;
static bool g_deferDepthClears = false;
static bool g_eagerDepthTransitions = false;
// The depth buffer of the previous draw (render thread; reset every frame).
static struct GuestSurface* g_lastDepthSurface = nullptr;
#endif

#pragma pack(push, 1)
struct PipelineState
{
    GuestShader* vertexShader = nullptr;
    GuestShader* pixelShader = nullptr;
    GuestVertexDeclaration* vertexDeclaration = nullptr;
    bool instancing = false;
    bool zEnable = true;
    bool zWriteEnable = true;
    RenderBlend srcBlend = RenderBlend::ONE;
    RenderBlend destBlend = RenderBlend::ZERO;
    RenderCullMode cullMode = RenderCullMode::NONE;
    RenderComparisonFunction zFunc = RenderComparisonFunction::LESS;
    bool alphaBlendEnable = false;
    RenderBlendOperation blendOp = RenderBlendOperation::ADD;
    float slopeScaledDepthBias = 0.0f;
    int32_t depthBias = 0;
    RenderBlend srcBlendAlpha = RenderBlend::ONE;
    RenderBlend destBlendAlpha = RenderBlend::ZERO;
    RenderBlendOperation blendOpAlpha = RenderBlendOperation::ADD;
    uint32_t colorWriteEnable = uint32_t(RenderColorWriteEnable::ALL);
    RenderPrimitiveTopology primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    uint8_t vertexStrides[16]{};
    RenderFormat renderTargetFormat{};
    RenderFormat depthStencilFormat{};
    RenderSampleCounts sampleCount = RenderSampleCount::COUNT_1;
    bool enableAlphaToCoverage = false;
    uint32_t specConstants = 0;
    // [Switch] SwitchCoverageHandOver: the variant that also writes 1 to a stencil buffer of its own.
    uint8_t coverageStencil = 0;
    // [Switch] SwitchLsfgSceneOnly: the variant whose alpha says what is left of the scene (InterfaceLayer).
    uint8_t interfaceLayer = 0;
};
#pragma pack(pop)

struct UploadAllocation
{
    const RenderBuffer* buffer;
    uint64_t offset;
    uint8_t* memory;
    RenderDescriptorSet* constantsSet = nullptr; // Set 4 addressing the upload buffer of this allocation.
};

struct SharedConstants
{
    uint32_t texture2DIndices[16]{};
    uint32_t texture3DIndices[16]{};
    uint32_t textureCubeIndices[16]{};
    uint32_t samplerIndices[16]{};
    uint32_t booleans{};
    uint32_t swappedTexcoords{};
    float halfPixelOffsetX{};
    float halfPixelOffsetY{};
    float alphaThreshold{};
    // Bit s: the texture and sampler of 2D slot s make a gather return exactly the texels of point
    // fetches (XenosRecomp-switch-perf.patch, SPEC_CONSTANT_SHADOW_GATHER).
    uint32_t gatherableSlots{};
    float halfTexel[2]{}; // [deko3d] HalfTexel: 0.5 / textureSizes[HALF_TEXEL_SLOT] (port_passes.py, halftexel). 288 bytes (18 float4) to here.
    float textureSizes[16][2]{}; // Size of the 2D texture bound to each slot (XenosRecomp-switch-perf.patch).
};

static constexpr uint32_t HALF_TEXEL_SLOT = 13; // The scene's shadow map.
static_assert(offsetof(SharedConstants, halfTexel) == 17 * 16 + 8, "The pass halftexel reads float4 17, z and w.");
static_assert(sizeof(SharedConstants) == 416, "shader_common.h declares the shared block as float4 v[26].");
static_assert(offsetof(SharedConstants, samplerIndices) == 48 * 4, "PushedConstants::Push puts the samplers over the 48 texture words before them.");
static_assert(offsetof(SharedConstants, gatherableSlots) == 276, "XenosRecomp reads g_GatherableSlots at byte 276.");
static_assert(offsetof(SharedConstants, textureSizes) == 288, "XenosRecomp reads the texture sizes at byte 288 + slot * 8.");

// Depth bias values here are only used when the render device has 
// dynamic depth bias capability enabled. Otherwise, they get unused
// and the values get assigned in the pipeline state instead.

static GuestSurface* g_renderTarget;
static GuestSurface* g_depthStencil;
static RenderFramebuffer* g_framebuffer;
static RenderViewport g_viewport(0.0f, 0.0f, 1280.0f, 720.0f);
static PipelineState g_pipelineState;
static int32_t g_depthBias;
static float g_slopeScaledDepthBias;
// Kept in host byte order (swapped when set, only the range that changed), so each upload of the
// 4 KB / 3.5 KB block is a plain copy instead of a byte swap of the whole block. Same bytes uploaded.
static uint32_t g_vertexShaderConstants[0x400];
static uint32_t g_pixelShaderConstants[0x380];
static SharedConstants g_sharedConstants;
static GuestTexture* g_textures[16];
static RenderSamplerDesc g_samplerDescs[16];
static bool g_scissorTestEnable = false;
static RenderRect g_scissorRect;
static RenderVertexBufferView g_vertexBufferViews[16];
static RenderInputSlot g_inputSlots[16];
static RenderIndexBufferView g_indexBufferView({}, 0, RenderFormat::R16_UINT);

struct DirtyStates
{
    bool renderTargetAndDepthStencil;
    bool viewport;
    bool pipelineState;
    bool depthBias;
    bool sharedConstants;
    bool scissorRect;
    bool vertexShaderConstants;
    uint8_t vertexStreamFirst;
    uint8_t vertexStreamLast;
    bool indices;
    bool pixelShaderConstants;

    DirtyStates(bool value)
        : renderTargetAndDepthStencil(value)
        , viewport(value)
        , pipelineState(value)
        , depthBias(value)
        , sharedConstants(value)
        , scissorRect(value)
        , vertexShaderConstants(value)
        , vertexStreamFirst(value ? 0 : 255)
        , vertexStreamLast(value ? 15 : 0)
        , indices(value)
        , pixelShaderConstants(value)
    {
    }
};

static DirtyStates g_dirtyStates(true);

template<typename T>
static void SetDirtyValue(bool& dirtyState, T& dest, const T& src)
{
    if (dest != src)
    {
        dest = src;
        dirtyState = true;
    }
}

static constexpr size_t PROFILER_VALUE_COUNT = 256;
static size_t g_profilerValueIndex;

struct Profiler
{
    std::atomic<double> value;
    double values[PROFILER_VALUE_COUNT];
    std::chrono::steady_clock::time_point start;

    void Begin()
    {
        start = std::chrono::steady_clock::now();
    }

    void End()
    {
        value = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - start).count();
    }

    void Set(double v)
    {
        value = v;
    }

    void Reset()
    {
        End();
        Begin();
    }

    double UpdateAndReturnAverage()
    {
        values[g_profilerValueIndex] = value;
        return std::accumulate(values, values + PROFILER_VALUE_COUNT, 0.0) / PROFILER_VALUE_COUNT;
    }
};

static double g_applicationValues[PROFILER_VALUE_COUNT];
static Profiler g_gpuFrameProfiler;
static Profiler g_presentProfiler;
static Profiler g_updateDirectorProfiler;
static Profiler g_renderDirectorProfiler;
static Profiler g_frameFenceProfiler;
static Profiler g_presentWaitProfiler;
static Profiler g_swapChainAcquireProfiler;

static bool g_profilerVisible;
static bool g_profilerWasToggled;

// The Switch draws with deko3d, Windows with Direct3D 12.
#if defined(__SWITCH__)
static constexpr bool g_deko3d = true;
#else
static constexpr bool g_deko3d = false;
#endif

static bool g_triangleStripWorkaround = false;

static bool g_hardwareResolve = true;
static bool g_hardwareDepthResolve = true;

static std::unique_ptr<RenderInterface> g_interface;
static std::unique_ptr<RenderDevice> g_device;

static RenderDeviceCapabilities g_capabilities;

static constexpr size_t NUM_FRAMES = 2;
static constexpr size_t NUM_QUERIES = 2;

static uint32_t g_frame = 0;
static uint32_t g_nextFrame = 1;

static std::unique_ptr<RenderCommandQueue> g_queue;
static std::unique_ptr<RenderCommandList> g_commandLists[NUM_FRAMES];
static std::unique_ptr<RenderCommandFence> g_commandFences[NUM_FRAMES];
static std::unique_ptr<RenderQueryPool> g_queryPools[NUM_FRAMES];

#if defined(__SWITCH__)
// ------------------------------------------------------------------ GPU pass profiler
// [Switch] SwitchGpuPassProfiler = true: a GPU timestamp at the start of the frame and at every
// framebuffer change, so the time between two timestamps is the GPU time of one render pass
// (including the barrier waits in front of it). Passes are grouped by what they render to and by
// their order among passes with that target, averaged over ~300 frames and printed to stderr.
// Needed to aim further GPU work: the whole-frame GPU time does not say which pass costs what.
static constexpr uint32_t PASS_PROFILER_MAX_PASSES = 160;

// [Switch] SwitchGpuDrawProfiler = true (turns the pass profiler on as well): one more timestamp after
// every draw, so each draw gets the GPU time from the previous timestamp of its pass (the pass start
// or the draw before it) to its own. Draws are grouped by pass, as in the pass table, by shader pair
// and by the state that changes their cost; the most expensive groups of the most expensive passes
// are printed after each pass table. The timestamps are written at the end of the pipeline without
// draining it, so draws that overlap share their time; the flush in front of every timestamp costs
// some GPU time, so the totals read higher than with the pass profiler alone. Shaders are named by
// the hash of their Xbox 360 code. Timestamps go to pools of 128 so that only the unused tail of
// the last pool has to be written at the end of the frame (plume reads whole pools).
static constexpr uint32_t DRAW_PROFILER_POOL_SIZE = 128;
static constexpr uint32_t DRAW_PROFILER_MAX_POOLS = 32; // Up to 4096 draws per frame.

enum : uint32_t
{
    DRAW_PROFILER_BLEND = 1u << 0,
    DRAW_PROFILER_Z_WRITE = 1u << 1,
    DRAW_PROFILER_ALPHA_TEST = 1u << 2,
    DRAW_PROFILER_ALPHA_TO_COVERAGE = 1u << 3,
    DRAW_PROFILER_REVERSE_Z = 1u << 4,
    DRAW_PROFILER_NO_PIXEL_SHADER = 1u << 5,
    DRAW_PROFILER_INSTANCED = 1u << 6,
    DRAW_PROFILER_Z_FUNC_SHIFT = 8, // RenderComparisonFunction, UNKNOWN when depth testing is off.
};

// PassProfilerPass::kind. Resolve copies (surface to texture) get passes of their own, by what made
// them due; their "draws" are the copies.
enum : uint32_t
{
    PASS_PROFILER_PASS = 0,
    PASS_PROFILER_COPIES_BEFORE_DRAW = 1, // the surface was about to be drawn into (or sampled while bound)
    PASS_PROFILER_COPIES_AT_CLEAR = 2,    // the surface was about to be cleared
    PASS_PROFILER_COPIES_AT_PRESENT = 3,  // end of the frame
    PASS_PROFILER_COPIES_OTHER = 4,       // the surface went away, or the texture got a CPU update
    PASS_PROFILER_DEPTH_PREPASS = 5,      // not a copy: SwitchDepthPrepass's draws
    PASS_PROFILER_KINDS = 6
};

struct PassProfilerPass
{
    uint32_t width, height;
    RenderFormat colorFormat, depthFormat;
    uint32_t samples;
    uint32_t draws;
    uint32_t kind;
    const char* step; // SwitchGpuPassSteps: which of the port's own passes, or nullptr.
};

struct DrawProfilerDraw
{
    uint32_t pass;
    uint32_t state;
    uint64_t vertexShader;
    uint64_t pixelShader;
    uint32_t count; // Vertices or indices, times instances.
};

// Round 13: what the render thread did in one frame, from its report counters (PassProfilerReadCounters), for
// the slow-frame part of the report.
struct PassProfilerCounters
{
    uint64_t resolveCopies = 0;
    uint64_t resolvePixels = 0;
    uint64_t textureUpdates = 0;
    uint64_t bufferUnlocks = 0;
    uint64_t barrierBatches = 0;
    uint64_t midPassBarrierBatches = 0;
    uint64_t constantBytes = 0;
    uint64_t pipelines = 0;
    double pipelineMs = 0.0;

    void Add(const PassProfilerCounters& other)
    {
        resolveCopies += other.resolveCopies;
        resolvePixels += other.resolvePixels;
        textureUpdates += other.textureUpdates;
        bufferUnlocks += other.bufferUnlocks;
        barrierBatches += other.barrierBatches;
        midPassBarrierBatches += other.midPassBarrierBatches;
        constantBytes += other.constantBytes;
        pipelines += other.pipelines;
        pipelineMs += other.pipelineMs;
    }
};

struct PassProfilerFrame
{
    std::unique_ptr<RenderQueryPool> queries;
    std::unique_ptr<RenderQueryPool> pixelQueries; // SwitchGpuPixelCounters: PIXEL_COUNTERS entries for each timestamp of a pass
    std::vector<PassProfilerPass> passes;
    std::unique_ptr<RenderQueryPool> drawQueries[DRAW_PROFILER_MAX_POOLS];
    std::unique_ptr<RenderQueryPool> drawPixelQueries; // and for each draw's
    std::vector<DrawProfilerDraw> draws;
    PassProfilerCounters counters; // Round 13: this frame's share of the report counters.
    bool recorded = false;
};

struct PassProfilerTotal
{
    PassProfilerPass pass{};
    uint32_t ordinal = 0;
    double gpuMs = 0.0;
    uint64_t draws = 0;
    uint64_t shaded = 0, passed = 0, vertices = 0; // SwitchGpuPixelCounters
};

struct DrawProfilerKey
{
    uint32_t width, height;
    RenderFormat colorFormat, depthFormat;
    uint32_t samples;
    uint32_t ordinal;
    uint64_t vertexShader, pixelShader;
    uint32_t state;

    bool operator==(const DrawProfilerKey&) const = default;
};

struct DrawProfilerKeyHash
{
    using is_avalanching = void;

    uint64_t operator()(const DrawProfilerKey& key) const
    {
        const uint64_t words[] =
        {
            (uint64_t(key.width) << 32) | key.height,
            (uint64_t(key.colorFormat) << 32) | uint32_t(key.depthFormat),
            (uint64_t(key.samples) << 32) | key.ordinal,
            key.vertexShader,
            key.pixelShader,
            key.state
        };
        return XXH3_64bits(words, sizeof(words));
    }
};

struct DrawProfilerTotal
{
    double gpuMs = 0.0;
    uint64_t draws = 0;
    uint64_t count = 0;
    uint64_t shaded = 0, passed = 0, vertices = 0; // SwitchGpuPixelCounters
    uint64_t outsideDraws = 0, outsideCount = 0;   // of them: draws of which nothing was left after clipping, and their indices
    uint64_t hiddenDraws = 0, hiddenCount = 0;     // other draws that passed no sample
};

static bool g_passProfilerEnabled;
static bool g_drawProfilerEnabled;
static PassProfilerFrame g_passProfilerFrames[NUM_FRAMES];
static std::vector<PassProfilerTotal> g_passProfilerTotals;
static ankerl::unordered_dense::map<DrawProfilerKey, DrawProfilerTotal, DrawProfilerKeyHash> g_drawProfilerTotals;
static uint32_t g_passProfilerFrameCount;
static double g_passProfilerFrameMs;

// Render-thread counters over one report: vertex/index buffer unlocks from the game's D3D thread
// (streamed or copied into place between draws) and texture updates between draws.
static uint64_t g_profilerStreamedBuffers;
static uint64_t g_profilerCopiedBuffers;
static uint64_t g_profilerTextureUpdates;
// Resolves: copies by trigger (PASS_PROFILER_COPIES_*) and their pixels, render targets handed over
// to their texture at a clear, copies kept pending over a Present, depth copies dropped at a Present
// (as always: depth resolves are transient). Barrier batches and render target changes.
static uint64_t g_profilerResolveCopies[PASS_PROFILER_KINDS];
static uint64_t g_profilerResolvePixels;
static uint64_t g_profilerHandOvers;
static uint64_t g_profilerCopiesKept;
static uint64_t g_profilerDepthDropped;
static uint64_t g_profilerBarrierBatches;
static uint64_t g_profilerFramebufferChanges;
// Round 5: resolve copies replaced by a hand-over at the draw that needed them, and why the others
// could not be (blending or partial write mask, a depth buffer bound, several textures, images that differ,
// pipeline variant still compiling); constant bytes uploaded and not uploaded.
static uint64_t g_profilerCoverageHandOvers;
static uint64_t g_profilerCoverageMissBlend;
static uint64_t g_profilerCoverageMissDepth;
static uint64_t g_profilerCoverageMissTextures;
static uint64_t g_profilerCoverageMissImage;
static uint64_t g_profilerCoverageMissVariant;
static uint64_t g_profilerConstantBytes;
static uint64_t g_profilerConstantBytesSaved;
// Round 6: barrier batches flushed between two draws of the same pass (each one is a GPU wait for idle),
// and the shader constant bytes the game's thread copied for the render thread (span of the dirty
// registers as before, and what was really copied).
static uint64_t g_profilerMidPassBarrierBatches;
static std::atomic<uint64_t> g_profilerMainConstantSpanBytes;
static std::atomic<uint64_t> g_profilerMainConstantCopiedBytes;
// Round 7: hand-overs without marks and fix-up, clears not made, draws not sent, pipeline and sampler
// lookups answered by their caches (render thread); render and sampler states not sent (game thread).
static uint64_t g_profilerExactHandOvers;
static uint64_t g_profilerExactCoverageMisses[4]; // By ExactCoverageMiss.
static uint64_t g_profilerClearsDeferred;
static uint64_t g_profilerClearsSkipped;
static uint64_t g_profilerClearsCarried;      // Round 9: colour clears made in a later pass (SwitchCarryClears)
static uint64_t g_profilerClearsReplaced;     // Round 9: waiting clears a later clear of the same surface replaced
static uint64_t g_profilerDepthClearsDeferred; // Round 9: SwitchSkipOverwrittenDepthClears
static uint64_t g_profilerDepthClearsSkipped;
static uint64_t g_profilerDeadCopiesSkipped;  // Round 9: SwitchSkipDeadCopies (DropDeadPendingResolves)
static uint64_t g_profilerDeadCopiesRead;
static uint64_t g_profilerDeadCopiesUnknown;
static uint64_t g_profilerDeadCopyWaitUs;
static uint64_t g_profilerSubmitCopiesDropped; // Round 15: SwitchSubmitTimeCopies, copies decided at submit to draw nothing
static uint64_t g_profilerSubmitCopiesKept;    // Round 15: and the ones decided to draw
static uint64_t g_profilerReadOnlyDepthDraws;  // Round 15: SwitchReadOnlyDepthSampling, draws with their depth read-only
static uint64_t g_profilerDepthAliasRestores;  // Round 15: SwitchDepthRestoreAlias, restore draws not made
static uint64_t g_profilerSampledSlotDraws;    // Round 15: SwitchSampledSlotResolves, draws leaving the copy pending
static uint64_t g_profilerDepthAliasDraws;     // Round 15: draws tested against the source instead
static uint64_t g_profilerDepthAliasCopies;    // Round 15: copies made when the two would have differed
static uint64_t g_profilerNoOpDraws;
static uint64_t g_profilerPipelineCacheHits;
// Round 12: pipelines the render thread had to create when a draw needed them (FindOrCreateGraphicsPipeline), and the
// time it spent on them: a draw cannot be recorded before its pipeline exists, so this time stalls the frame.
static uint32_t g_profilerRenderThreadPipelines;
static double g_profilerRenderThreadPipelineMs;
static double g_profilerRenderThreadPipelineLongestMs;
static uint64_t g_profilerSamplerCacheHits;
static std::atomic<uint64_t> g_profilerStatesSkipped;

#include <gpu/scene_passes.h>
#include <gpu/lean_streams.h>
#include <patches/native_scene.h>
#include <gpu/unseen_walk.h>
#include <gpu/walk_judge.h>

// Round 13: [Switch] SwitchGpuSlowFrameMs, the GPU counterpart of the CPU profiler's slow frames: every frame
// whose GPU time (frame start to end timestamp) reaches the threshold also goes into totals of its own, per
// pass and (with the draw profiler) per draw group, so the report can say which passes grow in those frames
// and by how much, next to the same passes over all frames. The three slowest frames of each report are
// listed whole. 0 turns it off.
static double g_gpuSlowFrameMs;
static PassProfilerCounters g_passProfilerFrameStart; // The counters when the frame being recorded began.
static PassProfilerCounters g_gpuAllCounters;
static PassProfilerCounters g_gpuSlowCounters;
static uint64_t g_gpuAllDraws;
static uint64_t g_gpuSlowDraws;
static uint32_t g_gpuSlowFrames;
static double g_gpuSlowFrameMsSum;
static double g_gpuSlowFrameLongestMs;
static uint32_t g_passProfilerFrameNumber;      // Frames collected since the start, for the slowest-frame lines.
static std::vector<PassProfilerTotal> g_gpuSlowPassTotals;
static ankerl::unordered_dense::map<DrawProfilerKey, DrawProfilerTotal, DrawProfilerKeyHash> g_drawProfilerSlowTotals;

static const std::chrono::steady_clock::time_point g_passProfilerStartTime = std::chrono::steady_clock::now();

struct GpuSlowFrame
{
    double ms = 0.0;
    double seconds = 0.0; // Since the start of the game, when the frame's timestamps were read.
    uint32_t frameNumber = 0;
    uint64_t draws = 0;
    PassProfilerCounters counters;
    std::string passes; // Its most expensive passes, formatted when the frame is taken.
};

static std::vector<GpuSlowFrame> g_gpuSlowestFrames; // At most GPU_SLOW_FRAMES_LISTED, slowest first.
static constexpr size_t GPU_SLOW_FRAMES_LISTED = 3;

// Report counters keep counting over the report, so a frame's share is the difference between its end and its
// start; a report that resets them in between (only possible when Present runs on the game's thread) leaves the
// end value as the frame's share.
static PassProfilerCounters PassProfilerReadCounters()
{
    PassProfilerCounters counters;
    for (uint64_t count : g_profilerResolveCopies)
        counters.resolveCopies += count;
    counters.resolvePixels = g_profilerResolvePixels;
    counters.textureUpdates = g_profilerTextureUpdates;
    counters.bufferUnlocks = g_profilerStreamedBuffers + g_profilerCopiedBuffers;
    counters.barrierBatches = g_profilerBarrierBatches;
    counters.midPassBarrierBatches = g_profilerMidPassBarrierBatches;
    counters.constantBytes = g_profilerConstantBytes;
    counters.pipelines = g_profilerRenderThreadPipelines;
    counters.pipelineMs = g_profilerRenderThreadPipelineMs;
    return counters;
}

static PassProfilerCounters PassProfilerCountersSince(const PassProfilerCounters& start)
{
    const PassProfilerCounters end = PassProfilerReadCounters();
    auto since = [](auto value, auto begin) { return value >= begin ? value - begin : value; };

    PassProfilerCounters counters;
    counters.resolveCopies = since(end.resolveCopies, start.resolveCopies);
    counters.resolvePixels = since(end.resolvePixels, start.resolvePixels);
    counters.textureUpdates = since(end.textureUpdates, start.textureUpdates);
    counters.bufferUnlocks = since(end.bufferUnlocks, start.bufferUnlocks);
    counters.barrierBatches = since(end.barrierBatches, start.barrierBatches);
    counters.midPassBarrierBatches = since(end.midPassBarrierBatches, start.midPassBarrierBatches);
    counters.constantBytes = since(end.constantBytes, start.constantBytes);
    counters.pipelines = since(end.pipelines, start.pipelines);
    counters.pipelineMs = since(end.pipelineMs, start.pipelineMs);
    return counters;
}

// Round 8: the statistics the game's thread counts (it is their only writer) without an atomic read-modify-write
// (a load/store-exclusive loop on the Cortex-A57) per render state and draw; the report on the render thread
// reads and resets them, so an increment next to a reset may count in either window.
static void AddGameThreadCount(std::atomic<uint64_t>& counter, uint64_t value)
{
    counter.store(counter.load(std::memory_order_relaxed) + value, std::memory_order_relaxed);
}
// Round 8: draws that copy a surface's pending resolve back into it, skipped (colour, depth), and the
// candidates that were not (by RestoreMiss).
static uint64_t g_profilerRestoresSkipped[2];
static uint64_t g_profilerRestoreMisses[6];
// Where the game's thread spends a frame (Present, game thread only): its own work between two Presents, then
// in Present the wait for the render thread to finish the frame's commands, the present call, the wait for
// the GPU to finish the frame before last, getting the next swap chain image and the frame limiter. At the
// 60 fps cap the frame rate hides CPU savings; the working time shows them.
enum FrameTime
{
    FRAME_TIME_WORK,
    FRAME_TIME_RENDER_THREAD,
    FRAME_TIME_PRESENT,
    FRAME_TIME_GPU,
    FRAME_TIME_ACQUIRE,
    FRAME_TIME_LIMITER,
    FRAME_TIME_COUNT
};
static double g_profilerFrameTimes[FRAME_TIME_COUNT];
static double g_profilerLongestWork;
static uint32_t g_profilerFrameTimeFrames;
// SwitchPresentOnRenderThread: the render thread adds its present, GPU and acquire times, and reports.
static std::mutex g_frameTimesMutex;
static bool g_presentOnRenderThread = false; // See PresentOnRenderThread.
// SwitchPresentWithoutRecordWait (with SwitchPresentOnRenderThread): see Video::Present.
static bool g_presentWithoutRecordWait = false;
static bool g_presentTailWaitFix = true; // SwitchPresentTailWaitFix (WaitForPresentTail)
static std::atomic<uint64_t> g_presentTailLockWaitNanoseconds{ 0 };
// Round 13, SwitchPerResourceLockWait: see WaitForPendingUnlocks.
static bool g_perResourceLockWait = false;
// What the resolve copies about to be recorded are due to (set by the callers).
static uint32_t g_resolveCopyTrigger = PASS_PROFILER_COPIES_BEFORE_DRAW;
// Render commands the render thread has taken off its queue (only it writes this), for the stall
// watchdog's dumps (ReportRendererState).
static std::atomic<uint64_t> g_renderCommandsTaken;
static void ReportRendererState(std::string& out);

static void AppendFormat(std::string& out, const char* format, ...)
{
    char line[512];
    va_list args;
    va_start(args, format);
    const int length = vsnprintf(line, sizeof(line), format, args);
    va_end(args);

    if (length > 0)
        out.append(line, std::min<size_t>(size_t(length), sizeof(line) - 1));
}

// The reports go to stderr.log on the SD card. The render thread only formats them; this thread writes
// each one with a single call. Writing them from the render thread, line-buffered, i.e. one SD card
// write per line, stalled it for up to half a second at every report. (An fwrite to the line-buffered
// stderr is still one write per line, holding stderr's lock throughout: WriteLog is one write.)
static void WriteReportAsync(std::string report)
{
    struct Writer
    {
        std::mutex mutex;
        std::condition_variable condition;
        std::vector<std::string> reports;
        std::thread* thread = nullptr;
    };

    // Never destroyed, and the thread is never detached: pthread_detach fails on Horizon, and
    // std::thread::detach() then throws (std::terminate). A std::thread that is never destroyed
    // needs neither; the thread may still be waiting when the process exits.
    static Writer* writer = []
        {
            auto* newWriter = new Writer();
            newWriter->thread = new std::thread([newWriter]
                {
                    while (true)
                    {
                        std::vector<std::string> reports;
                        {
                            std::unique_lock lock(newWriter->mutex);
                            newWriter->condition.wait(lock, [newWriter] { return !newWriter->reports.empty(); });
                            reports.swap(newWriter->reports);
                        }

                        for (const auto& text : reports)
                        {
#if defined(__SWITCH__)
                            os::switch_cpu_profiler::WriteLog(text);
#else
                            fwrite(text.data(), 1, text.size(), stderr);
#endif
                        }

                        fflush(stderr);
                    }
                });
            return newWriter;
        }();

    {
        std::lock_guard lock(writer->mutex);
        writer->reports.push_back(std::move(report));
    }
    writer->condition.notify_one();
}

// SwitchGpuPixelCounters: the GPU's counters of shaded pixels, passed samples and shaded vertices, beside timestamp `index`.
static constexpr uint32_t PIXEL_COUNTERS = 4;
static void WritePixelCounters(RenderCommandList* commandList, const RenderQueryPool* pool, uint32_t index)
{
    if (pool == nullptr)
        return;

    plume::Deko3DReportCounter(commandList, pool, index * PIXEL_COUNTERS, 10); // DkCounter_FragmentShaderInvocations
    plume::Deko3DReportCounter(commandList, pool, index * PIXEL_COUNTERS + 1, 2); // DkCounter_SamplesPassed
    plume::Deko3DReportCounter(commandList, pool, index * PIXEL_COUNTERS + 2, 6); // DkCounter_VertexShaderInvocations
    plume::Deko3DReportCounter(commandList, pool, index * PIXEL_COUNTERS + 3, 14); // DkCounter_ClipperOutputPrimitives
}

// The pass's place in the frame's list. `list`: the command list that begins it, if not the frame's (SwitchDepthPrepass).
static uint32_t PassProfilerOpen(const PassProfilerPass& pass, RenderCommandList* list = nullptr)
{
    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_passProfilerEnabled || frame.passes.size() >= PASS_PROFILER_MAX_PASSES)
        return UINT32_MAX;

    // Timestamp k opens pass k (and closes pass k - 1).
    const uint32_t index = uint32_t(frame.passes.size());
    if (list == nullptr)
        list = g_commandLists[g_frame].get();
    list->writeTimestamp(frame.queries.get(), index);
    WritePixelCounters(list, frame.pixelQueries.get(), index);
    frame.passes.push_back(pass);
    return index;
}

#if defined(__SWITCH__)
// SwitchGpuPassSteps: a line of its own for a pass of the port's own; nullptr: what comes after the last of them.
static void PassProfilerStep(const char* name)
{
    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_passProfilerEnabled || frame.passes.empty())
        return;

    PassProfilerPass pass = frame.passes.back();
    pass.draws = 0;
    pass.kind = PASS_PROFILER_PASS;
    pass.step = name != nullptr ? name : "(after them)";
    PassProfilerOpen(pass);
}
#endif

static void PassProfilerBeginFrame()
{
    auto& frame = g_passProfilerFrames[g_frame];
    frame.passes.clear();
    frame.draws.clear();
    frame.recorded = false;

    if (!g_passProfilerEnabled)
        return;

    g_commandLists[g_frame]->resetQueryPool(frame.queries.get(), 0, PASS_PROFILER_MAX_PASSES + 1);
    g_passProfilerFrameStart = PassProfilerReadCounters();

    // Queries may only be reset outside render passes, so every pool is reset here.
    if (g_drawProfilerEnabled)
    {
        for (auto& pool : frame.drawQueries)
            g_commandLists[g_frame]->resetQueryPool(pool.get(), 0, DRAW_PROFILER_POOL_SIZE);
    }

    PassProfilerOpen(PassProfilerPass{});
}

static void PassProfilerFramebuffer(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    if (!g_passProfilerEnabled)
        return;

    PassProfilerPass pass{};
    GuestSurface* size = renderTarget != nullptr ? renderTarget : depthStencil;
    if (size != nullptr)
    {
        pass.width = size->width;
        pass.height = size->height;
        pass.samples = uint32_t(size->sampleCount);
    }

    pass.colorFormat = renderTarget != nullptr ? renderTarget->format : RenderFormat::UNKNOWN;
    pass.depthFormat = depthStencil != nullptr ? depthStencil->format : RenderFormat::UNKNOWN;
    PassProfilerOpen(pass);
}

// Before every resolve copy.
static void FrameLogCopy(const GuestSurface* surface, const GuestTexture* texture, uint32_t trigger);

static void PassProfilerCopy(const GuestSurface* surface, const GuestTexture* texture)
{
    FrameLogCopy(surface, texture, g_resolveCopyTrigger);
    g_profilerResolveCopies[g_resolveCopyTrigger]++;
    g_profilerResolvePixels += uint64_t(texture->width) * texture->height;

    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_passProfilerEnabled)
        return;

    if (frame.passes.empty() || frame.passes.back().kind != g_resolveCopyTrigger)
    {
        const bool depth = surface->format == RenderFormat::D32_FLOAT;
        PassProfilerPass pass{};
        pass.width = surface->width;
        pass.height = surface->height;
        pass.samples = uint32_t(surface->sampleCount);
        pass.colorFormat = depth ? RenderFormat::UNKNOWN : surface->format;
        pass.depthFormat = depth ? surface->format : RenderFormat::UNKNOWN;
        pass.kind = g_resolveCopyTrigger;
        PassProfilerOpen(pass);
    }

    if (!frame.passes.empty() && frame.passes.back().kind == g_resolveCopyTrigger)
        frame.passes.back().draws++;
}

// [Switch] SwitchFrameLog: the render thread's work of one frame, once a minute (at most five times), as
// "[frame]" lines in stderr.log: each framebuffer bound, clear, resolve, resolve copy, barrier batch and draw
// (shaders, state, bound textures; skipped draws too), in order. To find what a frame does that it does not
// need to, for the next optimisations. Surfaces and textures are named by their address.
struct FrameLog
{
    bool active = false;
    uint32_t logged = 0;
    uint32_t draws = 0;
    std::chrono::steady_clock::time_point next{};
    std::string text;
};

static FrameLog g_frameLog; // Render thread only.

// The draw being recorded, for what is told about it (LastCopyCannotBeMadeAgain).
struct DrawNow
{
    const char* kind = "";
    uint32_t count = 0;
};
static DrawNow g_drawNow;
static bool g_frameLogEnabled = false;

static const char* PassProfilerFormatName(RenderFormat format);

static uint32_t FrameLogId(const void* object)
{
    return uint32_t(reinterpret_cast<uintptr_t>(object) & 0xFFFFFF);
}

static void FrameLogBegin()
{
    if (!g_frameLogEnabled || g_frameLog.logged >= 5)
        return;

    const auto now = std::chrono::steady_clock::now();
    if (g_frameLog.next.time_since_epoch().count() == 0)
        g_frameLog.next = now + std::chrono::seconds(60);

    if (now < g_frameLog.next)
        return;

    g_frameLog.next = now + std::chrono::seconds(60);
    g_frameLog.active = true;
    g_frameLog.draws = 0;
    g_frameLog.text.clear();
    g_frameLog.text.reserve(1 << 20);
    AppendFormat(g_frameLog.text, "[frame] log %u: the render thread's commands of one frame (P framebuffer, C clear, R resolve, "
        "X resolve copy, B barriers, D draw)\n", g_frameLog.logged + 1);
}

static void FrameLogEnd()
{
    if (!g_frameLog.active)
        return;

    g_frameLog.active = false;
    g_frameLog.logged++;
    AppendFormat(g_frameLog.text, "[frame] end of log %u: %u draws\n", g_frameLog.logged, g_frameLog.draws);
    WriteReportAsync(std::move(g_frameLog.text));
    g_frameLog.text = std::string();
}

static void FrameLogSurface(std::string& out, const char* label, const GuestBaseTexture* surface)
{
    if (surface == nullptr)
        AppendFormat(out, " %s -", label);
    else
        AppendFormat(out, " %s %06X %ux%u %s", label, FrameLogId(surface), surface->width, surface->height, PassProfilerFormatName(surface->format));
}

static void FrameLogPass(const GuestSurface* renderTarget, const GuestSurface* depthStencil)
{
    if (!g_frameLog.active)
        return;

    g_frameLog.text += "[frame] P";
    FrameLogSurface(g_frameLog.text, "rt", renderTarget);
    FrameLogSurface(g_frameLog.text, "ds", depthStencil);
    g_frameLog.text += '\n';
}

static void FrameLogClear(uint32_t flags, const float* color, float z)
{
    if (!g_frameLog.active)
        return;

    AppendFormat(g_frameLog.text, "[frame] C flags %X colour %g %g %g %g z %g", flags, color[0], color[1], color[2], color[3], z);
    FrameLogSurface(g_frameLog.text, "rt", g_renderTarget);
    FrameLogSurface(g_frameLog.text, "ds", g_depthStencil);
    g_frameLog.text += '\n';
}

static void FrameLogResolve(const GuestSurface* surface, const GuestTexture* texture)
{
    if (!g_frameLog.active)
        return;

    g_frameLog.text += "[frame] R";
    FrameLogSurface(g_frameLog.text, "from", surface);
    FrameLogSurface(g_frameLog.text, "to", texture);
    g_frameLog.text += '\n';
}

static void FrameLogCopy(const GuestSurface* surface, const GuestTexture* texture, uint32_t trigger)
{
    if (!g_frameLog.active)
        return;

    static constexpr const char* TRIGGERS[] = { "", "before-draw", "at-clear", "at-present", "other", "(pre-pass)" };
    AppendFormat(g_frameLog.text, "[frame] X %s", trigger < std::size(TRIGGERS) ? TRIGGERS[trigger] : "?");
    FrameLogSurface(g_frameLog.text, "from", surface);
    FrameLogSurface(g_frameLog.text, "to", texture);
    g_frameLog.text += '\n';
}

// SwitchSkipDeadCopies: a pending resolve dropped instead of copied (its texture is rewritten before any read).
static void FrameLogDeadCopy(const GuestSurface* surface, const GuestTexture* texture)
{
    if (!g_frameLog.active)
        return;

    g_frameLog.text += "[frame] X dead, not made:";
    FrameLogSurface(g_frameLog.text, "from", surface);
    FrameLogSurface(g_frameLog.text, "to", texture);
    g_frameLog.text += '\n';
}

static void FrameLogBarriers(size_t count)
{
    if (g_frameLog.active)
        AppendFormat(g_frameLog.text, "[frame] B %zu\n", count);
}

static uint64_t DrawProfilerShaderId(const GuestShader* shader);

// `skipped`: why the draw was not recorded, or nullptr.
static void FrameLogDraw(const char* kind, uint32_t count, const char* skipped)
{
    g_drawNow = { kind, count };
    if (!g_frameLog.active)
        return;

    g_frameLog.draws++;
    const auto& state = g_pipelineState;
    AppendFormat(g_frameLog.text, "[frame] D %s %u vs %016llX ps %016llX mask %X", kind, count,
        (unsigned long long)DrawProfilerShaderId(state.vertexShader), (unsigned long long)DrawProfilerShaderId(state.pixelShader),
        state.colorWriteEnable);
    if (state.alphaBlendEnable)
        AppendFormat(g_frameLog.text, " blend %u/%u/%u", uint32_t(state.srcBlend), uint32_t(state.destBlend), uint32_t(state.blendOp));
    if (state.zEnable)
        AppendFormat(g_frameLog.text, " z %u%s", uint32_t(state.zFunc), state.zWriteEnable ? " write" : "");
    if ((state.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0)
        g_frameLog.text += " alphatest";
    if (state.enableAlphaToCoverage)
        g_frameLog.text += " a2c";

    // The colours of the eye light (diffuse, specular) and of the local lights 0-3: z black, w intensity 0, + neither.
    if (state.pixelShader != nullptr && state.pixelShader->shaderCacheEntry != nullptr &&
        (state.pixelShader->shaderCacheEntry->specConstantsMask & SPEC_CONSTANT_DARK_LIGHTS) != 0)
    {
        g_frameLog.text += " lights ";
        for (const uint32_t c : { 58, 59, 39, 43, 47, 51 })
            g_frameLog.text += IsBlack(c) ? 'z' : c >= 58 && (g_pixelShaderConstants[c * 4 + 3] << 1) == 0 ? 'w' : '+';
    }

    for (uint32_t slot = 0; slot < std::size(g_textures); slot++)
    {
        const GuestTexture* texture = g_textures[slot];
        if (texture == nullptr)
            continue;

        AppendFormat(g_frameLog.text, " t%u %06X %ux%u", slot, FrameLogId(texture), texture->width, texture->height);
        if (texture->sourceSurface != nullptr)
            AppendFormat(g_frameLog.text, "<%06X", FrameLogId(texture->sourceSurface));
    }

    if (skipped != nullptr)
        AppendFormat(g_frameLog.text, " SKIPPED %s", skipped);
    g_frameLog.text += '\n';
}

static void PassProfilerCountDraw()
{
    auto& frame = g_passProfilerFrames[g_frame];
    if (g_passProfilerEnabled && !frame.passes.empty())
        frame.passes.back().draws++;
}

static uint64_t DrawProfilerShaderId(const GuestShader* shader)
{
    if (shader == nullptr)
        return 0;

    if (shader->shaderCacheEntry != nullptr)
        return shader->shaderCacheEntry->hash;

    // A shader the port wrote itself (blur, motion blur, CSD...): no cache hash to show.
    return uint64_t(reinterpret_cast<uintptr_t>(shader)) | (1ull << 63);
}

// After every draw of the render thread (with PassProfilerCountDraw).
static void DrawProfilerAfterDraw(uint32_t count, bool instanced)
{
    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_drawProfilerEnabled || frame.passes.empty() || frame.draws.size() >= DRAW_PROFILER_POOL_SIZE * DRAW_PROFILER_MAX_POOLS)
        return;

    const auto& state = g_pipelineState;
    const bool colorWrites = state.colorWriteEnable != 0 && state.renderTargetFormat != RenderFormat::UNKNOWN;
    const bool depthTest = state.zEnable && state.depthStencilFormat != RenderFormat::UNKNOWN;
    const bool alphaTest = (state.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0;

    DrawProfilerDraw draw{};
    draw.pass = uint32_t(frame.passes.size() - 1);
    draw.count = count;
    draw.vertexShader = DrawProfilerShaderId(state.vertexShader);

    // The same test as CreateGraphicsPipeline's depth-only pipelines without a fragment stage.
    if (state.pixelShader == nullptr || (!colorWrites && depthTest && !state.enableAlphaToCoverage && !alphaTest &&
        state.pixelShader->removableInDepthOnlyPass.load(std::memory_order_relaxed)))
    {
        draw.state |= DRAW_PROFILER_NO_PIXEL_SHADER;
    }
    else
    {
        draw.pixelShader = DrawProfilerShaderId(state.pixelShader);
    }

    if (colorWrites && state.alphaBlendEnable)
        draw.state |= DRAW_PROFILER_BLEND;
    if (depthTest && state.zWriteEnable)
        draw.state |= DRAW_PROFILER_Z_WRITE;
    if (alphaTest)
        draw.state |= DRAW_PROFILER_ALPHA_TEST;
    if (state.enableAlphaToCoverage)
        draw.state |= DRAW_PROFILER_ALPHA_TO_COVERAGE;
    if ((state.specConstants & SPEC_CONSTANT_REVERSE_Z) != 0)
        draw.state |= DRAW_PROFILER_REVERSE_Z;
    if (instanced)
        draw.state |= DRAW_PROFILER_INSTANCED;
    draw.state |= uint32_t(depthTest ? state.zFunc : RenderComparisonFunction::UNKNOWN) << DRAW_PROFILER_Z_FUNC_SHIFT;

    const uint32_t index = uint32_t(frame.draws.size());
    g_commandLists[g_frame]->writeTimestamp(frame.drawQueries[index / DRAW_PROFILER_POOL_SIZE].get(), index % DRAW_PROFILER_POOL_SIZE);
    WritePixelCounters(g_commandLists[g_frame].get(), frame.drawPixelQueries.get(), index);
    frame.draws.push_back(draw);
}

static void PassProfilerEndFrame()
{
    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_passProfilerEnabled || frame.passes.empty())
        return;

    // Closing timestamp of the last pass. The unused slots get one too: plume reads the whole pool,
    // and an unwritten query would read as an old value. They are written back to back
    // after the frame's work, so they cost next to nothing.
    for (uint32_t i = uint32_t(frame.passes.size()); i <= PASS_PROFILER_MAX_PASSES; i++)
        g_commandLists[g_frame]->writeTimestamp(frame.queries.get(), i);
    WritePixelCounters(g_commandLists[g_frame].get(), frame.pixelQueries.get(), uint32_t(frame.passes.size()));

    // The same for the tail of the last draw pool in use; later pools are not read.
    if (g_drawProfilerEnabled && !frame.draws.empty())
    {
        const uint32_t used = uint32_t(frame.draws.size());
        auto* pool = frame.drawQueries[(used - 1) / DRAW_PROFILER_POOL_SIZE].get();
        for (uint32_t i = used % DRAW_PROFILER_POOL_SIZE; i != 0 && i < DRAW_PROFILER_POOL_SIZE; i++)
            g_commandLists[g_frame]->writeTimestamp(pool, i);
    }

    frame.counters = PassProfilerCountersSince(g_passProfilerFrameStart);
    frame.recorded = true;
}

static const char* PassProfilerFormatName(RenderFormat format)
{
    switch (format)
    {
    case RenderFormat::UNKNOWN: return "-";
    case RenderFormat::R16G16B16A16_FLOAT: return "RGBA16F";
    case RenderFormat::R11G11B10_FLOAT: return "RG11B10";
    case RenderFormat::R8G8B8A8_UNORM: return "RGBA8";
    case RenderFormat::B8G8R8A8_UNORM: return "BGRA8";
    case RenderFormat::R16G16_FLOAT: return "RG16F";
    case RenderFormat::R32_FLOAT: return "R32F";
    case RenderFormat::R8_UNORM: return "R8";
    case RenderFormat::D32_FLOAT: return "D32F";
    default: return "fmt";
    }
}

static std::string DrawProfilerShaderName(uint64_t id)
{
    // Hand-written shader: its address, with the top bit set (DrawProfilerShaderId).
    if ((id >> 48) == 0x8000)
        return fmt::format("port:{:04X}", uint32_t(id & 0xFFFF));

    return fmt::format("{:016X}", id);
}

// The draw groups of the most expensive passes, after the pass table (which is sorted by then).
static void DrawProfilerPrint(double frames, std::string& report)
{
    static constexpr const char* Z_FUNC_NAMES[] = { "noZ", "never", "<", "==", "<=", ">", "!=", ">=", "always" };
    static constexpr size_t MAX_PASSES = 16;
    static constexpr size_t MAX_GROUPS = 48;

    std::vector<std::pair<const DrawProfilerKey*, const DrawProfilerTotal*>> groups;
    groups.reserve(g_drawProfilerTotals.size());
    for (const auto& [key, total] : g_drawProfilerTotals)
        groups.emplace_back(&key, &total);

    std::sort(groups.begin(), groups.end(), [](const auto& a, const auto& b) { return a.second->gpuMs > b.second->gpuMs; });

    size_t passesShown = 0;
    for (const auto& passTotal : g_passProfilerTotals)
    {
        const auto& p = passTotal.pass;
        const double passMs = passTotal.gpuMs / frames;
        if (passesShown == MAX_PASSES || passMs < 0.1)
            break;
        if (p.width == 0)
            continue;

        passesShown++;
        AppendFormat(report, "[gpu draws] %ux%u %s x%u depth %s #%u: %.2f ms, %.0f draws per frame; groups by shaders and state:\n",
            p.width, p.height, PassProfilerFormatName(p.colorFormat), p.samples, PassProfilerFormatName(p.depthFormat),
            passTotal.ordinal, passMs, double(passTotal.draws) / frames);

        size_t shownGroups = 0;
        size_t otherGroups = 0;
        double otherMs = 0.0;
        for (const auto& [key, total] : groups)
        {
            if (key->width != p.width || key->height != p.height || key->colorFormat != p.colorFormat ||
                key->depthFormat != p.depthFormat || key->samples != p.samples || key->ordinal != passTotal.ordinal)
            {
                continue;
            }

            const double ms = total->gpuMs / frames;
            if (shownGroups == MAX_GROUPS)
            {
                otherGroups++;
                otherMs += ms;
                continue;
            }

            shownGroups++;

            const uint32_t zFunc = std::min<uint32_t>(key->state >> DRAW_PROFILER_Z_FUNC_SHIFT, std::size(Z_FUNC_NAMES) - 1);
            const std::string pixelShader = (key->state & DRAW_PROFILER_NO_PIXEL_SHADER) != 0 ?
                std::string("none") : DrawProfilerShaderName(key->pixelShader);

            AppendFormat(report, "  %6.3f ms %6.1f draws %8.0f verts  ps %-25s vs %-25s z%s%s%s%s%s%s%s\n",
                ms, double(total->draws) / frames, double(total->count) / frames,
                pixelShader.c_str(), DrawProfilerShaderName(key->vertexShader).c_str(),
                Z_FUNC_NAMES[zFunc],
                (key->state & DRAW_PROFILER_Z_WRITE) != 0 ? " zwrite" : "",
                (key->state & DRAW_PROFILER_BLEND) != 0 ? " blend" : "",
                (key->state & DRAW_PROFILER_ALPHA_TEST) != 0 ? " alphatest" : "",
                (key->state & DRAW_PROFILER_ALPHA_TO_COVERAGE) != 0 ? " a2c" : "",
                (key->state & DRAW_PROFILER_REVERSE_Z) != 0 ? " reverseZ" : "",
                (key->state & DRAW_PROFILER_INSTANCED) != 0 ? " instanced" : "");
            if (total->shaded != 0 || total->passed != 0 || total->vertices != 0)
            {
                AppendFormat(report, "             %.3f M pixels shaded, %.3f M samples passed, %.1f K vertices shaded\n",
                    double(total->shaded) / 1e6 / frames, double(total->passed) / 1e6 / frames, double(total->vertices) / 1e3 / frames);
            }
            if (total->outsideDraws + total->hiddenDraws != 0)
            {
                AppendFormat(report, "             no sample passed: %.1f draws outside the view, %.0f indices; %.1f other draws, %.0f indices\n",
                    double(total->outsideDraws) / frames, double(total->outsideCount) / frames, double(total->hiddenDraws) / frames,
                    double(total->hiddenCount) / frames);
            }
        }

        if (otherGroups != 0)
            AppendFormat(report, "  %6.3f ms in %zu more groups\n", otherMs, otherGroups);
    }
}

// The entry of `totals` for a pass description and its order among passes with that description.
static PassProfilerTotal* FindPassTotal(std::vector<PassProfilerTotal>& totals, const PassProfilerPass& pass, uint32_t ordinal,
    bool add)
{
    for (auto& candidate : totals)
    {
        const auto& p = candidate.pass;
        if (candidate.ordinal == ordinal && p.width == pass.width && p.height == pass.height &&
            p.colorFormat == pass.colorFormat && p.depthFormat == pass.depthFormat && p.samples == pass.samples &&
            p.kind == pass.kind && p.step == pass.step)
        {
            return &candidate;
        }
    }

    if (!add)
        return nullptr;

    totals.push_back(PassProfilerTotal{ pass, ordinal, 0.0, 0 });
    return &totals.back();
}

// A pass as the pass table names it, without its time and draws.
static std::string PassProfilerDescribe(const PassProfilerPass& p, uint32_t ordinal)
{
    if (p.kind != PASS_PROFILER_PASS)
    {
        static constexpr const char* TRIGGERS[] = { "", "before-draw", "at-clear", "at-present", "other", "(pre-pass)" };
        return fmt::format("{}x{} {} x{} copies {} #{}", p.width, p.height,
            PassProfilerFormatName(p.colorFormat != RenderFormat::UNKNOWN ? p.colorFormat : p.depthFormat), p.samples,
            TRIGGERS[p.kind < PASS_PROFILER_KINDS ? p.kind : 0], ordinal);
    }

    if (p.width == 0)
        return "frame start (no target)";
    if (p.step != nullptr)
        return fmt::format("{}x{} {} #{}", p.width, p.height, p.step, ordinal);

    return fmt::format("{}x{} {} x{} depth {} #{}", p.width, p.height, PassProfilerFormatName(p.colorFormat), p.samples,
        PassProfilerFormatName(p.depthFormat), ordinal);
}

// SwitchGpuSlowFrameMs: a frame at or over the threshold goes into the slow-frame totals, and into the list of the
// report's slowest frames if it is one of them.
static void PassProfilerTakeSlowFrame(const PassProfilerFrame& frame, const std::vector<uint32_t>& ordinals,
    const std::vector<double>& passMs, uint64_t draws, double gpuFrameMs)
{
    g_gpuSlowFrames++;
    g_gpuSlowFrameMsSum += gpuFrameMs;
    g_gpuSlowFrameLongestMs = std::max(g_gpuSlowFrameLongestMs, gpuFrameMs);
    g_gpuSlowCounters.Add(frame.counters);
    g_gpuSlowDraws += draws;

    for (size_t i = 0; i < frame.passes.size(); i++)
    {
        PassProfilerTotal* total = FindPassTotal(g_gpuSlowPassTotals, frame.passes[i], ordinals[i], true);
        total->gpuMs += passMs[i];
        total->draws += frame.passes[i].draws;
    }

    if (g_gpuSlowestFrames.size() == GPU_SLOW_FRAMES_LISTED && gpuFrameMs <= g_gpuSlowestFrames.back().ms)
        return;

    GpuSlowFrame slow;
    slow.ms = gpuFrameMs;
    slow.seconds = std::chrono::duration<double>(std::chrono::steady_clock::now() - g_passProfilerStartTime).count();
    slow.frameNumber = g_passProfilerFrameNumber;
    slow.draws = draws;
    slow.counters = frame.counters;

    // Its six most expensive passes of 0.3 ms or more.
    std::vector<size_t> order(frame.passes.size());
    std::iota(order.begin(), order.end(), size_t(0));
    std::sort(order.begin(), order.end(), [&](size_t a, size_t b) { return passMs[a] > passMs[b]; });
    for (size_t i = 0; i < order.size() && i < 6 && passMs[order[i]] >= 0.3; i++)
    {
        const size_t pass = order[i];
        AppendFormat(slow.passes, "%s%.2f %s (%u draws)", i == 0 ? "" : ", ", passMs[pass],
            PassProfilerDescribe(frame.passes[pass], ordinals[pass]).c_str(), frame.passes[pass].draws);
    }

    auto position = std::find_if(g_gpuSlowestFrames.begin(), g_gpuSlowestFrames.end(),
        [&](const GpuSlowFrame& other) { return gpuFrameMs > other.ms; });
    g_gpuSlowestFrames.insert(position, std::move(slow));
    if (g_gpuSlowestFrames.size() > GPU_SLOW_FRAMES_LISTED)
        g_gpuSlowestFrames.pop_back();
}

static std::string DrawProfilerStateText(uint32_t state)
{
    static constexpr const char* Z_FUNC_NAMES[] = { "noZ", "never", "<", "==", "<=", ">", "!=", ">=", "always" };
    const uint32_t zFunc = std::min<uint32_t>(state >> DRAW_PROFILER_Z_FUNC_SHIFT, std::size(Z_FUNC_NAMES) - 1);
    return fmt::format("z{}{}{}{}{}{}{}", Z_FUNC_NAMES[zFunc],
        (state & DRAW_PROFILER_Z_WRITE) != 0 ? " zwrite" : "",
        (state & DRAW_PROFILER_BLEND) != 0 ? " blend" : "",
        (state & DRAW_PROFILER_ALPHA_TEST) != 0 ? " alphatest" : "",
        (state & DRAW_PROFILER_ALPHA_TO_COVERAGE) != 0 ? " a2c" : "",
        (state & DRAW_PROFILER_REVERSE_Z) != 0 ? " reverseZ" : "",
        (state & DRAW_PROFILER_INSTANCED) != 0 ? " instanced" : "");
}

// The slow-frame part of the report: what the slow frames did more than the average frame, pass by pass (and draw
// group by draw group), and the slowest frames whole.
static void GpuSlowFramesPrint(double frames, std::string& report)
{
    if (g_gpuSlowFrames == 0)
    {
        AppendFormat(report, "[gpu slow frames] none of %.0f frames with a GPU frame of %.0f ms or more\n", frames, g_gpuSlowFrameMs);
        return;
    }

    const double slowFrames = double(g_gpuSlowFrames);
    AppendFormat(report, "[gpu slow frames] %u of %.0f frames with a GPU frame of %.0f ms or more (longest %.1f ms, average %.1f ms; "
        "all frames %.2f ms)\n", g_gpuSlowFrames, frames, g_gpuSlowFrameMs, g_gpuSlowFrameLongestMs,
        g_gpuSlowFrameMsSum / slowFrames, g_passProfilerFrameMs / frames);

    const auto& s = g_gpuSlowCounters;
    const auto& a = g_gpuAllCounters;
    AppendFormat(report, "  per frame, slow vs all: %.0f vs %.0f draws, %.1f vs %.1f resolve copies (%.2f vs %.2f Mpixels), "
        "%.1f vs %.1f texture updates, %.0f vs %.0f buffer unlocks, %.1f vs %.1f barrier batches (%.1f vs %.1f inside a pass), "
        "%.0f vs %.0f KB of shader constants, %.2f vs %.2f pipelines created (%.2f vs %.2f ms)\n",
        double(g_gpuSlowDraws) / slowFrames, double(g_gpuAllDraws) / frames,
        double(s.resolveCopies) / slowFrames, double(a.resolveCopies) / frames,
        double(s.resolvePixels) / 1e6 / slowFrames, double(a.resolvePixels) / 1e6 / frames,
        double(s.textureUpdates) / slowFrames, double(a.textureUpdates) / frames,
        double(s.bufferUnlocks) / slowFrames, double(a.bufferUnlocks) / frames,
        double(s.barrierBatches) / slowFrames, double(a.barrierBatches) / frames,
        double(s.midPassBarrierBatches) / slowFrames, double(a.midPassBarrierBatches) / frames,
        double(s.constantBytes) / 1024.0 / slowFrames, double(a.constantBytes) / 1024.0 / frames,
        double(s.pipelines) / slowFrames, double(a.pipelines) / frames, s.pipelineMs / slowFrames, a.pipelineMs / frames);

    struct Row
    {
        std::string name;
        double slowMs, allMs, slowDraws, allDraws;
    };

    std::vector<Row> rows;
    for (const auto& slowTotal : g_gpuSlowPassTotals)
    {
        const PassProfilerTotal* all = FindPassTotal(g_passProfilerTotals, slowTotal.pass, slowTotal.ordinal, false);
        rows.push_back(Row{ PassProfilerDescribe(slowTotal.pass, slowTotal.ordinal), slowTotal.gpuMs / slowFrames,
            all != nullptr ? all->gpuMs / frames : 0.0, double(slowTotal.draws) / slowFrames,
            all != nullptr ? double(all->draws) / frames : 0.0 });
    }

    std::sort(rows.begin(), rows.end(), [](const Row& x, const Row& y) { return x.slowMs - x.allMs > y.slowMs - y.allMs; });

    AppendFormat(report, "  passes by the time they add in slow frames (ms per slow frame vs per frame over all frames):\n");
    for (size_t i = 0; i < rows.size() && i < 16; i++)
    {
        const Row& row = rows[i];
        if (i >= 4 && row.slowMs - row.allMs < 0.1)
            break;

        AppendFormat(report, "  %+7.2f ms %6.2f vs %6.2f  %-40s draws %5.0f vs %5.0f\n", row.slowMs - row.allMs, row.slowMs,
            row.allMs, row.name.c_str(), row.slowDraws, row.allDraws);
    }

    AppendFormat(report, "  slowest frames:\n");
    for (const auto& frame : g_gpuSlowestFrames)
    {
        AppendFormat(report, "    %.1f ms (frame %u, %.1f s): %llu draws, %llu resolve copies, %llu texture updates, %llu buffer "
            "unlocks, %llu pipelines created (%.1f ms); %s\n", frame.ms, frame.frameNumber, frame.seconds, (unsigned long long)frame.draws,
            (unsigned long long)frame.counters.resolveCopies, (unsigned long long)frame.counters.textureUpdates,
            (unsigned long long)frame.counters.bufferUnlocks, (unsigned long long)frame.counters.pipelines,
            frame.counters.pipelineMs, frame.passes.c_str());
    }

    if (!g_drawProfilerEnabled || g_drawProfilerSlowTotals.empty())
        return;

    struct DrawRow
    {
        const DrawProfilerKey* key;
        double slowMs, allMs, slowDraws, allDraws;
    };

    std::vector<DrawRow> drawRows;
    drawRows.reserve(g_drawProfilerSlowTotals.size());
    for (const auto& [key, slowTotal] : g_drawProfilerSlowTotals)
    {
        auto all = g_drawProfilerTotals.find(key);
        const bool found = all != g_drawProfilerTotals.end();
        drawRows.push_back(DrawRow{ &key, slowTotal.gpuMs / slowFrames, found ? all->second.gpuMs / frames : 0.0,
            double(slowTotal.draws) / slowFrames, found ? double(all->second.draws) / frames : 0.0 });
    }

    std::sort(drawRows.begin(), drawRows.end(),
        [](const DrawRow& x, const DrawRow& y) { return x.slowMs - x.allMs > y.slowMs - y.allMs; });

    AppendFormat(report, "[gpu slow draws] draw groups by the time they add in slow frames (ms and draws per slow frame vs per frame "
        "over all frames):\n");
    for (size_t i = 0; i < drawRows.size() && i < 24; i++)
    {
        const DrawRow& row = drawRows[i];
        if (i >= 4 && row.slowMs - row.allMs < 0.05)
            break;

        const DrawProfilerKey& key = *row.key;
        PassProfilerPass pass{};
        pass.width = key.width;
        pass.height = key.height;
        pass.colorFormat = key.colorFormat;
        pass.depthFormat = key.depthFormat;
        pass.samples = key.samples;
        const std::string pixelShader = (key.state & DRAW_PROFILER_NO_PIXEL_SHADER) != 0 ?
            std::string("none") : DrawProfilerShaderName(key.pixelShader);

        AppendFormat(report, "  %+7.3f ms %6.3f vs %6.3f  %5.1f vs %5.1f draws  %s  ps %s vs %s %s\n", row.slowMs - row.allMs,
            row.slowMs, row.allMs, row.slowDraws, row.allDraws, PassProfilerDescribe(pass, key.ordinal).c_str(),
            pixelShader.c_str(), DrawProfilerShaderName(key.vertexShader).c_str(),
            DrawProfilerStateText(key.state).c_str());
    }
}

static void LeanReport(std::string& report, double frames);
static void LeanForgetBuffer(const GuestBuffer* buffer);

// The passes at the frame's end that the port draws itself or leaves out, as the frame being recorded has them (the render
// thread's): the config's keys, and in a measurement what the phase of SwitchDeko3DGpuPhases says instead (below).
struct PostSwitches
{
    EPostAntiAliasing antiAliasing = EPostAntiAliasing::Off; // SwitchPostAntiAliasing: DrawSceneCopy, or SmoothScene for CMAA2.
    EUpscaler upscaler = EUpscaler::Bilinear; // SwitchUpscaler: DrawSceneCopy, where the scene is smaller than the screen.
    bool makoGather = false;
    bool registers = false;
    bool motionBlur = false;
    bool lean = false;
    bool lightShafts = false;
    bool dofMix = false;
    bool shortFocus = false;
    bool mixFocus = false;
    bool motionBlurUnseen = false;
    bool downsample24 = false;
    bool downsample48 = false;
    bool downsample96 = false;
    bool mergeGlow = false;
    bool deadCopies = false;
    bool lastCopy = false;
    bool memoryTrail = true; // Not the GPU's: whether the memory predictor's helper asks for memory (only a phase).
    bool motionBlurInBox = false; // Only a phase: LimitMotionBlurToBox.
    bool toneMapHeld = false;
    bool toneMapTiles64 = false; // With toneMapHeld.
    bool toneMapTiles128 = false;
    bool downsampleTwice = false; // A test: the frame's first downsampling is drawn a second time.
    bool fsr3 = false;
    bool leanShadows = false; // (Not passes at the end: lean_streams.inl.)
    bool leanPrepass = false;
    bool leanScene = false;
    bool fxaaOrdered = false; // The same picture in other ways (deko3d_smooth.h, deko3d_cmaa2.h).
    bool smaaCopyWithEdges = false;
    bool smaaShortEdges = false;
    bool smaaBothEnds = false;
    bool cmaa2FewRegisters = false;
    bool cmaa2Gathered = false;
    bool sceneOnly = false; // LSFG's (scene_only.inl).
    bool steps = false; // PassProfilerStep.
    bool commandRing = false; // (The game's thread's: g_commandRing and the two beside it.)
    bool commandsInPlace = false;
    bool patchedTextureTable = false;
};
static PostSwitches g_post;

// post_held_draws.inl. SwitchPostLastCopy: the game's picture is made in the swap chain's image, and its copy there left out;
// SwitchPostToneMapTiles: the tone map waits for the glow. What other commands have to ask first.
static bool LastCopyHasSwapImage(const GuestSurface* surface);
static void LastCopyBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil);
static void LastCopyAtDraw(GuestSurface* renderTarget, GuestSurface* depthStencil);
static void LastCopyBeginFrame();
static void LastCopyForgetSwapImages();
static void ToneMapBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil);
static void HeldDrawsBeforeClear(uint32_t flags);
static void HeldDrawsBeforeResolve(const GuestSurface* surface);
static void HeldDrawsBeforeUpdate(const GuestTexture* texture);
static void HeldDrawsBeforeDestruct(const GuestResource* resource);
static void HeldDrawsBeforeOverlay();
static void HeldDrawsReport(std::string& report, double frames);

// The phases' names for the two options that are no switches. ("fsr" below is FSR 3.1.)
static constexpr std::pair<std::string_view, EPostAntiAliasing> ANTI_ALIASING_NAMES[] = { { "noaa", EPostAntiAliasing::Off },
    { "fxaa", EPostAntiAliasing::FXAA }, { "smaa", EPostAntiAliasing::SMAA }, { "cmaa2", EPostAntiAliasing::CMAA2 } };
static constexpr std::pair<std::string_view, EUpscaler> UPSCALER_NAMES[] = { { "nearest", EUpscaler::Nearest },
    { "bilinear", EUpscaler::Bilinear }, { "nomako", EUpscaler::Bilinear }, { "fsr1", EUpscaler::FSR1 }, { "mako", EUpscaler::MAKO } };

template<typename T, size_t N>
static bool TakePhaseChoice(const std::pair<std::string_view, T>(&names)[N], std::string_view name, T* choice)
{
    for (const auto& [known, value] : names)
    {
        if (known == name)
        {
            if (choice != nullptr)
                *choice = value;
            return true;
        }
    }
    return false;
}

static constexpr std::pair<std::string_view, bool PostSwitches::*> POST_SWITCH_NAMES[] = {
    { "gather", &PostSwitches::makoGather }, { "regs", &PostSwitches::registers },
    { "blur", &PostSwitches::motionBlur }, { "lean", &PostSwitches::lean }, { "shafts", &PostSwitches::lightShafts },
    { "dofmix", &PostSwitches::dofMix }, { "fsr", &PostSwitches::fsr3 },
    { "down24", &PostSwitches::downsample24 }, { "down48", &PostSwitches::downsample48 }, { "down96", &PostSwitches::downsample96 },
    { "glow", &PostSwitches::mergeGlow }, { "postdead", &PostSwitches::deadCopies },
    { "lastcopy", &PostSwitches::lastCopy }, { "downtwice", &PostSwitches::downsampleTwice },
    { "movebox", &PostSwitches::motionBlurInBox }, { "trail", &PostSwitches::memoryTrail },
    { "tonehold", &PostSwitches::toneMapHeld }, { "tone64", &PostSwitches::toneMapTiles64 }, { "tone128", &PostSwitches::toneMapTiles128 },
    { "leanshadow", &PostSwitches::leanShadows }, { "leanprepass", &PostSwitches::leanPrepass }, { "leanscene", &PostSwitches::leanScene },
    { "short", &PostSwitches::shortFocus }, { "focus", &PostSwitches::mixFocus }, { "unseen", &PostSwitches::motionBlurUnseen },
    { "fxaaorder", &PostSwitches::fxaaOrdered }, { "smaaone", &PostSwitches::smaaCopyWithEdges }, { "smaaedges", &PostSwitches::smaaShortEdges },
    { "smaaboth", &PostSwitches::smaaBothEnds }, { "cmaafew", &PostSwitches::cmaa2FewRegisters },
    { "cmaagather", &PostSwitches::cmaa2Gathered }, { "steps", &PostSwitches::steps }, { "lsfgui", &PostSwitches::sceneOnly },
    { "ring", &PostSwitches::commandRing }, { "inplace", &PostSwitches::commandsInPlace }, { "patched", &PostSwitches::patchedTextureTable },
};

#if defined(__SWITCH__)
// How the game's thread sends its commands (SwitchCommandRing, SwitchCommandsInPlace, SwitchPatchedTextureTable). Any of them may change between two commands.
static std::atomic<bool> g_commandRing{ false }, g_commandsInPlace{ false }, g_patchedTextureTable{ false };
#endif

// SwitchSceneScale as it is in effect (deko3d_scene_scale.h): read by both threads, changed by the game's, which makes its
// targets anew then.
static std::atomic<float> g_sceneScale{ 1.0f };
// The one that a measurement's phase asks for, taken by the game's thread at its next Present. Below 0: none.
static std::atomic<float> g_sceneScaleAsked{ -1.0f };
// The phase's switches that are this file's.
static std::vector<std::string> g_gpuPhasePostSwitches;
static uint32_t g_gpuPhaseSettle = 0;

static void ReadPostSwitches()
{
    g_post.antiAliasing = Config::SwitchPostAntiAliasing;
    g_post.upscaler = Config::SwitchUpscaler;
    g_post.makoGather = Config::SwitchMakoGather;
    g_post.registers = Config::SwitchPostRegisters;
    g_post.motionBlur = Config::SwitchPostMotionBlur;
    g_post.lean = Config::SwitchPostShaders;
    g_post.lightShafts = Config::SwitchPostLightShafts;
    g_post.dofMix = Config::SwitchPostDepthOfField;
    g_post.shortFocus = Config::SwitchPostShortFocus;
    g_post.mixFocus = Config::SwitchPostMixFocus;
    g_post.motionBlurUnseen = Config::SwitchPostMotionBlurUnseen;
    g_post.downsample24 = Config::SwitchPostDownsample > 0 && Config::SwitchPostDownsample < 48;
    g_post.downsample48 = Config::SwitchPostDownsample >= 48 && Config::SwitchPostDownsample < 96;
    g_post.downsample96 = Config::SwitchPostDownsample >= 96;
    g_post.mergeGlow = Config::SwitchPostMergeGlow;
    g_post.deadCopies = Config::SwitchPostDeadCopies;
    g_post.lastCopy = Config::SwitchPostLastCopy;
    g_post.toneMapHeld = false; // (With no tiles only a phase.)
    g_post.toneMapTiles64 = Config::SwitchPostToneMapTiles > 0 && Config::SwitchPostToneMapTiles < 128;
    g_post.toneMapTiles128 = Config::SwitchPostToneMapTiles >= 128;
    g_post.downsampleTwice = false; // (Only a phase.)
    g_post.motionBlurInBox = false; // (The same.)
    g_post.memoryTrail = true;      // (The same.)
    g_post.fsr3 = Config::SwitchFsr3;
    g_post.leanShadows = Config::SwitchLeanShadowStreams;
    g_post.leanPrepass = Config::SwitchLeanPrepassStreams;
    g_post.leanScene = Config::SwitchLeanSceneStreams;
    g_post.fxaaOrdered = Config::SwitchFxaaOrdered;
    g_post.smaaCopyWithEdges = Config::SwitchSmaaCopyWithEdges;
    g_post.smaaShortEdges = Config::SwitchSmaaShortEdges;
    g_post.smaaBothEnds = Config::SwitchSmaaEnds >= 2;
    g_post.cmaa2FewRegisters = Config::SwitchCmaa2FewRegisters;
    g_post.cmaa2Gathered = Config::SwitchCmaa2GatheredEdges;
    g_post.steps = Config::SwitchGpuPassSteps;
    g_post.sceneOnly = Config::SwitchLsfgSceneOnly;
#if defined(__SWITCH__)
    g_post.commandRing = Config::SwitchCommandRing;
    g_post.commandsInPlace = Config::SwitchCommandsInPlace;
    g_post.patchedTextureTable = Config::SwitchPatchedTextureTable;
#endif

    for (const std::string& name : g_gpuPhasePostSwitches)
    {
        if (TakePhaseChoice(ANTI_ALIASING_NAMES, name, &g_post.antiAliasing) || TakePhaseChoice(UPSCALER_NAMES, name, &g_post.upscaler))
            continue;

        const bool off = name.starts_with("no");
        for (const auto& [known, member] : POST_SWITCH_NAMES)
        {
            if (std::string_view(name).substr(off ? 2 : 0) == known)
                g_post.*member = !off;
        }
    }
    g_post.toneMapHeld |= g_post.toneMapTiles64 || g_post.toneMapTiles128;
#if defined(__SWITCH__)
    g_commandRing.store(g_post.commandRing, std::memory_order_relaxed);
    g_commandsInPlace.store(g_post.commandsInPlace, std::memory_order_relaxed);
    g_patchedTextureTable.store(g_post.patchedTextureTable, std::memory_order_relaxed);
    os::switch_memory_trail::SetAsking(g_post.memoryTrail);
#endif
}

// A phase's switches without the ones for this file, which are taken: "scene0.75" draws the scene at that part of the screen
// (every other phase at the config's), a name of POST_SWITCH_NAMES turns that pass on, with "no" before it off, and one of
// ANTI_ALIASING_NAMES or UPSCALER_NAMES chooses that.
static std::string TakePostPhaseSwitches(const std::string& phase)
{
    std::string rest;
    float scale = Config::SwitchSceneScale;
    g_gpuPhasePostSwitches.clear();

    std::istringstream switches(phase);
    for (std::string name; std::getline(switches, name, '+');)
    {
        float value = 0.0f;
        const std::string_view plain = std::string_view(name).substr(name.starts_with("no") ? 2 : 0);
        if (sscanf(name.c_str(), "scene%f", &value) == 1)
            scale = value;
        else if (TakePhaseChoice<EPostAntiAliasing>(ANTI_ALIASING_NAMES, name, nullptr) || TakePhaseChoice<EUpscaler>(UPSCALER_NAMES, name, nullptr) ||
            std::any_of(std::begin(POST_SWITCH_NAMES), std::end(POST_SWITCH_NAMES), [&](const auto& known) { return known.first == plain; }))
            g_gpuPhasePostSwitches.push_back(name);
        else
            rest += (rest.empty() ? "" : "+") + name;
    }

    scale = deko3d_port::scene_scale::Effective(scale);
    if (scale != g_sceneScale.load(std::memory_order_relaxed))
    {
        g_sceneScaleAsked.store(scale, std::memory_order_relaxed);
        g_gpuPhaseSettle += 60; // The game makes its targets anew, and its exposure and blurs start from nothing.
    }
    return rest.empty() ? "base" : rest;
}

// SwitchDeko3DGpuPhases: the phase the frames being recorded have, and the frames still to come back that were recorded
// with the one before, which no report counts.
static std::vector<std::string> g_gpuPhases;
static size_t g_gpuPhase = 0;
static bool g_gpuPhaseChange = false;
// The longest frame of the phase and the frames of 150 ms and more: a picture taken from outside stalls the game for one, so the report
// says which phase each picture shows.
static std::chrono::steady_clock::time_point g_gpuPhaseLastFrame;
static double g_gpuPhaseLongestMs = 0.0;
static uint32_t g_gpuPhaseStalls = 0;

// The CPU time of the game's thread (the one that presents) and of the render thread in a phase: from its first counted frame to its report.
static std::atomic<uint32_t> g_phaseThreads[2]; // kernel handles
static std::atomic<uint32_t> g_phasePresents{ 0 };
static double g_phaseCpuBegan[2]{};
static uint32_t g_phasePresentsBegan = 0;
static std::chrono::steady_clock::time_point g_phaseCpuBeganAt;

static double PhaseThreadCpuMs(size_t which)
{
#if defined(__SWITCH__)
    return os::switch_cpu_profiler::ThreadCpuMs(g_phaseThreads[which].load(std::memory_order_relaxed));
#else
    return 0.0;
#endif
}

static void PhaseCpuBegins()
{
    for (size_t i = 0; i < std::size(g_phaseCpuBegan); i++)
        g_phaseCpuBegan[i] = PhaseThreadCpuMs(i);
    g_phasePresentsBegan = g_phasePresents.load(std::memory_order_relaxed);
    g_phaseCpuBeganAt = std::chrono::steady_clock::now();
}

static void PhaseCpuReport(std::string& report)
{
    const uint32_t frames = g_phasePresents.load(std::memory_order_relaxed) - g_phasePresentsBegan;
    if (frames == 0 || g_phaseCpuBegan[0] == 0.0)
        return;
    const double ms = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - g_phaseCpuBeganAt).count();
    AppendFormat(report, "[cpu phase] %zu %s: the game's thread %.2f ms, the render thread %.2f ms of CPU a frame; a frame every %.2f ms (%u frames)\n",
        g_gpuPhase, g_gpuPhases[g_gpuPhase].c_str(), (PhaseThreadCpuMs(0) - g_phaseCpuBegan[0]) / frames,
        (PhaseThreadCpuMs(1) - g_phaseCpuBegan[1]) / frames, ms / frames, frames);
}

// Before a command list begins, on the thread that records it.
static void GpuPhaseBeforeList()
{
    if (!g_gpuPhaseChange)
        return;

    g_gpuPhaseChange = false;
    if (!deko3d_port::SetGpuPhase(SceneSetPhase(TakePostPhaseSwitches(g_gpuPhases[g_gpuPhase]))))
        fprintf(stderr, "[gpu phase] \"%s\" names a switch that does not exist\n", g_gpuPhases[g_gpuPhase].c_str());
}

// SwitchGpuPixelCounters: how far a counter went from one mark to a later one (WritePixelCounters). An entry is 16 bytes, its value first.
static uint64_t PixelCounterSince(const RenderQueryPool* pool, uint32_t from, uint32_t to, uint32_t which)
{
    const volatile uint64_t* words = pool != nullptr ? plume::Deko3DQueryPoolWords(pool) : nullptr;
    if (words == nullptr)
        return 0;

    const uint64_t a = words[(size_t(from) * PIXEL_COUNTERS + which) * 2];
    const uint64_t b = words[(size_t(to) * PIXEL_COUNTERS + which) * 2];
    return b >= a ? b - a : 0;
}

// SwitchDynamicSceneScale (deko3d_dynamic_scale.h): once a frame, where its GPU time is read back (one thread at a time).
// The game's thread takes the new scale at its next Present and makes its targets anew. Not while a measurement's phases
// set the scale.
static void DynamicSceneFrame(double gpuFrameMs)
{
    namespace scene_scale = deko3d_port::scene_scale;
    static deko3d_port::dynamic_scale::Governor governor;
    static float governorLow = 0.0f, governorHigh = 0.0f;
    static uint32_t governorScreen = 0;

    const float key = Config::SwitchDynamicSceneScale;
    const float low = scene_scale::Effective(key);
    const float high = scene_scale::Effective(Config::SwitchSceneScale);
    if (!g_gpuPhases.empty() || low >= high)
    {
        // Turned off while playing: back to the fixed scale.
        if (governor.count != 0 && g_gpuPhases.empty())
            g_sceneScaleAsked.store(high, std::memory_order_relaxed);
        governor = {};
        return;
    }

    const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
    if (governor.count == 0 || low != governorLow || high != governorHigh || Video::s_viewportHeight != governorScreen)
    {
        governor.Start(low, high, now);
        governorLow = low;
        governorHigh = high;
        governorScreen = Video::s_viewportHeight;
        g_sceneScaleAsked.store(governor.Scale(), std::memory_order_relaxed);
        return;
    }

    // Frame generation's part of the GPU's frame is not in the game's own lists (the base's port 1215, fh1-nx).
    const auto& generation = renut::dynamic_budget::g_frame_generation;
    const double budget = renut::dynamic_budget::BudgetLess(std::clamp(double(Config::SwitchDynamicSceneMs), 5.0, 100.0),
        generation.pace_fps.load(std::memory_order_relaxed), renut::dynamic_budget::RunningMs(generation, renut::dynamic_budget::SteadyNs()));
    const double share = std::clamp(int32_t(Config::SwitchDynamicPixelShare), 5, 100) / 100.0;
    const double average = governor.average;
    if (governor.Frame(gpuFrameMs, budget, share, now))
    {
        fprintf(stderr, "[dynamic scale] GPU %.1f ms a frame, %.1f allowed: the scene at %.3f\n", average, budget, governor.Scale());
        g_sceneScaleAsked.store(governor.Scale(), std::memory_order_relaxed);
    }
}

static uint64_t FrameDumpNumber(); // The frame that is recorded now, as SwitchFrameDumpEvery names its pictures.

// Called once the frame's fence has been waited on, so its timestamps are final.
static void PassProfilerCollect(double gpuFrameMs)
{
    if (!g_gpuPhases.empty())
    {
        const auto now = std::chrono::steady_clock::now();
        if (g_gpuPhaseLastFrame.time_since_epoch().count() != 0)
        {
            const double ms = std::chrono::duration<double, std::milli>(now - g_gpuPhaseLastFrame).count();
            g_gpuPhaseLongestMs = std::max(g_gpuPhaseLongestMs, ms);
            g_gpuPhaseStalls += ms >= 150.0;
        }
        g_gpuPhaseLastFrame = now;
    }

    if (g_gpuPhaseSettle != 0)
    {
        g_gpuPhaseSettle--;
        return;
    }

    auto& frame = g_passProfilerFrames[g_frame];
    if (!g_passProfilerEnabled || !frame.recorded)
        return;

    frame.queries->queryResults();
    const uint64_t* timestamps = frame.queries->getResults();

    // Group by target description and by the order among passes with the same description.
    std::vector<uint32_t> ordinals(frame.passes.size());
    std::vector<double> passMs(frame.passes.size());
    uint64_t frameDraws = 0;
    for (size_t i = 0; i < frame.passes.size(); i++)
    {
        const auto& pass = frame.passes[i];
        const double ms = double(timestamps[i + 1] - timestamps[i]) / 1000000.0; // see the GPU timer note

        uint32_t ordinal = 0;
        for (size_t j = 0; j < i; j++)
        {
            const auto& other = frame.passes[j];
            if (other.width == pass.width && other.height == pass.height && other.colorFormat == pass.colorFormat &&
                other.depthFormat == pass.depthFormat && other.samples == pass.samples && other.kind == pass.kind &&
                other.step == pass.step)
            {
                ordinal++;
            }
        }
        ordinals[i] = ordinal;
        passMs[i] = ms;
        frameDraws += pass.draws;

        PassProfilerTotal* total = FindPassTotal(g_passProfilerTotals, pass, ordinal, true);
        total->gpuMs += ms;
        total->draws += pass.draws;
        total->shaded += PixelCounterSince(frame.pixelQueries.get(), uint32_t(i), uint32_t(i + 1), 0);
        total->passed += PixelCounterSince(frame.pixelQueries.get(), uint32_t(i), uint32_t(i + 1), 1);
        total->vertices += PixelCounterSince(frame.pixelQueries.get(), uint32_t(i), uint32_t(i + 1), 2);
    }

    // SwitchGpuSlowFrameMs.
    g_passProfilerFrameNumber++;
    g_gpuAllCounters.Add(frame.counters);
    g_gpuAllDraws += frameDraws;
    const bool slowFrame = g_gpuSlowFrameMs > 0.0 && gpuFrameMs >= g_gpuSlowFrameMs;
    if (slowFrame)
        PassProfilerTakeSlowFrame(frame, ordinals, passMs, frameDraws, gpuFrameMs);

    if (g_drawProfilerEnabled && !frame.draws.empty())
    {
        const uint32_t drawCount = uint32_t(frame.draws.size());
        const uint64_t* poolResults[DRAW_PROFILER_MAX_POOLS]{};
        for (uint32_t pool = 0; pool * DRAW_PROFILER_POOL_SIZE < drawCount; pool++)
        {
            frame.drawQueries[pool]->queryResults();
            poolResults[pool] = frame.drawQueries[pool]->getResults();
        }

        auto drawTimestamp = [&](uint32_t index)
            {
                return poolResults[index / DRAW_PROFILER_POOL_SIZE][index % DRAW_PROFILER_POOL_SIZE];
            };

        for (uint32_t i = 0; i < drawCount; i++)
        {
            const auto& draw = frame.draws[i];
            const uint64_t previous = (i > 0 && frame.draws[i - 1].pass == draw.pass) ? drawTimestamp(i - 1) : timestamps[draw.pass];
            const int64_t ticks = int64_t(drawTimestamp(i) - previous);
            const double ms = double(std::max<int64_t>(ticks, 0)) / 1000000.0;

            const auto& pass = frame.passes[draw.pass];
            DrawProfilerKey key{};
            key.width = pass.width;
            key.height = pass.height;
            key.colorFormat = pass.colorFormat;
            key.depthFormat = pass.depthFormat;
            key.samples = pass.samples;
            key.ordinal = ordinals[draw.pass];
            key.vertexShader = draw.vertexShader;
            key.pixelShader = draw.pixelShader;
            key.state = draw.state;

            auto& total = g_drawProfilerTotals[key];
            total.gpuMs += ms;
            total.draws++;
            total.count += draw.count;
            if (i > 0 && frame.draws[i - 1].pass == draw.pass)
            {
                total.shaded += PixelCounterSince(frame.drawPixelQueries.get(), i - 1, i, 0);
                total.passed += PixelCounterSince(frame.drawPixelQueries.get(), i - 1, i, 1);
                total.vertices += PixelCounterSince(frame.drawPixelQueries.get(), i - 1, i, 2);
                if (g_scene.pixelCounters && PixelCounterSince(frame.drawPixelQueries.get(), i - 1, i, 1) == 0)
                {
                    const bool outside = PixelCounterSince(frame.drawPixelQueries.get(), i - 1, i, 3) == 0;
                    (outside ? total.outsideDraws : total.hiddenDraws)++;
                    (outside ? total.outsideCount : total.hiddenCount) += draw.count;
                }
            }

            if (slowFrame)
            {
                auto& slowTotal = g_drawProfilerSlowTotals[key];
                slowTotal.gpuMs += ms;
                slowTotal.draws++;
                slowTotal.count += draw.count;
            }
        }
    }

    g_passProfilerFrameMs += gpuFrameMs;

    if (g_passProfilerFrameCount == 0 && !g_gpuPhases.empty())
        PhaseCpuBegins();
    if (++g_passProfilerFrameCount < (g_gpuPhases.empty() ? 300u : 150u))
        return;

    std::sort(g_passProfilerTotals.begin(), g_passProfilerTotals.end(),
        [](const PassProfilerTotal& a, const PassProfilerTotal& b) { return a.gpuMs > b.gpuMs; });

    const double frames = double(g_passProfilerFrameCount);
    std::string report;
    report.reserve(8192);
    if (!g_gpuPhases.empty())
    {
        const std::time_t wallTime = std::time(nullptr);
        std::tm local{};
        localtime_r(&wallTime, &local);
        AppendFormat(report, "[gpu phase] %zu %s: %.2f ms; longest frame %.0f ms, %u of 150 ms and more; clock %02d:%02d:%02d, up to frame %llu%s\n", g_gpuPhase,
            g_gpuPhases[g_gpuPhase].c_str(), g_passProfilerFrameMs / frames, g_gpuPhaseLongestMs, g_gpuPhaseStalls, local.tm_hour,
            local.tm_min, local.tm_sec, (unsigned long long)FrameDumpNumber(), App::s_isWerehog ? ", by night" : "");
        g_gpuPhaseLongestMs = 0.0;
        g_gpuPhaseStalls = 0;
        PhaseCpuReport(report);
    }
    AppendFormat(report, "[gpu passes] average over %u frames, GPU frame %.2f ms:\n", g_passProfilerFrameCount, g_passProfilerFrameMs / frames);
#if defined(__SWITCH__)
    g_unseenLeftFrames = UnseenTakeLeft() / frames;
#endif
    if (!g_gpuPhases.empty())
    {
        uint64_t draws = 0;
        for (const auto& total : g_passProfilerTotals)
            draws += total.draws;

        const size_t next = double(draws + g_sceneCounters.unseenDraws) / frames + g_unseenLeftFrames > 1000.0 ? (g_gpuPhase + 1) % g_gpuPhases.size() : 0;
        if (next != g_gpuPhase)
        {
            g_gpuPhase = next;
            g_gpuPhaseChange = true;
            g_gpuPhaseSettle = 2 * NUM_FRAMES + 2;
        }
    }
    AppendFormat(report, "  per frame: %.1f vertex/index buffer unlocks streamed, %.1f copied into place, %.1f texture updates\n",
        double(g_profilerStreamedBuffers) / frames, double(g_profilerCopiedBuffers) / frames, double(g_profilerTextureUpdates) / frames);

    uint64_t resolveCopies = 0;
    for (uint64_t count : g_profilerResolveCopies)
        resolveCopies += count;

    AppendFormat(report, "  per frame: %.1f resolve copies (%.1f before draws, %.1f at clears, %.1f at present, %.1f other), "
        "%.2f Mpixels; %.1f handed over at clears, %.1f kept pending over present, %.1f depth dropped; "
        "%.1f barrier batches, %.1f render target changes\n",
        double(resolveCopies) / frames, double(g_profilerResolveCopies[PASS_PROFILER_COPIES_BEFORE_DRAW]) / frames,
        double(g_profilerResolveCopies[PASS_PROFILER_COPIES_AT_CLEAR]) / frames,
        double(g_profilerResolveCopies[PASS_PROFILER_COPIES_AT_PRESENT]) / frames,
        double(g_profilerResolveCopies[PASS_PROFILER_COPIES_OTHER]) / frames, double(g_profilerResolvePixels) / 1000000.0 / frames,
        double(g_profilerHandOvers) / frames, double(g_profilerCopiesKept) / frames, double(g_profilerDepthDropped) / frames,
        double(g_profilerBarrierBatches) / frames, double(g_profilerFramebufferChanges) / frames);

    AppendFormat(report, "  per frame: %.1f copies replaced by a hand-over at the draw (not: %.1f blend or partial mask, "
        "%.1f depth bound, %.1f several textures, %.1f images differ, %.1f variant compiling); "
        "%.0f KB of shader constants uploaded, %.0f KB skipped\n",
        double(g_profilerCoverageHandOvers) / frames, double(g_profilerCoverageMissBlend) / frames,
        double(g_profilerCoverageMissDepth) / frames, double(g_profilerCoverageMissTextures) / frames,
        double(g_profilerCoverageMissImage) / frames, double(g_profilerCoverageMissVariant) / frames,
        double(g_profilerConstantBytes) / 1024.0 / frames, double(g_profilerConstantBytesSaved) / 1024.0 / frames);

    AppendFormat(report, "  per frame: %.1f barrier batches inside a pass; game thread copied %.0f KB of shader constants "
        "(%.0f KB spanned by the changed registers)\n",
        double(g_profilerMidPassBarrierBatches) / frames,
        double(g_profilerMainConstantCopiedBytes.load(std::memory_order_relaxed)) / 1024.0 / frames,
        double(g_profilerMainConstantSpanBytes.load(std::memory_order_relaxed)) / 1024.0 / frames);

    AppendFormat(report, "  per frame: %.1f hand-overs without marks or fix-up (full coverage not proven: %.1f not a quad, "
        "%.1f shaders, %.1f shape, %.1f edges); %.1f of %.1f colour clears skipped, %.1f no-op draws skipped\n",
        double(g_profilerExactHandOvers) / frames, double(g_profilerExactCoverageMisses[0]) / frames,
        double(g_profilerExactCoverageMisses[1]) / frames, double(g_profilerExactCoverageMisses[2]) / frames,
        double(g_profilerExactCoverageMisses[3]) / frames, double(g_profilerClearsSkipped) / frames,
        double(g_profilerClearsDeferred) / frames, double(g_profilerNoOpDraws) / frames);

    AppendFormat(report, "  per frame: %.0f render and sampler states not sent by the game thread, %.0f pipeline and %.0f sampler "
        "lookups answered from their caches\n",
        double(g_profilerStatesSkipped.load(std::memory_order_relaxed)) / frames, double(g_profilerPipelineCacheHits) / frames,
        double(g_profilerSamplerCacheHits) / frames);
    AppendFormat(report, "  pipelines the render thread created for a draw: %u, %.1f ms in all, the longest %.1f ms (round 12)\n",
        g_profilerRenderThreadPipelines, g_profilerRenderThreadPipelineMs, g_profilerRenderThreadPipelineLongestMs);
    LeanReport(report, frames);
    HeldDrawsReport(report, frames);
#ifdef UNLEASHED_RECOMP_SWITCH
    // Falls and falls in one place of the game: something big is made anew each frame and cuts the heap into pieces.
    AppendFormat(report, "  memory: the heap can still grow by %.1f MB\n", double(plume::Deko3DHeapRoom()) / (1024.0 * 1024.0));
    if (!g_gpuPhases.empty())
    {
        // The renderer's own counts since the last report, a frame (SetGpuPhase turns its census on).
        const auto& stats = plume::GetDeko3DStats();
        const std::pair<const char*, const std::atomic<uint64_t>*> counts[] = {
            { "depth decompressed while bound", &stats.depthResolvesBound }, { "later", &stats.depthResolvesLater },
            { "left for later", &stats.depthResolvesDeferred }, { "clears", &stats.diagClears },
            { "clears dropped", &stats.clearsDropped }, { "target binds", &stats.diagFramebufferBinds },
            { "depth target changes", &stats.diagDepthChanges }, { "lists", &stats.diagListEnds },
            { "descriptor cache drops", &stats.diagDescInvalidates }, { "shader cache drops", &stats.diagCodeInvalidates },
            { "waits for primitives", &stats.barriersPrimitives }, { "for pixels", &stats.barriersFragments },
            { "for all", &stats.barriersFull }, { "with the texture cache dropped", &stats.barriersImageInvalidate },
            { "pipeline binds", &stats.pipelineBinds }, { "draws", &stats.draws },
            { "of them not prepared again", &stats.settledDraws }, { "of these wrongly (settlecheck)", &stats.settledWrong },
        };
        static uint64_t s_before[std::size(counts)];
        report += "  deko3d per frame:";
        for (size_t i = 0; i < std::size(counts); i++)
        {
            const uint64_t now = counts[i].second->load(std::memory_order_relaxed);
            AppendFormat(report, "%s %.1f %s", i != 0 ? "," : "", double(now - s_before[i]) / frames, counts[i].first);
            s_before[i] = now;
        }
        report += "\n";
    }
#endif

    // Taken (and reset) under the lock: with SwitchPresentOnRenderThread both threads add to them.
    double frameTimes[FRAME_TIME_COUNT];
    double longestWork;
    uint32_t frameTimeFrames;
    {
        std::lock_guard lock(g_frameTimesMutex);
        memcpy(frameTimes, g_profilerFrameTimes, sizeof(frameTimes));
        longestWork = g_profilerLongestWork;
        frameTimeFrames = g_profilerFrameTimeFrames;
        memset(g_profilerFrameTimes, 0, sizeof(g_profilerFrameTimes));
        g_profilerLongestWork = 0.0;
        g_profilerFrameTimeFrames = 0;
    }

    if (frameTimeFrames != 0)
    {
        const double timedFrames = double(frameTimeFrames);
        AppendFormat(report, "  game thread per frame: %.2f ms working (longest %.1f), then in Present %.2f ms waiting for the "
            "render thread, %.2f presenting, %.2f waiting for the GPU, %.2f for the next image, %.2f in the frame limiter%s\n",
            frameTimes[FRAME_TIME_WORK] / timedFrames, longestWork,
            frameTimes[FRAME_TIME_RENDER_THREAD] / timedFrames, frameTimes[FRAME_TIME_PRESENT] / timedFrames,
            frameTimes[FRAME_TIME_GPU] / timedFrames, frameTimes[FRAME_TIME_ACQUIRE] / timedFrames,
            frameTimes[FRAME_TIME_LIMITER] / timedFrames,
            g_presentOnRenderThread ? " (presenting, the GPU wait and the next image on the render thread)" : "");
        if (g_presentWithoutRecordWait)
        {
            AppendFormat(report, "  present without the record wait: the wait above is for the previous frame, at the start of Present; "
                "locks waited %.3f ms per frame for it\n",
                double(g_presentTailLockWaitNanoseconds.exchange(0, std::memory_order_relaxed)) / 1e6 / timedFrames);
        }
    }

    AppendFormat(report, "  per frame: %.1f colour and %.1f depth restores skipped (copy draws not skipped: %.1f not a draw of vertices "
        "from memory, %.1f shaders, %.1f blend or other writes, %.1f texture not the target's pending resolve, %.1f filtering, "
        "%.1f texture coordinates)\n",
        double(g_profilerRestoresSkipped[0]) / frames, double(g_profilerRestoresSkipped[1]) / frames,
        double(g_profilerRestoreMisses[0]) / frames, double(g_profilerRestoreMisses[1]) / frames,
        double(g_profilerRestoreMisses[2]) / frames, double(g_profilerRestoreMisses[3]) / frames,
        double(g_profilerRestoreMisses[4]) / frames, double(g_profilerRestoreMisses[5]) / frames);

    AppendFormat(report, "  per frame (round 9): %.1f dead resolve copies not made (%.1f read first, %.1f undecided; %.3f ms waited "
        "for commands); %.1f colour clears made in a later pass, %.1f waiting clears replaced, %.1f of %.1f depth clears not made\n",
        double(g_profilerDeadCopiesSkipped) / frames, double(g_profilerDeadCopiesRead) / frames,
        double(g_profilerDeadCopiesUnknown) / frames, double(g_profilerDeadCopyWaitUs) / 1000.0 / frames,
        double(g_profilerClearsCarried) / frames, double(g_profilerClearsReplaced) / frames,
        double(g_profilerDepthClearsSkipped) / frames, double(g_profilerDepthClearsDeferred) / frames);

    AppendFormat(report, "  per frame (round 15): %.1f resolve copies dropped at submit, %.1f drawn; %.1f draws with a read-only "
        "depth buffer (%.1f with its resolves only bound); %.1f depth restores aliased, %.1f draws on the alias, %.1f alias "
        "copies\n",
        double(g_profilerSubmitCopiesDropped) / frames, double(g_profilerSubmitCopiesKept) / frames,
        double(g_profilerReadOnlyDepthDraws) / frames, double(g_profilerSampledSlotDraws) / frames,
        double(g_profilerDepthAliasRestores) / frames, double(g_profilerDepthAliasDraws) / frames,
        double(g_profilerDepthAliasCopies) / frames);

    SceneReport(report, frames);

    {
        extern std::atomic<uint32_t> g_switchAudioUnderruns;
        std::string threads;
        os::switch_cpu_profiler::AppendThreadCpuUsage(threads);
        AppendFormat(report, "  cpu: %s; audio gaps since start %u\n", threads.empty() ? "-" : threads.c_str(),
            g_switchAudioUnderruns.load(std::memory_order_relaxed));
    }

    double shown = 0.0;
    size_t lines = 0;
    for (const auto& total : g_passProfilerTotals)
    {
        if (lines++ == 30)
            break;

        const auto& p = total.pass;
        const double ms = total.gpuMs / frames;
        shown += ms;
        if (p.kind != PASS_PROFILER_PASS)
        {
            static constexpr const char* TRIGGERS[] = { "", "before-draw", "at-clear", "at-present", "other", "(pre-pass)" };
            AppendFormat(report, "  %6.2f ms  %4ux%-4u %-7s x%u copies %-11s #%u  draws %5.1f\n", ms, p.width, p.height,
                PassProfilerFormatName(p.colorFormat != RenderFormat::UNKNOWN ? p.colorFormat : p.depthFormat), p.samples,
                TRIGGERS[p.kind < PASS_PROFILER_KINDS ? p.kind : 0], total.ordinal, double(total.draws) / frames);
        }
        else if (p.width == 0)
            AppendFormat(report, "  %6.2f ms  frame start (no target)  draws %5.0f\n", ms, double(total.draws) / frames);
        else if (p.step != nullptr)
            AppendFormat(report, "  %6.3f ms  %4ux%-4u %s #%u\n", ms, p.width, p.height, p.step, total.ordinal);
        else
            AppendFormat(report, "  %6.2f ms  %4ux%-4u %-7s x%u depth %-5s #%u  draws %5.0f\n", ms, p.width, p.height,
                PassProfilerFormatName(p.colorFormat), p.samples, PassProfilerFormatName(p.depthFormat), total.ordinal,
                double(total.draws) / frames);
        if (total.shaded != 0 || total.passed != 0 || total.vertices != 0)
        {
            const double pixels = std::max(1.0, double(p.width) * p.height);
            AppendFormat(report, "             %.3f M pixels shaded (%.2f a pixel), %.3f M samples passed (%.2f), %.1f K "
                "vertices shaded\n", double(total.shaded) / 1e6 / frames, double(total.shaded) / frames / pixels,
                double(total.passed) / 1e6 / frames, double(total.passed) / frames / pixels, double(total.vertices) / 1e3 / frames);
        }
    }

    AppendFormat(report, "  (%.2f ms in the passes listed)\n", shown);

    if (g_drawProfilerEnabled && !g_drawProfilerTotals.empty())
        DrawProfilerPrint(frames, report);

    if (g_gpuSlowFrameMs > 0.0)
        GpuSlowFramesPrint(frames, report);

    WriteReportAsync(std::move(report));
    g_profilerStreamedBuffers = 0;
    g_profilerCopiedBuffers = 0;
    g_profilerTextureUpdates = 0;
    memset(g_profilerResolveCopies, 0, sizeof(g_profilerResolveCopies));
    g_profilerResolvePixels = 0;
    g_profilerHandOvers = 0;
    g_profilerCopiesKept = 0;
    g_profilerDepthDropped = 0;
    g_profilerBarrierBatches = 0;
    g_profilerFramebufferChanges = 0;
    g_profilerCoverageHandOvers = 0;
    g_profilerCoverageMissBlend = 0;
    g_profilerCoverageMissDepth = 0;
    g_profilerCoverageMissTextures = 0;
    g_profilerCoverageMissImage = 0;
    g_profilerCoverageMissVariant = 0;
    g_profilerConstantBytes = 0;
    g_profilerConstantBytesSaved = 0;
    g_profilerMidPassBarrierBatches = 0;
    g_profilerMainConstantSpanBytes.store(0, std::memory_order_relaxed);
    g_profilerMainConstantCopiedBytes.store(0, std::memory_order_relaxed);
    g_profilerExactHandOvers = 0;
    std::fill(std::begin(g_profilerExactCoverageMisses), std::end(g_profilerExactCoverageMisses), 0);
    g_profilerClearsDeferred = 0;
    g_profilerClearsSkipped = 0;
    g_profilerClearsCarried = 0;
    g_profilerClearsReplaced = 0;
    g_profilerDepthClearsDeferred = 0;
    g_profilerDepthClearsSkipped = 0;
    g_profilerDeadCopiesSkipped = 0;
    g_profilerSubmitCopiesDropped = 0;
    g_profilerSubmitCopiesKept = 0;
    g_profilerReadOnlyDepthDraws = 0;
    g_profilerDepthAliasRestores = 0;
    g_profilerSampledSlotDraws = 0;
    g_profilerDepthAliasDraws = 0;
    g_profilerDepthAliasCopies = 0;
    g_profilerDeadCopiesRead = 0;
    g_profilerDeadCopiesUnknown = 0;
    g_profilerDeadCopyWaitUs = 0;
    g_profilerNoOpDraws = 0;
    g_profilerPipelineCacheHits = 0;
    g_profilerRenderThreadPipelines = 0;
    g_profilerRenderThreadPipelineMs = 0.0;
    g_profilerRenderThreadPipelineLongestMs = 0.0;
    g_profilerSamplerCacheHits = 0;
    g_profilerStatesSkipped.store(0, std::memory_order_relaxed);
    memset(g_profilerRestoresSkipped, 0, sizeof(g_profilerRestoresSkipped));
    memset(g_profilerRestoreMisses, 0, sizeof(g_profilerRestoreMisses));

    g_passProfilerTotals.clear();
    g_drawProfilerTotals.clear();
    g_passProfilerFrameCount = 0;
    g_passProfilerFrameMs = 0.0;

    g_gpuAllCounters = {};
    g_gpuSlowCounters = {};
    g_gpuAllDraws = 0;
    g_gpuSlowDraws = 0;
    g_gpuSlowFrames = 0;
    g_gpuSlowFrameMsSum = 0.0;
    g_gpuSlowFrameLongestMs = 0.0;
    g_gpuSlowPassTotals.clear();
    g_gpuSlowestFrames.clear();
    g_drawProfilerSlowTotals.clear();
}
#endif
static bool g_commandListStates[NUM_FRAMES];

static RecompMutex g_copyMutex;
static std::unique_ptr<RenderCommandQueue> g_copyQueue;
static std::unique_ptr<RenderCommandList> g_copyCommandList;
static std::unique_ptr<RenderCommandFence> g_copyCommandFence;

static std::unique_ptr<RenderSwapChain> g_swapChain;
static bool g_swapChainValid;

#if defined(__SWITCH__)
static constexpr RenderFormat BACKBUFFER_FORMAT = RenderFormat::R8G8B8A8_UNORM;
#else
static constexpr RenderFormat BACKBUFFER_FORMAT = RenderFormat::B8G8R8A8_UNORM;
#endif

static std::unique_ptr<RenderCommandSemaphore> g_acquireSemaphores[NUM_FRAMES];
static std::unique_ptr<RenderCommandSemaphore> g_renderSemaphores[NUM_FRAMES];
static uint32_t g_backBufferIndex;
static std::unique_ptr<GuestSurface> g_backBufferHolder;
static GuestSurface* g_backBuffer;

static std::unique_ptr<RenderTexture> g_intermediaryBackBufferTexture;
#if defined(__SWITCH__)
// SwitchCmaa2 = 2: CMAA2 on the whole picture, interface included (for comparing pictures; on the back buffer's own texture,
// which BeginCommandList chooses then). The scene alone is SwitchPostAntiAliasing's.
static bool g_cmaa2OnWholePicture;
// The first draw into the back buffer, which copies the scene there, is still to come in this frame, and what it draws may be
// something else (TakesSceneCopy); and whether it is, even where the scene has the screen's size.
static bool g_sceneCopyDue;
static bool g_sceneCopyIsFiltered;
#endif
static uint32_t g_intermediaryBackBufferTextureWidth;
static uint32_t g_intermediaryBackBufferTextureHeight;
static uint32_t g_intermediaryBackBufferTextureDescriptorIndex;

static std::unique_ptr<RenderPipeline> g_gammaCorrectionPipeline;

struct std::unique_ptr<RenderDescriptorSet> g_textureDescriptorSet;
struct std::unique_ptr<RenderDescriptorSet> g_samplerDescriptorSet;

enum
{
    TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D,
    TEXTURE_DESCRIPTOR_NULL_TEXTURE_3D,
    TEXTURE_DESCRIPTOR_NULL_TEXTURE_CUBE,
    TEXTURE_DESCRIPTOR_NULL_COUNT
};

struct TextureDescriptorAllocator
{
    RecompMutex mutex;
    uint32_t capacity = TEXTURE_DESCRIPTOR_NULL_COUNT;
    std::vector<uint32_t> freed;
    // Heap size when it is smaller than the arrays (the Switch's compact heap); no limit otherwise.
    uint32_t limit = UINT32_MAX;
    bool exhausted = false;

    uint32_t allocate()
    {
        std::lock_guard lock(mutex);

        uint32_t value;
        if (!freed.empty())
        {
            value = freed.back();
            freed.pop_back();
        }
        else if (capacity >= limit)
        {
            // Out of descriptors: hand out the null 2D texture, whose descriptor is never overwritten.
            if (!exhausted)
            {
                fprintf(stderr, "Texture descriptors: the heap of %u is full; further textures get the null texture.\n", limit);
                exhausted = true;
            }

            value = TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D;
        }
        else
        {
            value = capacity;
            ++capacity;

#if defined(__SWITCH__)
            // High-water mark of the heap, so its size can be checked against real play sessions.
            if ((capacity % 1024) == 0)
                fprintf(stderr, "Texture descriptors: %u in use at most so far.\n", capacity);
#endif
        }

        return value;
    }

    void free(uint32_t value)
    {
        assert(value != NULL || exhausted);
        if (value < TEXTURE_DESCRIPTOR_NULL_COUNT)
            return; // A null descriptor handed out by a full heap: not ours to recycle.

        std::lock_guard lock(mutex);
        freed.push_back(value);
    }
};

static std::unique_ptr<RenderTexture> g_blankTextures[TEXTURE_DESCRIPTOR_NULL_COUNT];
static std::unique_ptr<RenderTextureView> g_blankTextureViews[TEXTURE_DESCRIPTOR_NULL_COUNT];

static TextureDescriptorAllocator g_textureDescriptorAllocator;

static std::unique_ptr<RenderPipelineLayout> g_pipelineLayout;
static xxHashMap<std::unique_ptr<RenderPipeline>> g_pipelines;

#ifdef ASYNC_PSO_DEBUG
static std::atomic<uint32_t> g_pipelinesCreatedInRenderThread;
static std::atomic<uint32_t> g_pipelinesCreatedAsynchronously;
static std::atomic<uint32_t> g_pipelinesDropped;
static std::atomic<uint32_t> g_pipelinesCurrentlyCompiling;
static std::string g_pipelineDebugText;
static RecompMutex g_debugMutex;
#endif

#ifdef PSO_CACHING
static xxHashMap<PipelineState> g_pipelineStatesToCache;
static RecompMutex g_pipelineCacheMutex;
#endif

static std::atomic<uint32_t> g_compilingPipelineTaskCount;
static std::atomic<uint32_t> g_pendingPipelineTaskCount;

enum class PipelineTaskType
{
    Null,
    DatabaseData,
    PrecompilePipelines,
    RecompilePipelines
};

struct PipelineTask
{
    PipelineTaskType type{};
    boost::shared_ptr<Hedgehog::Database::CDatabaseData> databaseData;
};

static RecompMutex g_pipelineTaskMutex;
static std::vector<PipelineTask> g_pipelineTaskQueue;

static void EnqueuePipelineTask(PipelineTaskType type, const boost::shared_ptr<Hedgehog::Database::CDatabaseData>& databaseData)
{
    // Precompiled pipelines deliberately do not increment 
    // this counter to overlap the compilation with intro logos.
    if (type != PipelineTaskType::PrecompilePipelines)
        ++g_compilingPipelineTaskCount;

    {
        std::lock_guard lock(g_pipelineTaskMutex);
        g_pipelineTaskQueue.emplace_back(type, databaseData);
    }

    if ((++g_pendingPipelineTaskCount) == 1)
        g_pendingPipelineTaskCount.notify_one();
}

static const PipelineState g_pipelineStateCache[] =
{
#include "cache/pipeline_state_cache.h"
};

#include "cache/vertex_element_cache.h"

static uint8_t* const g_vertexDeclarationCache[] =
{
#include "cache/vertex_declaration_cache.h"
};

static xxHashMap<std::pair<uint32_t, std::unique_ptr<RenderSampler>>> g_samplerStates;

static RecompMutex g_vertexDeclarationMutex;
static xxHashMap<GuestVertexDeclaration*> g_vertexDeclarations;

struct UploadBuffer
{
    static constexpr size_t SIZE = 16 * 1024 * 1024;

    std::unique_ptr<RenderBuffer> buffer;
    uint8_t* memory = nullptr;
#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    std::unique_ptr<RenderDescriptorSet> constantsSet;
#endif
};

struct UploadAllocator
{
    std::vector<UploadBuffer> buffers;
    uint32_t index = 0;
    uint32_t offset = 0;

    // reserve: bytes that must fit in the buffer from the returned offset (a uniform buffer binding covers
    // its whole block even when fewer bytes are written).
    UploadAllocation allocate(uint32_t size, uint32_t alignment, uint32_t reserve = 0)
    {
        assert(size <= UploadBuffer::SIZE);

        offset = (offset + alignment - 1) & ~(alignment - 1);

        if (offset + std::max(size, reserve) > UploadBuffer::SIZE)
        {
            ++index;
            offset = 0;
        }

        if (buffers.size() <= index)
            buffers.resize(index + 1);

        auto& buffer = buffers[index];
        if (buffer.buffer == nullptr)
        {
            buffer.buffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(UploadBuffer::SIZE, RenderBufferFlag::CONSTANT | RenderBufferFlag::VERTEX | RenderBufferFlag::INDEX));
            buffer.memory = reinterpret_cast<uint8_t*>(buffer.buffer->map());

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
            // Bindings 0/1/2 = vertex, pixel and shared constants. The dynamic offsets
            // select the block; the ranges match the sizes declared in shader_common.h.
            buffer.constantsSet = g_constantsUboSetBuilder.create(g_device.get());
            buffer.constantsSet->setBuffer(0, buffer.buffer.get(), sizeof(g_vertexShaderConstants));
            buffer.constantsSet->setBuffer(1, buffer.buffer.get(), sizeof(g_pixelShaderConstants));
            buffer.constantsSet->setBuffer(2, buffer.buffer.get(), sizeof(SharedConstants));
#endif
        }
        
        auto ref = buffer.buffer->at(offset);
        offset += size;

        UploadAllocation result{ ref.ref, ref.offset, buffer.memory + ref.offset };
#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
        result.constantsSet = buffer.constantsSet.get();
#endif
        return result;
    }

    // [Switch] SwitchTrimConstantUploads: the first copySize bytes of a constant block of blockSize bytes.
    UploadAllocation allocateConstants(const void* memory, uint32_t copySize, uint32_t blockSize, uint32_t alignment)
    {
        auto result = allocate(copySize, alignment, blockSize);
        memcpy(result.memory, memory, copySize);
        return result;
    }

    template<bool TByteSwap, typename T>
    UploadAllocation allocate(const T* memory, uint32_t size, uint32_t alignment)
    {
        auto result = allocate(size, alignment);

        if constexpr (TByteSwap)
        {
            auto destination = reinterpret_cast<T*>(result.memory);

            for (size_t i = 0; i < size; i += sizeof(T))
            {
                *destination = ByteSwap(*memory);
                ++destination;
                ++memory;
            }
        }
        else
        {
            memcpy(result.memory, memory, size);
        }

        return result;
    }

    void reset()
    {
        index = 0;
        offset = 0;
    }
};

static UploadAllocator g_uploadAllocators[NUM_FRAMES];

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
// Where the vertex/pixel/shared constant blocks currently live, and what set 4 was last bound to.
struct ConstantsUboBinding
{
    RenderDescriptorSet* sets[3]{};
    uint32_t offsets[3]{};
    RenderDescriptorSet* boundSet = nullptr;
    uint32_t boundOffsets[3]{};

    void Record(size_t index, const UploadAllocation& allocation)
    {
        sets[index] = allocation.constantsSet;
        offsets[index] = uint32_t(allocation.offset);
    }

    // One descriptor set can only address its own upload buffer.
    bool InOneBuffer() const
    {
        return sets[0] == sets[1] && sets[1] == sets[2];
    }

    void Bind(RenderCommandList* commandList)
    {
        if (sets[0] == nullptr || !InOneBuffer())
            return;

        if (boundSet == sets[0] && memcmp(boundOffsets, offsets, sizeof(offsets)) == 0)
            return;

        commandList->setGraphicsDescriptorSetDynamic(sets[0], CONSTANTS_UBO_SET_INDEX, offsets, 3);
        boundSet = sets[0];
        memcpy(boundOffsets, offsets, sizeof(offsets));
    }
};

static ConstantsUboBinding g_constantsUboBinding;
#endif

#if defined(__SWITCH__)
// SwitchDeko3DPushConstants (gpu/deko3d_port.h). While it is on, nothing is recorded in g_constantsUboBinding but in boundSet that its buffers
// are bound (null asks for them again, as for the blocks in the upload memory).
static deko3d_port::PushedConstants g_pushedConstants;
// The same for the depth pre-pass's list (scene_passes.inl). A buffer of its own: that list is recorded beside the frame's but runs before
// it, so what the frame's draws send is not there yet, and what it sends itself must not be what they find.
static deko3d_port::PushedConstants g_prepassConstants;
static RenderDescriptorSet* const PUSHED_CONSTANTS_BOUND = reinterpret_cast<RenderDescriptorSet*>(uintptr_t(1));
static_assert(sizeof(g_vertexShaderConstants) == deko3d_port::PushedConstants::VERTEX_BYTES &&
    sizeof(g_pixelShaderConstants) == deko3d_port::PushedConstants::PIXEL_BYTES && sizeof(SharedConstants) == deko3d_port::PushedConstants::SHARED_BYTES);
#endif

struct IntermediaryUploadAllocator
{
    static constexpr size_t SIZE = 16 * 1024 * 1024;

    std::vector<std::unique_ptr<uint8_t[]>> buffers;
    uint32_t index = 0;
    uint32_t offset = 0;

    uint8_t* allocate(uint32_t size)
    {
        assert(size <= SIZE);

        if (offset + size > SIZE)
        {
            ++index;
            offset = 0;
        }

        if (buffers.size() <= index)
            buffers.resize(index + 1);

        auto& buffer = buffers[index];
        if (buffer == nullptr)
            buffer = std::make_unique_for_overwrite<uint8_t[]>(SIZE);

        auto result = buffer.get() + offset;
        offset += ((size + 0xF) & ~0xF);

        return result;
    }

    uint8_t* allocate(const void* memory, uint32_t size)
    {
        auto result = allocate(size);
        memcpy(result, memory, size);
        return result;
    }

    void reset()
    {
        index = 0;
        offset = 0;
    }
};

// SwitchPresentWithoutRecordWait: one per frame the render thread may still be recording (see Video::Present). The
// D3D thread allocates from the current one; without the switch it is always the first.
static IntermediaryUploadAllocator g_intermediaryUploadAllocators[2];
static uint32_t g_intermediaryUploadAllocatorIndex = 0;

static IntermediaryUploadAllocator& CurrentIntermediaryUploadAllocator()
{
    return g_intermediaryUploadAllocators[g_intermediaryUploadAllocatorIndex];
}

static std::vector<GuestResource*> g_tempResources[NUM_FRAMES];
static std::vector<std::unique_ptr<RenderBuffer>> g_tempBuffers[NUM_FRAMES];

template<GuestPrimitiveType PrimitiveType>
struct PrimitiveIndexData
{
    std::vector<uint16_t> indexData;
    RenderBufferReference indexBuffer;
    uint32_t currentIndexCount = 0;

    uint32_t prepare(uint32_t guestPrimCount)
    {
        uint32_t primCount;
        uint32_t indexCountPerPrimitive;

        switch (PrimitiveType)
        {
        case D3DPT_TRIANGLEFAN:
            primCount = guestPrimCount - 2;
            indexCountPerPrimitive = 3; 
            break;
        case D3DPT_QUADLIST:
            primCount = guestPrimCount / 4;
            indexCountPerPrimitive = 6;
            break;
        default:
            assert(false && "Unknown primitive type.");
            break;
        }

        uint32_t indexCount = primCount * indexCountPerPrimitive;

        if (indexData.size() < indexCount)
        {
            const size_t oldPrimCount = indexData.size() / indexCountPerPrimitive;
            indexData.resize(indexCount);

            for (size_t i = oldPrimCount; i < primCount; i++)
            {
                switch (PrimitiveType)
                {
                case D3DPT_TRIANGLEFAN:
                {
                    indexData[i * 3 + 0] = 0;
                    indexData[i * 3 + 1] = static_cast<uint16_t>(i + 1);
                    indexData[i * 3 + 2] = static_cast<uint16_t>(i + 2);
                    break;
                }
                case D3DPT_QUADLIST:
                {
                    indexData[i * 6 + 0] = static_cast<uint16_t>(i * 4 + 0);
                    indexData[i * 6 + 1] = static_cast<uint16_t>(i * 4 + 1);
                    indexData[i * 6 + 2] = static_cast<uint16_t>(i * 4 + 2);

                    indexData[i * 6 + 3] = static_cast<uint16_t>(i * 4 + 0);
                    indexData[i * 6 + 4] = static_cast<uint16_t>(i * 4 + 2);
                    indexData[i * 6 + 5] = static_cast<uint16_t>(i * 4 + 3);
                    break;
                }
                default:
                    assert(false && "Unknown primitive type.");
                    break;
                }
            }
        }

        if (indexBuffer == NULL || currentIndexCount < indexCount)
        {
            auto allocation = g_uploadAllocators[g_frame].allocate<false>(indexData.data(), indexCount * 2, 2);
            indexBuffer = allocation.buffer->at(allocation.offset);
            currentIndexCount = indexCount;
        }

        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.buffer, indexBuffer);
        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.size, indexCount * 2);
        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.format, RenderFormat::R16_UINT);

        return indexCount;
    }

    void reset()
    {
        indexBuffer = {};
        currentIndexCount = 0;
    }
};

static PrimitiveIndexData<D3DPT_TRIANGLEFAN> g_triangleFanIndexData;
static PrimitiveIndexData<D3DPT_QUADLIST> g_quadIndexData;

#if defined(__SWITCH__)
static void ForgetDestroyedBuffer(const GuestBuffer* buffer);
#endif

#if defined(__SWITCH__)
// [Switch] SwitchResolveHandOver: views, descriptors and framebuffers that commands already recorded
// in the frame may still use after their texture or surface got another image. Released when the
// frame slot comes around again (its fence has been waited on by then).
static std::vector<std::unique_ptr<RenderTextureView>> g_handOverViews[NUM_FRAMES];
static std::vector<uint32_t> g_handOverDescriptors[NUM_FRAMES];
static std::vector<std::unique_ptr<RenderFramebuffer>> g_handOverFramebuffers[NUM_FRAMES];

// Every render target and depth surface alive (not the back buffer). Their framebuffer caches are keyed
// by colour image, so a destroyed image is dropped from all of them: a new image at the same address
// must not find a framebuffer of the old one. Images move between textures and surfaces with hand-overs.
static ankerl::unordered_dense::set<GuestSurface*> g_liveSurfaces;

static void ForgetFramebuffersOf(const RenderTexture* image)
{
    // (Round 15: with the variant that attaches the depth buffer read-only, keyed by the image with bit 0 set.)
    const RenderTexture* const keys[] = { image, reinterpret_cast<const RenderTexture*>(reinterpret_cast<uintptr_t>(image) | 1) };
    for (GuestSurface* surface : g_liveSurfaces)
    {
        for (const RenderTexture* key : keys)
        {
            auto findResult = surface->framebuffers.find(key);
            if (findResult != surface->framebuffers.end())
            {
                if (g_framebuffer == findResult->second.get())
                    g_framebuffer = nullptr;

                surface->framebuffers.erase(findResult);
            }
        }
    }
}
#endif

#if defined(__SWITCH__)
static void ForgetCoverageFramebuffersOf(const RenderTexture* image);
#endif

static void DestructTempResources()
{
#if defined(__SWITCH__)
    for (uint32_t descriptorIndex : g_handOverDescriptors[g_frame])
        g_textureDescriptorAllocator.free(descriptorIndex);

    g_handOverDescriptors[g_frame].clear();
    g_handOverViews[g_frame].clear();
    g_handOverFramebuffers[g_frame].clear();
#endif

    for (auto resource : g_tempResources[g_frame])
    {
        switch (resource->type)
        {
        case ResourceType::Texture:
        case ResourceType::VolumeTexture:
        {
            const auto texture = reinterpret_cast<GuestTexture*>(resource);

            if (texture->mappedMemory != nullptr)
                g_userHeap.Free(texture->mappedMemory);

            g_textureDescriptorAllocator.free(texture->descriptorIndex);

            if (texture->patchedTexture != nullptr)
                g_textureDescriptorAllocator.free(texture->patchedTexture->descriptorIndex); 
            
            if (texture->recreatedCubeMapTexture != nullptr)
                g_textureDescriptorAllocator.free(texture->recreatedCubeMapTexture->descriptorIndex);

#if defined(__SWITCH__)
            if (texture->hadSurfaceImage)
            {
                ForgetFramebuffersOf(texture->texture);
                ForgetCoverageFramebuffersOf(texture->texture);
            }
#endif

            texture->~GuestTexture();
            break;
        }

        case ResourceType::VertexBuffer:
        case ResourceType::IndexBuffer:
        {
            const auto buffer = reinterpret_cast<GuestBuffer*>(resource);

#if defined(__SWITCH__)
            ForgetDestroyedBuffer(buffer);
            LeanForgetBuffer(buffer);
#endif

            if (buffer->mappedMemory != nullptr)
                g_userHeap.Free(buffer->mappedMemory);

            buffer->~GuestBuffer();
            break;
        }

        case ResourceType::RenderTarget:
        case ResourceType::DepthStencil:
        {
            const auto surface = reinterpret_cast<GuestSurface*>(resource);

            if (surface->descriptorIndex != NULL)
                g_textureDescriptorAllocator.free(surface->descriptorIndex);

#if defined(__SWITCH__)
            g_liveSurfaces.erase(surface);
            ForgetFramebuffersOf(surface->texture);
            ForgetCoverageFramebuffersOf(surface->texture);
#endif

            surface->~GuestSurface();
            break;
        }

        case ResourceType::VertexDeclaration:
            reinterpret_cast<GuestVertexDeclaration*>(resource)->~GuestVertexDeclaration();
            break;

        case ResourceType::VertexShader:
        case ResourceType::PixelShader:
        {
            reinterpret_cast<GuestShader*>(resource)->~GuestShader();
            break;
        }
        }

        g_userHeap.Free(resource);
    }

    g_tempResources[g_frame].clear();
    g_tempBuffers[g_frame].clear();
}

static std::thread::id g_presentThreadId = std::this_thread::get_id();
#if defined(__SWITCH__)
// [Switch] Round 8: whether this thread is the D3D thread, remembered per thread until g_presentThreadId changes
// (g_presentThreadEpoch), instead of asking for the thread's id (pthread_self through newlib) on every render
// command and state the game sends.
// Round 9: by the thread's TLS region instead (TPIDRRO_EL0, one register read: every thread has its own), noted
// wherever g_presentThreadId is set, on that thread; the thread-local variables cost a call per access (-mtp=soft).
static std::atomic<uint32_t> g_presentThreadEpoch{ 0 };

static uintptr_t CurrentThreadTlsRegion()
{
    uintptr_t region;
    __asm__ ("mrs %x[data], tpidrro_el0" : [data] "=r" (region));
    return region;
}

static std::atomic<uintptr_t> g_presentThreadTlsRegion{ CurrentThreadTlsRegion() };

static bool IsPresentThread()
{
    return CurrentThreadTlsRegion() == g_presentThreadTlsRegion.load(std::memory_order_acquire);
}
#else
static bool IsPresentThread()
{
    return std::this_thread::get_id() == g_presentThreadId;
}
#endif
static std::atomic<bool> g_readyForCommands;
static void FlushDeferredRenderCommands();
#if defined(__SWITCH__)
// StateFilter: changed by any thread that sends a state other than the D3D thread, and by a new D3D thread.
static std::atomic<uint32_t> g_stateFilterEpoch{ 0 };

// [Switch] Round 9, SwitchPresentOnRenderThread. Present waits only until the render thread has recorded the
// frame; the render thread then submits it, presents, waits for the GPU to finish the frame slot it reuses and
// acquires the next image by itself (PresentOnRenderThread), while the game thread starts its next frame. Only
// once the game renders (its D3D thread took over; the installer's frames stay as they were).
static std::atomic<bool> g_gamePresenting{ false };
static std::atomic<bool> g_recordedCommandList{ false };
// Frames whose present the render thread has still to finish: the D3D thread waits for it before it locks a
// buffer or texture again (their unlocks are read from guest memory by the render thread; see WaitForPresentTail).
static std::atomic<uint32_t> g_presentTailsSent{ 0 };
static std::atomic<uint32_t> g_presentTailsDone{ 0 };
#endif


PPC_FUNC_IMPL(__imp__sub_824ECA00);
PPC_FUNC(sub_824ECA00)
{
    // Guard against thread ownership changes when between command lists.
    g_readyForCommands.wait(false);
    FlushDeferredRenderCommands(); // Normally empty here: Present flushes.
    g_presentThreadId = std::this_thread::get_id();
#if defined(__SWITCH__)
    g_presentThreadTlsRegion.store(CurrentThreadTlsRegion(), std::memory_order_release);
    g_presentThreadEpoch.fetch_add(1, std::memory_order_acq_rel);
    g_stateFilterEpoch.fetch_add(1, std::memory_order_acq_rel); // StateFilter: a new D3D thread starts afresh.
    g_gamePresenting.store(true, std::memory_order_release); // SwitchPresentOnRenderThread: the game renders now.
#endif
    __imp__sub_824ECA00(ctx, base);
}

static ankerl::unordered_dense::map<RenderTexture*, RenderTextureLayout> g_barrierMap;

static void AddBarrier(GuestBaseTexture* texture, RenderTextureLayout layout)
{
    if (texture != nullptr && texture->layout != layout)
    {
#if defined(__SWITCH__)
        SceneNoteLayout(texture->texture, texture->format, texture->layout, layout);
        if (g_prepassOpen && texture->texture == g_prepassDepthImage)
            PrepassClose(PREPASS_CLOSE_READ);
        if (g_halfLayersScene != nullptr && texture->texture == g_halfLayersScene)
            HalfLayersClose();
#endif
        g_barrierMap[texture->texture] = layout;
        texture->layout = layout;
    }
}

static std::vector<RenderTextureBarrier> g_barriers;

static void FlushBarriers()
{
    if (!g_barrierMap.empty())
    {
        for (auto& [texture, layout] : g_barrierMap)
            g_barriers.emplace_back(texture, layout);

        g_commandLists[g_frame]->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COPY, g_barriers);
#if defined(__SWITCH__)
        g_profilerBarrierBatches++;
        FrameLogBarriers(g_barriers.size());
#endif

        g_barrierMap.clear();
        g_barriers.clear();
    }
}

#ifdef UNLEASHED_RECOMP_D3D12
static std::unique_ptr<uint8_t[]> g_shaderCache;
#endif
static std::unique_ptr<uint8_t[]> g_buttonBcDiff;

static void LoadEmbeddedResources()
{
#ifdef UNLEASHED_RECOMP_D3D12
    // (deko3d's shader package is unpacked shader by shader, gpu/deko3d_port.cpp.)
    g_shaderCache = std::make_unique<uint8_t[]>(g_dxilCacheDecompressedSize);
    ZSTD_decompress(g_shaderCache.get(), g_dxilCacheDecompressedSize, g_compressedDxilCache, g_dxilCacheCompressedSize);
#endif

    g_buttonBcDiff = decompressZstd(g_button_bc_diff, g_button_bc_diff_uncompressed_size);
}

enum class CsdFilterState
{
    Unknown,
    On,
    Off
};

static CsdFilterState g_csdFilterState;

static ankerl::unordered_dense::set<GuestSurface*> g_pendingSurfaceCopies;
static ankerl::unordered_dense::set<GuestSurface*> g_pendingMsaaResolves;

enum class RenderCommandType
{
    SetRenderState,
    DestructResource,
    UnlockTextureRect,
    UnlockBuffer16,
    UnlockBuffer32,
    DrawImGui,
    ExecuteCommandList,
    BeginCommandList,
    StretchRect,
    SetRenderTarget,
    SetDepthStencilSurface,
    ExecutePendingStretchRectCommands,
    Clear,
    SetViewport,
    SetTexture,
    SetScissorRect,
    SetSamplerState,
    SetBooleans,
    SetVertexShaderConstants,
    SetPixelShaderConstants,
    AddPipeline,
    DrawPrimitive,
    DrawIndexedPrimitive,
    DrawPrimitiveUP,
    SetVertexDeclaration,
    SetVertexShader,
    SetStreamSource,
    SetIndices,
    SetPixelShader,
#if defined(__SWITCH__)
    ExecuteCommandBatch,
#endif
};

#if defined(__SWITCH__)
struct RenderCommandBatch;
#endif

struct RenderCommand
{
    RenderCommandType type;
    union
    {
#if defined(__SWITCH__)
        struct
        {
            RenderCommandBatch* batch; // nullptr: a stretch of g_renderCommandRing, free again up to `end` once it has run.
            uint32_t count;
            uint32_t end;
            const RenderCommand* commands;
        } executeCommandBatch;

        struct
        {
            // SwitchPresentOnRenderThread: the render thread presents and starts the next frame itself.
            bool pipelined;
            // SwitchPresentWithoutRecordWait: what the gamma pass reads from the game thread's state, as it was
            // when Present sent the command (the game thread may be in its next frame when the pass is recorded).
            bool captured;
            bool xboxColorCorrection;
            float brightness;
            uint32_t viewportWidth;
            uint32_t viewportHeight;
        } executeCommandList;
#endif

        struct
        {
            GuestRenderState type;
            uint32_t value;
        } setRenderState;

        struct 
        {
            GuestResource* resource;
        } destructResource;

        struct
        {
            GuestTexture* texture;
        } unlockTextureRect;

        struct
        {
            GuestBuffer* buffer;
        } unlockBuffer;

        struct 
        {
            GuestDevice* device;
            uint32_t flags;
            GuestTexture* texture;
        } stretchRect;

        struct 
        {
            GuestSurface* renderTarget;
        } setRenderTarget;

        struct 
        {
            GuestSurface* depthStencil;
        } setDepthStencilSurface;

        struct 
        {
            uint32_t flags;
            float color[4];
            float z;
        } clear;

        struct 
        {
            float x;
            float y;
            float width;
            float height;
            float minDepth;
            float maxDepth;
        } setViewport;

        struct 
        {
            uint32_t index;
            GuestTexture* texture;
        } setTexture;

        struct 
        {
            int32_t left;
            int32_t top;
            int32_t right;
            int32_t bottom;
        } setScissorRect;

        struct
        {
            uint32_t index;
            uint32_t data0;
            uint32_t data3;
            uint32_t data5;
        } setSamplerState;

        struct
        {
            uint32_t booleans;
        } setBooleans;

        struct
        {
            uint8_t* memory;
            uint32_t index;
            uint32_t size;
        } setVertexShaderConstants;  
        
        struct
        {
            uint8_t* memory;
            uint32_t index;
            uint32_t size;
        } setPixelShaderConstants;

        struct
        {
            XXH64_hash_t hash;
            RenderPipeline* pipeline;
        } addPipeline;

        struct 
        {
            uint32_t primitiveType; 
            uint32_t startVertex; 
            uint32_t primitiveCount;
        } drawPrimitive;

        struct 
        {
            uint32_t primitiveType;
            int32_t baseVertexIndex; 
            uint32_t startIndex;
            uint32_t primCount;
#if defined(__SWITCH__)
            uint32_t walk; // unseen_walk::Verdict
#endif
        } drawIndexedPrimitive;

        struct 
        {
            uint32_t primitiveType;
            uint32_t primitiveCount; 
            uint8_t* vertexStreamZeroData;
            uint32_t vertexStreamZeroSize;
            uint32_t vertexStreamZeroStride;
            CsdFilterState csdFilterState;
        } drawPrimitiveUP;

        struct 
        {
            GuestVertexDeclaration* vertexDeclaration;
        } setVertexDeclaration;

        struct 
        {
            GuestShader* shader;
        } setVertexShader;

        struct 
        {
            uint32_t index;
            GuestBuffer* buffer;
            uint32_t offset;
            uint32_t stride;
        } setStreamSource;

        struct 
        {
            GuestBuffer* buffer;
        } setIndices;

        struct 
        {
            GuestShader* shader;
        } setPixelShader;
    };
};

#if defined(__SWITCH__)
// moodycamel spins 10,000 times (tens of microseconds) before sleeping whenever the render thread
// catches up with the game thread. At priority 0x2D that spin is not time-sliced, so it would keep
// guest worker threads off that core; spin ~1,000 times (a few microseconds) instead.
struct RenderQueueTraits : moodycamel::ConcurrentQueueDefaultTraits
{
    static const int MAX_SEMA_SPINS = 1000;
};

static moodycamel::BlockingConcurrentQueue<RenderCommand, RenderQueueTraits> g_renderQueue;
#else
static moodycamel::BlockingConcurrentQueue<RenderCommand> g_renderQueue;
#endif

// Commands from the D3D thread (the present thread) are gathered and handed to the render thread
// in one bulk enqueue per draw, per flush point or when the batch is full, instead of one enqueue
// per state change. Every enqueue can wake the render thread (a kernel signal on the game thread
// plus a context switch) when it went to sleep waiting for work, which happens between most draws.
// Order is unchanged: everything this thread sends goes through the same batch. Other threads
// (pipeline compilation, resource destruction on loaders) enqueue directly, as before; their order
// relative to the D3D thread was never defined.
#if defined(__SWITCH__)
constexpr uint32_t RENDER_COMMAND_BATCH_SIZE = 512;

// [Switch] SwitchZeroCopyBatches (round 8). A batch is handed to the render thread as one command naming its
// buffer (ExecuteCommandBatch), which the render thread runs in place and then gives back, instead of being
// copied command by command into the queue and out of it again. The D3D thread then fills another buffer of
// the pool; when none is free (the render thread far behind), it copies the batch into the queue as before.
// Only the D3D thread takes buffers and only the render thread gives them back: a single-producer,
// single-consumer ring of free buffers.
struct RenderCommandBatch
{
    RenderCommand commands[RENDER_COMMAND_BATCH_SIZE];
};

constexpr uint32_t RENDER_COMMAND_BATCH_POOL = 32;

struct RenderCommandBatchPool
{
    RenderCommandBatch batches[RENDER_COMMAND_BATCH_POOL];
    RenderCommandBatch* free[RENDER_COMMAND_BATCH_POOL + 1];
    std::atomic<uint32_t> head{ 0 }; // Next to take (D3D thread).
    std::atomic<uint32_t> tail{ 0 }; // Next to give back (render thread).

    RenderCommandBatchPool()
    {
        for (uint32_t i = 0; i < RENDER_COMMAND_BATCH_POOL; i++)
            free[i] = &batches[i];
        tail.store(RENDER_COMMAND_BATCH_POOL, std::memory_order_release);
    }

    RenderCommandBatch* Take()
    {
        const uint32_t index = head.load(std::memory_order_relaxed);
        if (index == tail.load(std::memory_order_acquire))
            return nullptr;

        RenderCommandBatch* batch = free[index % std::size(free)];
        head.store(index + 1, std::memory_order_release);
        return batch;
    }

    void GiveBack(RenderCommandBatch* batch)
    {
        const uint32_t index = tail.load(std::memory_order_relaxed);
        free[index % std::size(free)] = batch;
        tail.store(index + 1, std::memory_order_release);
    }
};

static RenderCommandBatchPool g_renderCommandBatchPool;
static bool g_zeroCopyBatches = false;

// [Switch] SwitchCommandRing: the batches one behind the other in one ring. Places are counted on without end; a batch begins at a multiple of
// eight commands (five whole cache lines) and never wraps: the ring is longer by one batch than it counts. Two threads, one word between them.
struct RenderCommandRing
{
    static constexpr uint32_t SIZE = 32768, STEP = 8; // (A frame of a full stage has about 15,000.)
    alignas(64) RenderCommand commands[SIZE + RENDER_COMMAND_BATCH_SIZE];
    alignas(64) std::atomic<uint32_t> done{ 0 }; // All before it has run (render thread).
    alignas(64) uint32_t next = 0;               // Where the batch at hand begins (D3D thread).
    uint32_t seen = 0;                           // `done` as it was last looked at.

    // The place for a whole batch, nullptr while the render thread is a ring behind.
    RenderCommand* Place()
    {
        if (next + RENDER_COMMAND_BATCH_SIZE - seen > SIZE)
        {
            seen = done.load(std::memory_order_acquire);
            if (next + RENDER_COMMAND_BATCH_SIZE - seen > SIZE)
                return nullptr;
        }
        return commands + next % SIZE;
    }

    // Where the batch that holds `count` commands ends.
    uint32_t Close(uint32_t count) { return next += (count + STEP - 1) & ~(STEP - 1); }
};

static RenderCommandRing g_renderCommandRing;

// [Switch] Round 9, SwitchSkipDeadCopies. What the render thread has taken from the queue but not processed
// yet, in order: the rest of the batch it is in (the command being processed is batch[batchNext - 1]), then
// window[head, tail) (batches in it still to be expanded). The render loop processes from here; the
// look-ahead below reads it, and may take more commands from the queue into it, but never processes any.
struct RenderLookahead
{
    static constexpr size_t CAPACITY = 512;
    RenderCommand window[CAPACITY];
    size_t head = 0;
    size_t tail = 0;
    const RenderCommand* batch = nullptr;
    uint32_t batchNext = 0;
    uint32_t batchCount = 0;
};

static RenderLookahead g_lookahead;

// Takes the commands already in the queue into the window without waiting, or waits up to `timeoutUs` for some.
static bool TakeMoreRenderCommands(int64_t timeoutUs)
{
    auto& lookahead = g_lookahead;
    if (lookahead.tail == RenderLookahead::CAPACITY)
    {
        if (lookahead.head == 0)
            return false;

        std::memmove(lookahead.window, lookahead.window + lookahead.head, (lookahead.tail - lookahead.head) * sizeof(RenderCommand));
        lookahead.tail -= lookahead.head;
        lookahead.head = 0;
    }

    const size_t room = RenderLookahead::CAPACITY - lookahead.tail;
    const size_t count = timeoutUs > 0 ?
        g_renderQueue.wait_dequeue_bulk_timed(lookahead.window + lookahead.tail, room, timeoutUs) :
        g_renderQueue.try_dequeue_bulk(lookahead.window + lookahead.tail, room);

    lookahead.tail += count;
    g_renderCommandsTaken.store(g_renderCommandsTaken.load(std::memory_order_relaxed) + count, std::memory_order_relaxed);
    return count != 0;
}

// After which the D3D thread may wait for the render thread (Present) or relies on it being processed soon
// (an unlocked buffer or texture it may write again): the look-ahead never waits for more commands past one.
static bool RenderThreadIsAwaited(RenderCommandType type)
{
    switch (type)
    {
    case RenderCommandType::UnlockTextureRect:
    case RenderCommandType::UnlockBuffer16:
    case RenderCommandType::UnlockBuffer32:
    case RenderCommandType::DrawImGui:
    case RenderCommandType::ExecuteCommandList:
    case RenderCommandType::BeginCommandList:
    case RenderCommandType::ExecutePendingStretchRectCommands:
        return true;
    default:
        return false;
    }
}

enum class TextureFuture
{
    READ,    // something may read its contents first
    DEAD,    // resolved into again (every texel rewritten) or destroyed before anything can read it
    UNKNOWN, // neither, as far as the commands taken so far go
};

static bool g_skipDeadCopies = false;
static uint32_t g_deadCopyWaitBudgetUs = 0; // left for this frame

// Waiting for more commands only for copies this large (a 1920x1080 RGBA8 copy is ~8 MB and ~0.45 ms of GPU
// time; at low resolutions, where the CPU limits the frame, the render thread never waits), for at most
// this long per copy and per frame.
static constexpr uint64_t DEAD_COPY_WAIT_MIN_BYTES = 4ull << 20;
static constexpr uint64_t POST_DEAD_COPY_MIN_BYTES = 1ull << 20; // SwitchPostDeadCopies
static constexpr uint32_t DEAD_COPY_WAIT_MAX_US = 1000;
static constexpr uint32_t DEAD_COPY_WAIT_FRAME_US = 2000;
static constexpr uint32_t DEAD_COPY_SCAN_MAX_COMMANDS = 4096;

// Shows `visit` the commands that the render thread has not processed yet, in order, until it returns true. When those taken
// run out, more are taken from the queue; the render thread waits for them (up to `waitUs`, which is reduced by the time
// waited) only as long as `mayWait` is set, which `visit` may change. False: they ran out before.
template<typename Visit>
static bool WalkQueuedCommands(Visit&& visit, const bool& mayWait, uint32_t& waitUs)
{
    auto& lookahead = g_lookahead;
    if (lookahead.batch != nullptr)
    {
        for (uint32_t k = lookahead.batchNext; k < lookahead.batchCount; k++)
        {
            if (visit(lookahead.batch[k]))
                return true;
        }
    }

    size_t offset = 0; // From head (which a compaction of the window moves).
    while (true)
    {
        if (lookahead.head + offset == lookahead.tail)
        {
            const uint32_t timeoutUs = mayWait ? waitUs : 0;
            const auto start = std::chrono::steady_clock::now();
            const bool more = TakeMoreRenderCommands(timeoutUs);
            if (timeoutUs != 0)
            {
                const auto elapsed = std::chrono::duration_cast<std::chrono::microseconds>(std::chrono::steady_clock::now() - start).count();
                const uint32_t waited = uint32_t(std::clamp<int64_t>(elapsed, 0, timeoutUs));
                waitUs -= waited;
                g_profilerDeadCopyWaitUs += waited;
            }

            if (!more)
                return false;

            continue;
        }

        const RenderCommand& cmd = lookahead.window[lookahead.head + offset];
        offset++;

        if (cmd.type == RenderCommandType::ExecuteCommandBatch)
        {
            const auto& args = cmd.executeCommandBatch;
            for (uint32_t k = 0; k < args.count; k++)
            {
                if (visit(args.commands[k]))
                    return true;
            }
            continue;
        }

        if (visit(cmd))
            return true;
    }
}

// What happens first to `texture`'s contents, from the draw being flushed on, in the commands the render thread
// has taken: a draw while it is in a texture slot (the draw being flushed included) or an update of it from the
// CPU (READ); a resolve into it, which rewrites every texel, or its destruction (DEAD). When the commands run
// out before either, more are taken from the queue; the render thread waits for them (up to `waitUs`, which is
// reduced by the time waited) only until it has taken a command the D3D thread may wait for.
static TextureFuture ScanTextureFuture(const GuestTexture* texture, uint32_t& waitUs)
{
    uint32_t bound = 0;
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        if (g_textures[i] == texture)
            bound |= 1u << i;
    }

    if (bound != 0)
        return TextureFuture::READ;

    bool mayWait = true;
    uint32_t visited = 0;
    auto visit = [&](const RenderCommand& cmd, TextureFuture& future)
        {
            // A bounded search: past this many commands the answer is UNKNOWN (the copy is made).
            if (++visited > DEAD_COPY_SCAN_MAX_COMMANDS)
            {
                future = TextureFuture::UNKNOWN;
                return true;
            }

            switch (cmd.type)
            {
            case RenderCommandType::SetTexture:
                if (cmd.setTexture.index < std::size(g_textures))
                {
                    if (cmd.setTexture.texture == texture)
                        bound |= 1u << cmd.setTexture.index;
                    else
                        bound &= ~(1u << cmd.setTexture.index);
                }
                break;

            case RenderCommandType::DrawPrimitive:
            case RenderCommandType::DrawIndexedPrimitive:
            case RenderCommandType::DrawPrimitiveUP:
                if (bound != 0)
                {
                    future = TextureFuture::READ;
                    return true;
                }
                break;

            case RenderCommandType::StretchRect:
                if (cmd.stretchRect.texture == texture)
                {
                    future = TextureFuture::DEAD;
                    return true;
                }
                break;

            case RenderCommandType::DestructResource:
                if (cmd.destructResource.resource == static_cast<const GuestResource*>(texture))
                {
                    future = TextureFuture::DEAD;
                    return true;
                }
                break;

            case RenderCommandType::UnlockTextureRect:
                if (cmd.unlockTextureRect.texture == texture)
                {
                    future = TextureFuture::READ;
                    return true;
                }
                break;

            default:
                break;
            }

            if (RenderThreadIsAwaited(cmd.type))
                mayWait = false;

            return false;
        };

    TextureFuture future = TextureFuture::UNKNOWN;
    if (!WalkQueuedCommands([&](const RenderCommand& cmd) { return visit(cmd, future); }, mayWait, waitUs))
        return TextureFuture::UNKNOWN;
    return future;
}

// Before `surface` is written (a draw into it or a clear): its pending resolves whose textures are dead
// (ScanTextureFuture) are dropped instead of copied. Every texel of such a texture is written again by a resolve
// into it, or the texture is destroyed, before anything can read it, so no read ever sees what the copy would
// have written; until then the texture keeps its old image, which nothing reads.
static void DropDeadPendingResolves(GuestSurface* surface, bool fullScreenDraw = false)
{
    // SwitchPostDeadCopies: only before a full-screen draw, only large ones, and always waited for: the game sends the resolve
    // that rewrites them right after such a draw.
    const bool post = g_post.deadCopies && fullScreenDraw;
    if ((!g_skipDeadCopies && !post) || surface == nullptr || surface->destinationTextures.empty())
        return;

    GuestTexture* dead[8];
    uint32_t deadCount = 0;
    for (GuestTexture* texture : surface->destinationTextures)
    {
        if (deadCount == std::size(dead))
            break;

        const uint64_t bytes = uint64_t(texture->width) * texture->height * RenderFormatSize(texture->format);
        if (!g_skipDeadCopies && bytes < POST_DEAD_COPY_MIN_BYTES)
            continue;
        uint32_t waitUs = bytes >= (post ? POST_DEAD_COPY_MIN_BYTES : DEAD_COPY_WAIT_MIN_BYTES) ? std::min(g_deadCopyWaitBudgetUs, DEAD_COPY_WAIT_MAX_US) : 0;
        const uint32_t budget = waitUs;
        const TextureFuture future = ScanTextureFuture(texture, waitUs);
        g_deadCopyWaitBudgetUs -= std::min(g_deadCopyWaitBudgetUs, budget - waitUs);

        if (future == TextureFuture::DEAD)
            dead[deadCount++] = texture;
        else if (future == TextureFuture::READ)
            g_profilerDeadCopiesRead++;
        else
            g_profilerDeadCopiesUnknown++;
    }

    for (uint32_t i = 0; i < deadCount; i++)
    {
        GuestTexture* texture = dead[i];
        FrameLogDeadCopy(surface, texture);
        g_profilerDeadCopiesSkipped++;
        texture->sourceSurface = nullptr;
        texture->pendingCarried = false;
        surface->destinationTextures.erase(texture);
    }
}
#endif

struct DeferredRenderCommands
{
#if defined(__SWITCH__)
    // [Switch] SwitchLargerCommandBatches uses all of it; without it only the first 128 (RenderCommandBatchCapacity).
    // With SwitchZeroCopyBatches, `commands` is a buffer of the pool (`batch`) instead of `storage`.
    RenderCommand storage[RENDER_COMMAND_BATCH_SIZE];
    RenderCommand* commands = storage;
    RenderCommandBatch* batch = nullptr;
    bool ring = false; // `commands` is a place in g_renderCommandRing (SwitchCommandRing).
#else
    RenderCommand commands[128];
#endif
    uint32_t count = 0;
};

static DeferredRenderCommands g_deferredRenderCommands;

#if defined(__SWITCH__)
// [Switch] SwitchRenderQueueToken: the D3D thread's batches go through a producer of their own instead of
// the queue's per-thread implicit producers, which moodycamel finds by a hash lookup of the thread on every
// enqueue. Only this thread's batches use it (FlushDeferredRenderCommands; a change of D3D thread flushes
// first), so they stay in order, also across that change.
static moodycamel::ProducerToken g_renderQueueToken(g_renderQueue);
static bool g_renderQueueTokenEnabled = false;

// [Switch] SwitchLargerCommandBatches: a batch holds up to 256 commands and goes out once it has 128 at a
// draw, instead of 128 and 64 (LocalRenderCommandQueue::submit): half the hand-overs to the render thread.
static uint32_t g_renderCommandBatchCapacity = 128;
static uint32_t g_renderCommandBatchThreshold = 64;

// [Switch] Round 9, SwitchIdleRenderThreadBatches: a batch holds up to 512 commands. While the render thread waits
// for work (g_renderThreadWaiting, set around its wait), every hand-over wakes it with a system call made on the
// D3D thread; the batch then goes out only when nearly full. While it works, at the usual 128 commands. The order
// and content of the commands are the same; only when they reach the render thread changes.
static bool g_idleRenderThreadBatches = false;
static std::atomic<bool> g_renderThreadWaiting{ false };

static uint32_t RenderCommandBatchCapacity()
{
    return g_renderCommandBatchCapacity;
}

// Commands a batch collects before it goes out at a draw (SwitchBatchSeveralDraws).
static uint32_t RenderCommandBatchThreshold()
{
    if (g_idleRenderThreadBatches && g_renderThreadWaiting.load(std::memory_order_relaxed))
        return g_renderCommandBatchCapacity - 64;

    return g_renderCommandBatchThreshold;
}
#else
static constexpr uint32_t RenderCommandBatchCapacity()
{
    return uint32_t(std::size(DeferredRenderCommands::commands));
}
#endif

static void FlushDeferredRenderCommands()
{
    auto& deferred = g_deferredRenderCommands;
    if (deferred.count != 0)
    {
#if defined(__SWITCH__)
        // SwitchCommandRing: the stretch of the ring goes to the render thread as it is.
        if (deferred.ring)
        {
            RenderCommand cmd;
            cmd.type = RenderCommandType::ExecuteCommandBatch;
            cmd.executeCommandBatch.batch = nullptr;
            cmd.executeCommandBatch.count = deferred.count;
            cmd.executeCommandBatch.end = g_renderCommandRing.Close(deferred.count);
            cmd.executeCommandBatch.commands = deferred.commands;
            if (g_renderQueueTokenEnabled)
                g_renderQueue.enqueue(g_renderQueueToken, cmd);
            else
                g_renderQueue.enqueue(cmd);

            deferred.ring = false;
            deferred.commands = deferred.storage;
            deferred.count = 0;
        }
        // SwitchZeroCopyBatches: the buffer itself goes to the render thread, the D3D thread takes the next one.
        else if (deferred.batch != nullptr)
        {
            if (RenderCommandBatch* next = g_renderCommandBatchPool.Take())
            {
                RenderCommand cmd;
                cmd.type = RenderCommandType::ExecuteCommandBatch;
                cmd.executeCommandBatch.batch = deferred.batch;
                cmd.executeCommandBatch.count = deferred.count;
                cmd.executeCommandBatch.commands = deferred.batch->commands;
                if (g_renderQueueTokenEnabled)
                    g_renderQueue.enqueue(g_renderQueueToken, cmd);
                else
                    g_renderQueue.enqueue(cmd);

                deferred.batch = next;
                deferred.commands = next->commands;
                deferred.count = 0;
            }
        }

        if (deferred.count == 0)
            ; // (Gone as it is.)
        else if (g_renderQueueTokenEnabled)
            g_renderQueue.enqueue_bulk(g_renderQueueToken, deferred.commands, deferred.count);
        else
#endif
        g_renderQueue.enqueue_bulk(deferred.commands, deferred.count);
        deferred.count = 0;
    }

#if defined(__SWITCH__)
    // Every batch asks the ring first; a buffer of the pool that is at hand stays there for when it is asked for again.
    if (!deferred.ring && g_commandRing.load(std::memory_order_relaxed))
    {
        if (RenderCommand* place = g_renderCommandRing.Place())
        {
            deferred.ring = true;
            deferred.commands = place;
            return;
        }
    }
    if (deferred.ring)
        return;
    if (deferred.batch != nullptr)
        deferred.commands = deferred.batch->commands;

    // The first buffer (or one again after the pool ran out while in the storage).
    if (g_zeroCopyBatches && deferred.batch == nullptr)
    {
        if (RenderCommandBatch* batch = g_renderCommandBatchPool.Take())
        {
            deferred.batch = batch;
            deferred.commands = batch->commands;
        }
    }
#endif
}

static bool ShouldBatchRenderCommands()
{
#if defined(__SWITCH__)
    return Config::SwitchBatchRenderCommands && IsPresentThread();
#else
    return false;
#endif
}

#if defined(__SWITCH__)
// [Switch] SwitchSkipRedundantRenderStates, SwitchSkipRedundantSamplerStates. The game sets most render and
// sampler states before every draw, mostly to the values they already have. The render thread applies each
// one as an assignment (ProcSetRenderState, ProcSetSamplerState; the same value again changes nothing) and
// nothing else changes what they set, so the D3D thread remembers the last value it sent of each and does
// not send it again. Not D3DRS_ALPHATESTENABLE, whose effect depends on the render target at the time, and
// sampler states only while the anisotropic filtering setting they were converted with stays the same. A
// state sent by another thread (the queue does not order it against this thread's) or a change of D3D
// thread makes it forget everything, so the next value of each state is sent again.
struct StateFilter
{
    uint32_t epoch = ~0u;
    uint32_t renderStates[256];
    uint64_t renderStatesKnown[4]{};
    uint32_t samplerStates[16][3];
    uint32_t samplerStatesKnown = 0;
    uint32_t anisotropicFiltering = 0;
};

static StateFilter g_stateFilter; // D3D thread only.

// Whether the filter may be used on this thread; brings it up to date. Other threads make it forget.
static bool EnterStateFilter()
{
    if (!IsPresentThread())
    {
        g_stateFilterEpoch.fetch_add(1, std::memory_order_acq_rel);
        return false;
    }

    auto& filter = g_stateFilter;
    const uint32_t epoch = g_stateFilterEpoch.load(std::memory_order_acquire);
    const uint32_t anisotropicFiltering = Config::AnisotropicFiltering;
    if (filter.epoch != epoch)
    {
        filter.epoch = epoch;
        std::fill(std::begin(filter.renderStatesKnown), std::end(filter.renderStatesKnown), 0);
        filter.samplerStatesKnown = 0;
    }

    if (filter.anisotropicFiltering != anisotropicFiltering)
    {
        filter.anisotropicFiltering = anisotropicFiltering;
        filter.samplerStatesKnown = 0;
    }

    return true;
}

// True when the render thread already has `value` for render state `type` (the command is not needed).
static bool RenderStateUnchanged(uint32_t type, uint32_t value)
{
    if (!EnterStateFilter() || type >= std::size(g_stateFilter.renderStates))
        return false;

    auto& filter = g_stateFilter;
    uint64_t& known = filter.renderStatesKnown[type / 64];
    const uint64_t bit = uint64_t(1) << (type % 64);
    if ((known & bit) != 0 && filter.renderStates[type] == value)
    {
        AddGameThreadCount(g_profilerStatesSkipped, 1);
        return true;
    }

    known |= bit;
    filter.renderStates[type] = value;
    return false;
}
#endif

// flush: the command must reach the render thread now (the caller waits for it, or it reads memory
// the game may change right after this call).
static void EnqueueRenderCommand(const RenderCommand& cmd, bool flush = false)
{
    if (ShouldBatchRenderCommands())
    {
        auto& batch = g_deferredRenderCommands;
        if (batch.count == RenderCommandBatchCapacity())
            FlushDeferredRenderCommands();

        batch.commands[batch.count++] = cmd;

        if (flush)
            FlushDeferredRenderCommands();
    }
    else
    {
        g_renderQueue.enqueue(cmd);
    }
}

#if defined(__SWITCH__)
// [Switch] SwitchCommandsInPlace: where this thread's next command goes, nullptr where it has to be built first (another thread than the D3D
// thread, or switched off). The lines that the next ones will be written to are asked for: a store that lets the batch go waits for all before it.
[[gnu::always_inline]] static inline RenderCommand* NextCommandPlace()
{
    if (!g_commandsInPlace.load(std::memory_order_relaxed) || !ShouldBatchRenderCommands())
        return nullptr;

    auto& batch = g_deferredRenderCommands;
    if (batch.count == RenderCommandBatchCapacity()) [[unlikely]]
        FlushDeferredRenderCommands();

    RenderCommand* place = batch.commands + batch.count++;
    __builtin_prefetch(place + 7, 1, 3);
    return place;
}
#endif

// A command that `fill` writes, sent without a flush. (fill sends nothing itself.)
template<typename TFill>
[[gnu::always_inline]] static inline void SendRenderCommand(TFill&& fill)
{
#if defined(__SWITCH__)
    if (RenderCommand* place = NextCommandPlace()) [[likely]]
    {
        fill(*place);
        return;
    }
#endif
    RenderCommand cmd;
    fill(cmd);
    EnqueueRenderCommand(cmd);
}

#if defined(__SWITCH__)
#include <gpu/unseen_state.inl>
#endif

template<GuestRenderState TType>
static void SetRenderState(GuestDevice* device, uint32_t value)
{
#if defined(__SWITCH__)
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::states, TType, value);
    if (TType != D3DRS_ALPHATESTENABLE && g_skipRedundantRenderStates && RenderStateUnchanged(TType, value))
        return;
#endif

    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetRenderState;
        cmd.setRenderState.type = TType;
        cmd.setRenderState.value = value;
    });
}

static void SetRenderStateUnimplemented(GuestDevice* device, uint32_t value)
{
}

static void SetAlphaTestMode(bool enable)
{
    uint32_t specConstants = 0;
    bool enableAlphaToCoverage = false;

    if (enable)
    {
        enableAlphaToCoverage = Config::TransparencyAntiAliasing && g_renderTarget != nullptr && g_renderTarget->sampleCount != RenderSampleCount::COUNT_1;

        if (enableAlphaToCoverage)
            specConstants = SPEC_CONSTANT_ALPHA_TO_COVERAGE;
        else
            specConstants = SPEC_CONSTANT_ALPHA_TEST;
    }

    specConstants |= (g_pipelineState.specConstants & ~(SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE));

    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.enableAlphaToCoverage, enableAlphaToCoverage);
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.specConstants, specConstants);
}

static RenderBlend ConvertBlendMode(uint32_t blendMode)
{
    switch (blendMode)
    {
    case D3DBLEND_ZERO:
        return RenderBlend::ZERO;
    case D3DBLEND_ONE:
        return RenderBlend::ONE;
    case D3DBLEND_SRCCOLOR:
        return RenderBlend::SRC_COLOR;
    case D3DBLEND_INVSRCCOLOR:
        return RenderBlend::INV_SRC_COLOR;
    case D3DBLEND_SRCALPHA:
        return RenderBlend::SRC_ALPHA;
    case D3DBLEND_INVSRCALPHA:
        return RenderBlend::INV_SRC_ALPHA;
    case D3DBLEND_DESTCOLOR:
        return RenderBlend::DEST_COLOR;
    case D3DBLEND_INVDESTCOLOR:
        return RenderBlend::INV_DEST_COLOR;
    case D3DBLEND_DESTALPHA:
        return RenderBlend::DEST_ALPHA;
    case D3DBLEND_INVDESTALPHA:
        return RenderBlend::INV_DEST_ALPHA;
    default:
        assert(false && "Invalid blend mode");
        return RenderBlend::ZERO;
    }
}

static RenderBlendOperation ConvertBlendOp(uint32_t blendOp)
{
    switch (blendOp)
    {
    case D3DBLENDOP_ADD:
        return RenderBlendOperation::ADD;
    case D3DBLENDOP_SUBTRACT:
        return RenderBlendOperation::SUBTRACT;
    case D3DBLENDOP_REVSUBTRACT:
        return RenderBlendOperation::REV_SUBTRACT;
    case D3DBLENDOP_MIN:
        return RenderBlendOperation::MIN;
    case D3DBLENDOP_MAX:
        return RenderBlendOperation::MAX;
    default:
        assert(false && "Unknown blend operation");
        return RenderBlendOperation::ADD;
    }
}

static void ProcSetRenderState(const RenderCommand& cmd)
{
    uint32_t value = cmd.setRenderState.value;

    switch (cmd.setRenderState.type)
    {
    case D3DRS_ZENABLE:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.zEnable, value != 0);
        g_dirtyStates.renderTargetAndDepthStencil |= g_dirtyStates.pipelineState;
        break;
    }
    case D3DRS_ZWRITEENABLE:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.zWriteEnable, value != 0);
        break;
    }
    case D3DRS_ALPHATESTENABLE:
    {
        SetAlphaTestMode(value != 0);
        break;
    }
    case D3DRS_SRCBLEND:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.srcBlend, ConvertBlendMode(value));
        break;
    }
    case D3DRS_DESTBLEND:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.destBlend, ConvertBlendMode(value));
        break;
    }
    case D3DRS_CULLMODE:
    {
        RenderCullMode cullMode;

        switch (value) {
        case D3DCULL_NONE:
        case D3DCULL_NONE_2:
            cullMode = RenderCullMode::NONE;
            break;
        case D3DCULL_CW:
            cullMode = RenderCullMode::FRONT;
            break;
        case D3DCULL_CCW:
            cullMode = RenderCullMode::BACK;
            break;
        default:
            assert(false && "Invalid cull mode");
            cullMode = RenderCullMode::NONE;
            break;
        }

        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.cullMode, cullMode);
        break;
    }
    case D3DRS_ZFUNC:
    {
        RenderComparisonFunction comparisonFunc;

        switch (value)
        {
        case D3DCMP_NEVER:
            comparisonFunc = RenderComparisonFunction::NEVER;
            break;
        case D3DCMP_LESS:
            comparisonFunc = RenderComparisonFunction::LESS;
            break;
        case D3DCMP_EQUAL:
            comparisonFunc = RenderComparisonFunction::EQUAL;
            break;
        case D3DCMP_LESSEQUAL:
            comparisonFunc = RenderComparisonFunction::LESS_EQUAL;
            break;
        case D3DCMP_GREATER:
            comparisonFunc = RenderComparisonFunction::GREATER;
            break;
        case D3DCMP_NOTEQUAL:
            comparisonFunc = RenderComparisonFunction::NOT_EQUAL;
            break;
        case D3DCMP_GREATEREQUAL:
            comparisonFunc = RenderComparisonFunction::GREATER_EQUAL;
            break;
        case D3DCMP_ALWAYS:
            comparisonFunc = RenderComparisonFunction::ALWAYS;
            break;
        default:
            assert(false && "Unknown comparison function");
            comparisonFunc = RenderComparisonFunction::NEVER;
            break;
        }

        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.zFunc, comparisonFunc);
        break;
    }
    case D3DRS_ALPHAREF:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_sharedConstants.alphaThreshold, float(value) / 256.0f);
        break;
    }
    case D3DRS_ALPHABLENDENABLE:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.alphaBlendEnable, value != 0);
        break;
    }
    case D3DRS_BLENDOP:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.blendOp, ConvertBlendOp(value));
        break;
    }
    case D3DRS_SCISSORTESTENABLE:
    {
        SetDirtyValue(g_dirtyStates.scissorRect, g_scissorTestEnable, value != 0);
        break;
    }
    case D3DRS_SLOPESCALEDEPTHBIAS:
    {
        if (g_capabilities.dynamicDepthBias)
            SetDirtyValue(g_dirtyStates.depthBias, g_slopeScaledDepthBias, *reinterpret_cast<float*>(&value));
        else 
            SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.slopeScaledDepthBias, *reinterpret_cast<float*>(&value));

        break;
    }
    case D3DRS_DEPTHBIAS:
    {
        if (g_capabilities.dynamicDepthBias)
            SetDirtyValue(g_dirtyStates.depthBias, g_depthBias, int32_t(*reinterpret_cast<float*>(&value) * (1 << 24)));
        else
            SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.depthBias, int32_t(*reinterpret_cast<float*>(&value)* (1 << 24)));

        break;
    }
    case D3DRS_SRCBLENDALPHA:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.srcBlendAlpha, ConvertBlendMode(value));
        break;
    }
    case D3DRS_DESTBLENDALPHA:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.destBlendAlpha, ConvertBlendMode(value));
        break;
    }
    case D3DRS_BLENDOPALPHA:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.blendOpAlpha, ConvertBlendOp(value));
        break;
    }
    case D3DRS_COLORWRITEENABLE:
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.colorWriteEnable, value);
        g_dirtyStates.renderTargetAndDepthStencil |= g_dirtyStates.pipelineState;
        break;
    }
    }
}

static const std::pair<GuestRenderState, PPCFunc*> g_setRenderStateFunctions[] =
{
    { D3DRS_ZENABLE, HostToGuestFunction<SetRenderState<D3DRS_ZENABLE>> },
    { D3DRS_ZWRITEENABLE, HostToGuestFunction<SetRenderState<D3DRS_ZWRITEENABLE>> },
    { D3DRS_ALPHATESTENABLE, HostToGuestFunction<SetRenderState<D3DRS_ALPHATESTENABLE>> },
    { D3DRS_SRCBLEND, HostToGuestFunction<SetRenderState<D3DRS_SRCBLEND>> },
    { D3DRS_DESTBLEND, HostToGuestFunction<SetRenderState<D3DRS_DESTBLEND>> },
    { D3DRS_CULLMODE, HostToGuestFunction<SetRenderState<D3DRS_CULLMODE>> },
    { D3DRS_ZFUNC, HostToGuestFunction<SetRenderState<D3DRS_ZFUNC>> },
    { D3DRS_ALPHAREF, HostToGuestFunction<SetRenderState<D3DRS_ALPHAREF>> },
    { D3DRS_ALPHABLENDENABLE, HostToGuestFunction<SetRenderState<D3DRS_ALPHABLENDENABLE>> },
    { D3DRS_BLENDOP, HostToGuestFunction<SetRenderState<D3DRS_BLENDOP>> },
    { D3DRS_SCISSORTESTENABLE, HostToGuestFunction<SetRenderState<D3DRS_SCISSORTESTENABLE>> },
    { D3DRS_SLOPESCALEDEPTHBIAS, HostToGuestFunction<SetRenderState<D3DRS_SLOPESCALEDEPTHBIAS>> },
    { D3DRS_DEPTHBIAS, HostToGuestFunction<SetRenderState<D3DRS_DEPTHBIAS>> },
    { D3DRS_SRCBLENDALPHA, HostToGuestFunction<SetRenderState<D3DRS_SRCBLENDALPHA>> },
    { D3DRS_DESTBLENDALPHA, HostToGuestFunction<SetRenderState<D3DRS_DESTBLENDALPHA>> },
    { D3DRS_BLENDOPALPHA, HostToGuestFunction<SetRenderState<D3DRS_BLENDOPALPHA>> },
    { D3DRS_COLORWRITEENABLE, HostToGuestFunction<SetRenderState<D3DRS_COLORWRITEENABLE>> }
};

static std::unique_ptr<RenderShader> g_copyShader;

static std::unique_ptr<RenderShader> g_copyColorShader;
static ankerl::unordered_dense::map<RenderFormat, std::unique_ptr<RenderPipeline>> g_copyColorPipelines;
static std::unique_ptr<RenderPipeline> g_copyDepthPipeline;

#if defined(__SWITCH__)
// [Switch] Round 15, SwitchSubmitTimeCopies. A resolve copy into a texture is recorded with copy_conditional_vs, which
// draws it only if a word written just before the frame is submitted says so. The render thread follows each such
// texture through the rest of the frame: its own image sampled by a draw (the texture in a slot that one of the draw's
// shaders can read: the translator's sampler masks, every slot for the port's own shaders) or updated from the CPU,
// or the frame ending first, means the copy is drawn; its image entirely rewritten first in the same frame (by
// another copy into it, which is drawn or itself never read, or by a hand-over of a surface's image) or the texture
// destroyed means nothing can read what the copy would have written, and it draws nothing. (While a resolve into the
// texture waits, its slots sample the surface, not its image.) Every barrier, layout and pass is recorded as before.
static bool g_submitTimeCopies = false;
static constexpr uint32_t CONDITIONAL_COPY_SLOTS = 256;

// [Switch] Round 15, ported from MarathonRecomp-NX: SwitchCopyKeepsVertexConstants and
// SwitchReadOnlyDepthSampling (see where each is used); and SwitchSampledSlotResolves, the translator's sampler masks
// in the lazy depth resolves.
static bool g_copyKeepsVertexConstants = false;
static bool g_sampledSlotResolves = false;
static bool g_readOnlyDepthSampling = false;
static bool g_depthReadOnly = false;               // the draw being flushed attaches its depth buffer read-only
static bool g_lastFramebufferDepthReadOnly = false; // how the framebuffer the last draw selected attaches it
static std::unique_ptr<RenderBuffer> g_conditionalCopyBuffers[NUM_FRAMES];
static uint32_t* g_conditionalCopyWords[NUM_FRAMES];
static uint64_t g_conditionalCopyAddresses[NUM_FRAMES];
static std::unique_ptr<RenderShader> g_copyConditionalShader;
static ankerl::unordered_dense::map<RenderFormat, std::unique_ptr<RenderPipeline>> g_conditionalCopyColorPipelines;
static std::unique_ptr<RenderPipeline> g_conditionalCopyDepthPipeline;

// A copy into a texture (a resolve), or into a surface (SwitchDepthRestoreAlias's copy of the aliased depth).
struct ConditionalCopy
{
    const GuestTexture* texture;
    const GuestSurface* surface;
    uint32_t slot;
    bool decided;
    bool drawn;
};

// This frame's, in recording order (the slot is the index).
static std::vector<ConditionalCopy> g_conditionalCopies;

// The texture slots a shader can sample (every slot for one of the port's own, which has no cache entry).
static uint32_t TextureSlotsRead(const GuestShader* shader)
{
    if (shader == nullptr || shader->shaderCacheEntry == nullptr)
        return 0xFFFF;

    return shader->shaderCacheEntry->textureSlotsRead & 0xFFFF;
}

// The texture's image is rewritten entirely, or the texture is destroyed: its copies of this frame not decided yet
// are never read.
static void NoteConditionalCopyRewrite(const GuestTexture* texture)
{
    for (ConditionalCopy& copy : g_conditionalCopies)
    {
        if (!copy.decided && copy.texture == texture)
        {
            copy.decided = true;
            copy.drawn = false;
        }
    }
}

// The texture's image may be read: its copies of this frame not decided yet are drawn.
static void NoteConditionalCopyRead(const GuestTexture* texture)
{
    for (ConditionalCopy& copy : g_conditionalCopies)
    {
        if (!copy.decided && copy.texture == texture)
        {
            copy.decided = true;
            copy.drawn = true;
        }
    }
}

// Before a draw (its resolves and hand-overs done): the followed textures whose own image is in a slot that one of
// its shaders can read.
static void NoteConditionalCopyReads()
{
    const uint32_t slots = TextureSlotsRead(g_pipelineState.vertexShader) | TextureSlotsRead(g_pipelineState.pixelShader);
    for (ConditionalCopy& copy : g_conditionalCopies)
    {
        if (copy.decided || copy.texture == nullptr || copy.texture->sourceSurface != nullptr)
            continue;

        for (uint32_t i = 0; i < std::size(g_textures); i++)
        {
            if ((slots & (1u << i)) != 0 && g_textures[i] == copy.texture)
            {
                copy.decided = true;
                copy.drawn = true;
                break;
            }
        }
    }
}

static bool CanCopyConditionally(const GuestTexture* texture)
{
    return g_submitTimeCopies && texture->patchedTexture == nullptr && texture->recreatedCubeMapTexture == nullptr &&
        g_conditionalCopies.size() < CONDITIONAL_COPY_SLOTS;
}

// The word of a copy into `texture` (drawn unless decided otherwise at submit).
static uint32_t BeginConditionalCopy(const GuestTexture* texture)
{
    const uint32_t slot = uint32_t(g_conditionalCopies.size());
    g_conditionalCopyWords[g_frame][slot] = 1;
    g_conditionalCopies.push_back({ texture, nullptr, slot, false, true });
    return slot;
}

// The same for a copy into a depth surface (SwitchDepthRestoreAlias): drawn if anything uses the surface before a
// depth clear (which rewrites every pixel) or its destruction in the same frame.
static uint32_t BeginConditionalSurfaceCopy(const GuestSurface* surface)
{
    const uint32_t slot = uint32_t(g_conditionalCopies.size());
    g_conditionalCopyWords[g_frame][slot] = 1;
    g_conditionalCopies.push_back({ nullptr, surface, slot, false, true });
    return slot;
}

static void NoteConditionalSurfaceUse(const GuestSurface* surface)
{
    if (surface == nullptr)
        return;

    for (ConditionalCopy& copy : g_conditionalCopies)
    {
        if (!copy.decided && copy.surface == surface)
        {
            copy.decided = true;
            copy.drawn = true;
        }
    }
}

static void NoteConditionalSurfaceRewrite(const GuestSurface* surface)
{
    if (surface == nullptr)
        return;

    for (ConditionalCopy& copy : g_conditionalCopies)
    {
        if (!copy.decided && copy.surface == surface)
        {
            copy.decided = true;
            copy.drawn = false;
        }
    }
}

// [Switch] Round 15, SwitchDepthRestoreAlias (see TryDepthRestoreAlias): the depth buffer a restore draw would have
// filled with another depth buffer's values, standing for that buffer until the two would differ.
struct DepthAlias
{
    GuestSurface* target = nullptr;
    GuestSurface* source = nullptr;
};

static bool g_depthRestoreAlias = false;
static DepthAlias g_depthAlias;
static void MaterializeDepthAlias(bool conditional);

// The constants of a copy whose word is at 'slot' (copy_conditional_vs), before its draw.
static void PushConditionalCopyConstants(RenderCommandList* commandList, uint32_t descriptorIndex, uint32_t slot)
{
    // The frame's words are the vertex shader's first uniform buffer, and the next draw's constants are bound again.
    const uint32_t constants[] = { descriptorIndex, slot };
    commandList->setGraphicsPushConstants(0, constants, 0, sizeof(constants));
    plume::Deko3DBindUniform(commandList, 0, g_conditionalCopyAddresses[g_frame], CONDITIONAL_COPY_SLOTS * sizeof(uint32_t));
    g_constantsUboBinding.boundSet = nullptr;
}

static RenderPipeline* ConditionalCopyPipeline(RenderFormat format)
{
    if (format == RenderFormat::D32_FLOAT)
        return g_conditionalCopyDepthPipeline.get();

    auto& pipeline = g_conditionalCopyColorPipelines[format];
    if (pipeline == nullptr)
    {
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_pipelineLayout.get();
        desc.vertexShader = g_copyConditionalShader.get();
        desc.pixelShader = g_copyColorShader.get();
        desc.renderTargetFormat[0] = format;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        desc.renderTargetCount = 1;
        pipeline = g_device->createGraphicsPipeline(desc);
    }

    return pipeline.get();
}

// Just before the frame is submitted: each copy's word (a copy still followed at the end of the frame is drawn).
static void FinishConditionalCopies()
{
    if (g_conditionalCopies.empty())
        return;

    uint32_t* words = g_conditionalCopyWords[g_frame];
    for (const ConditionalCopy& copy : g_conditionalCopies)
    {
        const bool drawn = !copy.decided || copy.drawn;
        words[copy.slot] = drawn ? 1 : 0;
        if (drawn)
            g_profilerSubmitCopiesKept++;
        else
            g_profilerSubmitCopiesDropped++;
    }

    g_conditionalCopies.clear();
}
#endif

static std::unique_ptr<RenderShader> g_resolveMsaaColorShaders[3];
static ankerl::unordered_dense::map<RenderFormat, std::array<std::unique_ptr<RenderPipeline>, 3>> g_resolveMsaaColorPipelines;
static std::unique_ptr<RenderPipeline> g_resolveMsaaDepthPipelines[3];

enum
{
    GAUSSIAN_BLUR_3X3,
    GAUSSIAN_BLUR_5X5,
    GAUSSIAN_BLUR_7X7,
    GAUSSIAN_BLUR_9X9,
    GAUSSIAN_BLUR_COUNT
};

static std::unique_ptr<GuestShader> g_gaussianBlurShaders[GAUSSIAN_BLUR_COUNT];

static std::unique_ptr<GuestShader> g_csdFilterShader;
static GuestShader* g_csdShader;

static std::unique_ptr<GuestShader> g_enhancedMotionBlurShader;

#if defined(__SWITCH__)
// The game's full-screen pixel shaders that the port has a cheaper one for (shader/deko3d/post_*), each with its switch
// (PostSwitches) and a second form that claims more registers (SwitchPostRegisters). Bound in the game's one's place by
// ProcSetPixelShader; the same inputs, constants and target. One that could not be made stays null: the game's own is drawn.
struct PostCode
{
    const unsigned char* data = nullptr;
    size_t size = 0;
};

struct PostShader
{
    XXH64_hash_t hash;
    bool PostSwitches::* on;
    PostCode code[2];
    std::unique_ptr<GuestShader> shader[2];
};

#define POST_CODE(NAME) PostCode{ g_##NAME, sizeof(g_##NAME) }

// The first line whose switch is on counts.
static PostShader g_postShaders[] = {
    // Motion blur.
    { 0x6B9732B4CD7E7740, &PostSwitches::motionBlur, { POST_CODE(post_motion_blur_ps), POST_CODE(post_motion_blur_regs_ps) } },
    { 0x6B9732B4CD7E7740, &PostSwitches::motionBlurUnseen, { POST_CODE(post_motion_blur_unseen_ps) } },
    { 0x6B9732B4CD7E7740, &PostSwitches::lean, { POST_CODE(post_motion_blur_every_ps) } },
    // Downsampling: the bright parts, the luminance's steps, the depth of field's half-size picture.
    { 0x3016DA5F348C87A7, &PostSwitches::downsample96, { POST_CODE(post_downsample_96_ps) } },
    { 0x3016DA5F348C87A7, &PostSwitches::downsample48, { POST_CODE(post_downsample_48_ps) } },
    { 0x3016DA5F348C87A7, &PostSwitches::downsample24, { POST_CODE(post_downsample_24_ps) } },
    // Depth of field: how blurred a pixel is, and the mix, each with and without a mark for the sky.
    { 0xC20BFEE4B086F5EF, &PostSwitches::shortFocus, { POST_CODE(post_dof_alpha_sky_short_ps) } },
    { 0x6B812461EA74928D, &PostSwitches::shortFocus, { POST_CODE(post_dof_alpha_short_ps) } },
    { 0xC20BFEE4B086F5EF, &PostSwitches::lean, { POST_CODE(post_dof_alpha_sky_ps) } },
    { 0x6B812461EA74928D, &PostSwitches::lean, { POST_CODE(post_dof_alpha_ps) } },
    { 0x65325B9C7DA3DB04, &PostSwitches::dofMix, { POST_CODE(post_dof_mix_sky_ps) } },
    { 0xFB79F59782376846, &PostSwitches::dofMix, { POST_CODE(post_dof_mix_ps) } },
    { 0x65325B9C7DA3DB04, &PostSwitches::mixFocus, { POST_CODE(post_dof_mix_sky_focus_ps) } },
    { 0xFB79F59782376846, &PostSwitches::mixFocus, { POST_CODE(post_dof_mix_focus_ps) } },
    // Light shafts: three to five passes of eight reads a pixel.
    { 0x66578F29004F8FD0, &PostSwitches::lightShafts, { POST_CODE(post_light_shaft_ps), POST_CODE(post_light_shaft_regs_ps) } },
    // The glare's blurs, 12 and 15 reads: only the form with more registers.
    { 0x9FA5AACB5B14A226, &PostSwitches::registers, { {}, POST_CODE(post_star_12_regs_ps) } },
    { 0x50700665A5F55DFE, &PostSwitches::registers, { {}, POST_CODE(post_star_15_regs_ps) } },
};

static std::unique_ptr<GuestShader> CreatePostShader(const PostCode& code, bool neverDiscards)
{
    if (code.data == nullptr)
        return nullptr;

    auto shader = g_device->createShader(code.data, code.size, "main", RenderShaderFormat::DEKO3D);
    if (shader == nullptr)
    {
        fprintf(stderr, "[post] a shader could not be made: the game's own is drawn\n");
        return nullptr;
    }

    auto guestShader = std::make_unique<GuestShader>(ResourceType::PixelShader);
    guestShader->shader = std::move(shader);
    guestShader->neverDiscards = neverDiscards;
    return guestShader;
}

// SwitchPostMergeGlow: the depth of field's two "how blurred" shaders with the glow in their colour (GlowWaitsForNextDraw).
struct GlowShader
{
    XXH64_hash_t depthOfField;
    PostCode code[2]; // The second for SwitchPostShortFocus.
    std::unique_ptr<GuestShader> shader[2];
};

static GlowShader g_glowShaders[] = {
    { 0xC20BFEE4B086F5EF, { POST_CODE(post_glow_dof_sky_ps), POST_CODE(post_glow_dof_sky_short_ps) } },
    { 0x6B812461EA74928D, { POST_CODE(post_glow_dof_ps), POST_CODE(post_glow_dof_short_ps) } },
};

static GuestShader* GlowShaderFor(XXH64_hash_t depthOfField)
{
    for (const auto& glow : g_glowShaders)
    {
        if (glow.depthOfField == depthOfField)
            return g_post.shortFocus && glow.shader[1] != nullptr ? glow.shader[1].get() : glow.shader[0].get();
    }
    return nullptr;
}

static void CreatePostShaders()
{
    for (auto& glow : g_glowShaders)
    {
        for (size_t i = 0; i < std::size(glow.shader); i++)
            glow.shader[i] = CreatePostShader(glow.code[i], true);
    }

    for (auto& post : g_postShaders)
    {
        for (size_t i = 0; i < std::size(post.shader); i++)
            post.shader[i] = CreatePostShader(post.code[i], true);
    }
}

// The shader drawn in the place of the game's one, null for the game's own. A form with more registers that does not exist
// is the plain form.
static GuestShader* PostShaderFor(XXH64_hash_t hash)
{
    for (const auto& post : g_postShaders)
    {
        if (post.hash != hash || !(g_post.*post.on))
            continue;
        if (g_post.registers && post.shader[1] != nullptr)
            return post.shader[1].get();
        if (post.shader[0] != nullptr)
            return post.shader[0].get();
    }
    return nullptr;
}

// The game's shader that `shader` is, or that it is drawn in the place of; 0 for one of the port's own.
static XXH64_hash_t GameShaderHash(const GuestShader* shader)
{
    if (shader == nullptr)
        return 0;
    if (shader->shaderCacheEntry != nullptr)
        return shader->shaderCacheEntry->hash;
    for (const auto& post : g_postShaders)
    {
        if (shader == post.shader[0].get() || shader == post.shader[1].get())
            return post.hash;
    }
    return 0;
}
#endif

#if defined(__SWITCH__)

#define CREATE_SHADER(NAME) \
    g_device->createShader(g_##NAME##_deko3d, sizeof(g_##NAME##_deko3d), "main", RenderShaderFormat::DEKO3D)

// [deko3d] A sampler word is the upper part of a texture handle; the shaders put the texture's index under it.
static constexpr uint32_t SAMPLER_WORD_SHIFT = deko3d_port::SAMPLER_SHIFT;

#else

#define CREATE_SHADER(NAME) \
    g_device->createShader(g_##NAME##_dxil, sizeof(g_##NAME##_dxil), "main", RenderShaderFormat::DXIL)

static constexpr uint32_t SAMPLER_WORD_SHIFT = 0;

#endif

static constexpr size_t TEXTURE_DESCRIPTOR_SIZE = 65536;

// The heap size the descriptor set layouts are created with.
static uint32_t g_textureDescriptorCount = TEXTURE_DESCRIPTOR_SIZE;

#if defined(__SWITCH__)
// [Switch] SwitchCompactTextureHeap: 16,384 entries. The table is written every frame a texture comes or goes; play
// sessions used fewer than 2,048 descriptors. A texture that finds the heap full gets the null 2D
// descriptor (logged once), so it would render black.
static constexpr uint32_t TEXTURE_DESCRIPTOR_COMPACT_SIZE = 16384;

// Set once the null descriptors exist; later writes to their indices (a texture that found the heap
// full) are dropped instead of replacing them.
static bool g_nullTextureDescriptorsWritten;
#endif

// Size of the texture written to each texture descriptor. Every view the renderer creates starts at
// mip 0, so this is exactly what GetDimensions() returns for that descriptor in a shader. All
// descriptor writes go through SetTextureDescriptor so the table cannot go stale; entries are
// written before the descriptor index is handed to the render thread.
static float g_textureDescriptorSizes[TEXTURE_DESCRIPTOR_SIZE][2];

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// Whether the 2D view of each texture descriptor has a single mip level and power-of-two sides: point
// fetches half a texel (or one texel) apart then land on exactly the texels one gather returns, since
// the offsets divided by the size are exact. 0 mip levels = not known, never gathered.
static bool g_textureDescriptorGatherable[TEXTURE_DESCRIPTOR_SIZE];
#endif

template<typename TDescriptorSet>
static void SetTextureDescriptor(TDescriptorSet& descriptorSet, uint32_t descriptorIndex, const RenderTexture* texture,
    uint32_t width, uint32_t height, RenderTextureLayout layout, const RenderTextureView* textureView = nullptr, uint32_t mipLevels = 0)
{
#if defined(__SWITCH__)
    if (descriptorIndex < TEXTURE_DESCRIPTOR_NULL_COUNT && g_nullTextureDescriptorsWritten)
        return;
#endif

    if (descriptorIndex < TEXTURE_DESCRIPTOR_SIZE)
    {
        g_textureDescriptorSizes[descriptorIndex][0] = float(width);
        g_textureDescriptorSizes[descriptorIndex][1] = float(height);
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
        g_textureDescriptorGatherable[descriptorIndex] = mipLevels == 1 && width != 0 && height != 0 &&
            (width & (width - 1)) == 0 && (height & (height - 1)) == 0;
#endif
    }

    descriptorSet->setTexture(descriptorIndex, texture, layout, textureView);
}
static constexpr size_t SAMPLER_DESCRIPTOR_SIZE = 1024;

static std::unique_ptr<GuestTexture> g_imFontTexture;
static std::unique_ptr<RenderPipelineLayout> g_imPipelineLayout;
static GuestShader* g_moviePixelShader; // (ScreenShaderInit.)

static std::unique_ptr<RenderPipeline> g_imPipeline;
static std::unique_ptr<RenderPipeline> g_imAdditivePipeline;

static void CreateImGuiPipelines(std::unique_ptr<RenderPipeline>& blended, std::unique_ptr<RenderPipeline>& additive, bool interfaceLayer);

template<typename T>
static void ExecuteCopyCommandList(const T& function)
{
    std::lock_guard lock(g_copyMutex);

    g_copyCommandList->begin();
    function();
    g_copyCommandList->end();
    g_copyQueue->executeCommandLists(g_copyCommandList.get(), g_copyCommandFence.get());
    g_copyQueue->waitForCommandFence(g_copyCommandFence.get());
}

static constexpr uint32_t PITCH_ALIGNMENT = 0x100;
static constexpr uint32_t PLACEMENT_ALIGNMENT = 0x200;

struct ImGuiPushConstants
{
    ImVec2 boundsMin{};
    ImVec2 boundsMax{};
    ImU32 gradientTopLeft{};
    ImU32 gradientTopRight{};
    ImU32 gradientBottomRight{};
    ImU32 gradientBottomLeft{};
    uint32_t shaderModifier{};
    uint32_t texture2DDescriptorIndex{};
    ImVec2 displaySize{};
    ImVec2 inverseDisplaySize{};
    ImVec2 origin{ 0.0f, 0.0f };
    ImVec2 scale{ 1.0f, 1.0f };
    ImVec2 proceduralOrigin{ 0.0f, 0.0f };
    float outline{};
#if defined(__SWITCH__)
    uint32_t textureIndex{}; // texture2DDescriptorIndex without the font's flag.
#endif
};

extern ImFontBuilderIO g_fontBuilderIO;

static void CreateImGuiPipelines(std::unique_ptr<RenderPipeline>& blended, std::unique_ptr<RenderPipeline>& additive, bool interfaceLayer)
{
    auto vertexShader = CREATE_SHADER(imgui_vs);
    auto pixelShader = CREATE_SHADER(imgui_ps);

    RenderInputElement inputElements[3];
    inputElements[0] = RenderInputElement("POSITION", 0, 0, RenderFormat::R32G32_FLOAT, 0, offsetof(ImDrawVert, pos));
    inputElements[1] = RenderInputElement("TEXCOORD", 0, 1, RenderFormat::R32G32_FLOAT, 0, offsetof(ImDrawVert, uv));
    inputElements[2] = RenderInputElement("COLOR", 0, 2, RenderFormat::R8G8B8A8_UNORM, 0, offsetof(ImDrawVert, col));

    RenderInputSlot inputSlot(0, sizeof(ImDrawVert));

    RenderGraphicsPipelineDesc pipelineDesc;
    pipelineDesc.pipelineLayout = g_imPipelineLayout.get();
    pipelineDesc.vertexShader = vertexShader.get();
    pipelineDesc.pixelShader = pixelShader.get();
    pipelineDesc.renderTargetFormat[0] = BACKBUFFER_FORMAT;
    pipelineDesc.renderTargetBlend[0] = RenderBlendDesc::AlphaBlend();
    pipelineDesc.renderTargetCount = 1;
    pipelineDesc.inputElements = inputElements;
    pipelineDesc.inputElementsCount = std::size(inputElements);
    pipelineDesc.inputSlots = &inputSlot;
    pipelineDesc.inputSlotsCount = 1;

    // SwitchLsfgSceneOnly: the same colours, and in the alpha what is left of what is below.
    auto& blend = pipelineDesc.renderTargetBlend[0];
    if (interfaceLayer)
    {
        blend.srcBlendAlpha = RenderBlend::ZERO;
        blend.dstBlendAlpha = RenderBlend::INV_SRC_ALPHA;
        blend.blendOpAlpha = RenderBlendOperation::ADD;
    }
    blended = g_device->createGraphicsPipeline(pipelineDesc);

    blend.dstBlend = RenderBlend::ONE;
    if (interfaceLayer)
        blend.dstBlendAlpha = RenderBlend::ONE;
    additive = g_device->createGraphicsPipeline(pipelineDesc);
}

static void CreateImGuiBackend()
{
    ImGuiIO& io = ImGui::GetIO();
    io.IniFilename = nullptr;
    io.BackendFlags |= ImGuiBackendFlags_RendererHasVtxOffset;
    io.ConfigFlags |= ImGuiConfigFlags_NoMouseCursorChange;

#ifdef ENABLE_IM_FONT_ATLAS_SNAPSHOT
    IM_DELETE(io.Fonts);
    io.Fonts = ImFontAtlasSnapshot::Load();
#else
    io.Fonts->AddFontDefault();
    ImFontAtlasSnapshot::GenerateGlyphRanges();
#endif

    InitImGuiUtils();
    AchievementMenu::Init();
    AchievementOverlay::Init();
    ButtonGuide::Init();
    MessageWindow::Init();
    OptionsMenu::Init();
    InstallerWizard::Init();

    ImGui_ImplSDL2_InitForOther(GameWindow::s_pWindow);

#ifdef ENABLE_IM_FONT_ATLAS_SNAPSHOT
    g_imFontTexture = LoadTexture(
        decompressZstd(g_im_font_atlas_texture, g_im_font_atlas_texture_uncompressed_size).get(), g_im_font_atlas_texture_uncompressed_size);
#else
    io.Fonts->FontBuilderIO = &g_fontBuilderIO;
    io.Fonts->Build();

    g_imFontTexture = std::make_unique<GuestTexture>(ResourceType::Texture);

    uint8_t* pixels;
    int width, height;
    io.Fonts->GetTexDataAsRGBA32(&pixels, &width, &height);

    RenderTextureDesc textureDesc;
    textureDesc.dimension = RenderTextureDimension::TEXTURE_2D;
    textureDesc.width = width;
    textureDesc.height = height;
    textureDesc.depth = 1;
    textureDesc.mipLevels = 1;
    textureDesc.arraySize = 1;
    textureDesc.format = RenderFormat::R8G8B8A8_UNORM;

    g_imFontTexture->textureHolder = g_device->createTexture(textureDesc);
    g_imFontTexture->texture = g_imFontTexture->textureHolder.get();

    uint32_t rowPitch = (width * 4 + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
    uint32_t slicePitch = (rowPitch * height + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);
    auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(slicePitch));
    uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

    if (rowPitch == (width * 4))
    {
        memcpy(mappedMemory, pixels, slicePitch);
    }
    else
    {
        for (size_t i = 0; i < height; i++)
        {
            memcpy(mappedMemory, pixels, width * 4);
            pixels += width * 4;
            mappedMemory += rowPitch;
        }
    }

    uploadBuffer->unmap();

    ExecuteCopyCommandList([&]
        {
            g_copyCommandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(g_imFontTexture->texture, RenderTextureLayout::COPY_DEST));

            g_copyCommandList->copyTextureRegion(
                RenderTextureCopyLocation::Subresource(g_imFontTexture->texture, 0),
                RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), RenderFormat::R8G8B8A8_UNORM, width, height, 1, rowPitch / 4, 0));
        });

    g_imFontTexture->layout = RenderTextureLayout::COPY_DEST;

    RenderTextureViewDesc textureViewDesc;
    textureViewDesc.format = textureDesc.format;
    textureViewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
    textureViewDesc.mipLevels = 1;
    g_imFontTexture->textureView = g_imFontTexture->texture->createTextureView(textureViewDesc);

    g_imFontTexture->descriptorIndex = g_textureDescriptorAllocator.allocate();
    SetTextureDescriptor(g_textureDescriptorSet, g_imFontTexture->descriptorIndex, g_imFontTexture->texture, width, height, RenderTextureLayout::SHADER_READ, g_imFontTexture->textureView.get());
#endif

    io.Fonts->SetTexID(g_imFontTexture.get());

    RenderPipelineLayoutBuilder pipelineLayoutBuilder;
    pipelineLayoutBuilder.begin(false, true);

    RenderDescriptorSetBuilder descriptorSetBuilder;
    descriptorSetBuilder.begin();
    descriptorSetBuilder.addTexture(0, g_textureDescriptorCount);
    descriptorSetBuilder.end(true, g_textureDescriptorCount);
    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);

    descriptorSetBuilder.begin();
    descriptorSetBuilder.addSampler(0, SAMPLER_DESCRIPTOR_SIZE);
    descriptorSetBuilder.end(true, SAMPLER_DESCRIPTOR_SIZE);
    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);

    pipelineLayoutBuilder.addPushConstant(0, 2, sizeof(ImGuiPushConstants), RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);

    pipelineLayoutBuilder.end();
    g_imPipelineLayout = pipelineLayoutBuilder.create(g_device.get());

    CreateImGuiPipelines(g_imPipeline, g_imAdditivePipeline, false);

#ifndef ENABLE_IM_FONT_ATLAS_SNAPSHOT
    ImFontAtlasSnapshot snapshot;
    snapshot.Snap();

    FILE* file = fopen("im_font_atlas.bin", "wb");
    if (file)
    {
        fwrite(snapshot.data.data(), 1, snapshot.data.size(), file);
        fclose(file);
    }

    ddspp::Header header;
    ddspp::HeaderDXT10 headerDX10;
    ddspp::encode_header(ddspp::R8G8B8A8_UNORM, width, height, 1, ddspp::Texture2D, 1, 1, header, headerDX10);

    file = fopen("im_font_atlas.dds", "wb");
    if (file)
    {
        fwrite(&ddspp::DDS_MAGIC, 4, 1, file);
        fwrite(&header, sizeof(header), 1, file);
        fwrite(&headerDX10, sizeof(headerDX10), 1, file);
        fwrite(pixels, 4, width * height, file);
        fclose(file);
    }
#endif
}

// The brightness pass, which takes the intermediary texture into the swap chain's image (gamma_correction_ps).
struct GammaPassConstants
{
    float gammaR;
    float gammaG;
    float gammaB;
    uint32_t textureDescriptorIndex;

    int32_t viewportOffsetX;
    int32_t viewportOffsetY;
    int32_t viewportWidth;
    int32_t viewportHeight;
};

static GammaPassConstants GammaConstantsFor(bool xboxColorCorrection, float brightness, uint32_t viewportWidth, uint32_t viewportHeight)
{
    GammaPassConstants constants;
    if (xboxColorCorrection)
    {
        constants.gammaR = 1.2f;
        constants.gammaG = 1.17f;
        constants.gammaB = 0.98f;
    }
    else
    {
        constants.gammaR = 1.0f;
        constants.gammaG = 1.0f;
        constants.gammaB = 1.0f;
    }

    float offset = (brightness - 0.5f) * 1.2f;

    constants.gammaR = 1.0f / std::clamp(constants.gammaR + offset, 0.1f, 4.0f);
    constants.gammaG = 1.0f / std::clamp(constants.gammaG + offset, 0.1f, 4.0f);
    constants.gammaB = 1.0f / std::clamp(constants.gammaB + offset, 0.1f, 4.0f);
    constants.textureDescriptorIndex = g_intermediaryBackBufferTextureDescriptorIndex;

    constants.viewportOffsetX = (int32_t(g_swapChain->getWidth()) - int32_t(viewportWidth)) / 2;
    constants.viewportOffsetY = (int32_t(g_swapChain->getHeight()) - int32_t(viewportHeight)) / 2;
    constants.viewportWidth = viewportWidth;
    constants.viewportHeight = viewportHeight;
    return constants;
}

#if defined(__SWITCH__)
#include <gpu/frame_generation.inl>
#endif

// What the frame's last picture goes into (the swap chain is valid): the swap chain's image, or the frame generation's in its place.
static RenderTexture* OutputTexture()
{
#if defined(__SWITCH__)
    if (g_frameGeneration.frame)
        return g_frameGeneration.textures[g_frameGeneration.turn].get();
#endif
    return g_swapChain->getTexture(g_backBufferIndex);
}

static void CheckSwapChain()
{
#if defined(__SWITCH__)
    if (!FrameGenerationBeforeSwapChain())
#endif
    g_swapChain->setVsyncEnabled(Config::VSync);
    g_swapChainValid &= !g_swapChain->needsResize();

    if (!g_swapChainValid)
    {
        Video::WaitForGPU();
        g_backBuffer->framebuffers.clear();
#if defined(__SWITCH__)
        LastCopyForgetSwapImages();
#endif
        g_swapChainValid = g_swapChain->resize();
        g_needsResize = g_swapChainValid;
    }

#if defined(__SWITCH__)
    if (g_swapChainValid && !FrameGenerationTakesFrame())
#else
    if (g_swapChainValid)
#endif
    {
        g_swapChainAcquireProfiler.Begin();
        g_swapChainValid = g_swapChain->acquireTexture(g_acquireSemaphores[g_frame].get(), &g_backBufferIndex);
        g_swapChainAcquireProfiler.End();
    }

    if (g_needsResize)
        Video::ComputeViewportDimensions();

    g_backBuffer->width = Video::s_viewportWidth;
    g_backBuffer->height = Video::s_viewportHeight;
}

#if defined(__SWITCH__)
// While a frame is being recorded, before textures of our own that the frames before may still use go. (Not
// Video::WaitForGPU. The last use of this frame's own list was over before it began.)
static void WaitForEarlierFrames()
{
    for (uint32_t i = 0; i < NUM_FRAMES; i++)
    {
        if (i != g_frame && g_commandListStates[i])
        {
            g_queue->waitForCommandFence(g_commandFences[i].get());
            g_commandListStates[i] = false;
        }
    }
}

// SwitchFsr3 (deko3d_fsr3.h). While a frame is recorded: the camera its scene is drawn with, out of the draws' own constants
// (NoteTemporalDraw), and the velocity map its motion blur read. DrawFsr3 takes them where the finished scene is copied into the
// back buffer. The scene of a frame is shifted by a part of a pixel only when the frame before it was drawn that way: the
// picture never shakes without the pass that makes it stand.
struct TemporalScene
{
    bool live = false; // This frame's draws are looked at.
    bool jittered = false; // They are shifted.
    bool shifted = false; // The viewport set last is.
    bool ran = false; // The upscaler drew this frame.
    bool hasTextures = false;
    float jitter[2]{};
    deko3d_port::fsr3::SceneCamera camera;
    deko3d_port::fsr3::History history;
    GuestTexture* velocity = nullptr;
};
static TemporalScene g_temporal;

static void BeginTemporalFrame()
{
    auto& t = g_temporal;
    const bool ran = t.ran;
    if (t.shifted)
        g_dirtyStates.viewport = true;
    t.live = g_post.fsr3;
    t.jittered = t.shifted = t.ran = false;
    t.jitter[0] = t.jitter[1] = 0.0f;
    t.velocity = nullptr;
    t.camera.Clear();

    if (!t.live)
    {
        t.history.ok = false;
        if (t.hasTextures)
        {
            WaitForEarlierFrames();
            deko3d_port::fsr3::Drop();
            t.hasTextures = false;
        }
        return;
    }

    t.jittered = ran && t.history.ok;
    if (t.jittered)
    {
        const auto jitter = deko3d_port::fsr3::Jitter(t.history.index++, deko3d_port::fsr3::JitterPhases(Video::SceneWidth(), Video::s_viewportWidth));
        t.jitter[0] = jitter[0];
        t.jitter[1] = jitter[1];
    }
}
#endif

static void BeginCommandList()
{
    g_renderTarget = g_backBuffer;
    g_depthStencil = nullptr;
    g_framebuffer = nullptr;

    g_pipelineState.renderTargetFormat = BACKBUFFER_FORMAT;
    g_pipelineState.depthStencilFormat = RenderFormat::UNKNOWN;

    if (g_swapChainValid)
    {
        uint32_t width = Video::s_viewportWidth;
        uint32_t height = Video::s_viewportHeight;

        bool usingIntermediaryTexture = (width != g_swapChain->getWidth()) || (height != g_swapChain->getHeight()) ||
            Config::XboxColorCorrection || (abs(Config::Brightness - 0.5f) > 0.001f);
#if defined(__SWITCH__)
        usingIntermediaryTexture |= Config::SwitchFrameDumpEvery > 0;
#endif
#if defined(__SWITCH__)
        g_cmaa2OnWholePicture = Config::SwitchCmaa2 == 2;
        ReadPostSwitches();
        g_sceneCopyIsFiltered = g_post.antiAliasing != EPostAntiAliasing::Off || g_post.fsr3 || g_cmaa2OnWholePicture;
        g_sceneCopyDue = g_sceneCopyIsFiltered || g_post.upscaler != EUpscaler::Bilinear;
        BeginTemporalFrame();
        usingIntermediaryTexture |= g_cmaa2OnWholePicture;
#endif

        if (usingIntermediaryTexture)
        {
            if (g_intermediaryBackBufferTextureWidth != width ||
                g_intermediaryBackBufferTextureHeight != height)
            {
                if (g_intermediaryBackBufferTextureDescriptorIndex == NULL)
                    g_intermediaryBackBufferTextureDescriptorIndex = g_textureDescriptorAllocator.allocate();

                Video::WaitForGPU(); // Fine to wait for GPU, this'll only happen during resize.

                g_intermediaryBackBufferTexture = g_device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, BACKBUFFER_FORMAT, RenderTextureFlag::RENDER_TARGET));
                SetTextureDescriptor(g_textureDescriptorSet, g_intermediaryBackBufferTextureDescriptorIndex, g_intermediaryBackBufferTexture.get(), width, height, RenderTextureLayout::SHADER_READ);

                g_intermediaryBackBufferTextureWidth = width;
                g_intermediaryBackBufferTextureHeight = height;

                g_backBuffer->framebuffers.clear();
#if defined(__SWITCH__)
                deko3d_port::smooth::ForgetTargets();
#endif
            }

            g_backBuffer->texture = g_intermediaryBackBufferTexture.get();
        }
        else
        {
            g_backBuffer->texture = OutputTexture();
        }
    }
    else
    {
        g_backBuffer->texture = g_backBuffer->textureHolder.get();
    }

    g_backBuffer->layout = RenderTextureLayout::UNKNOWN;
#if defined(__SWITCH__)
    SceneOnlyBeginFrame();
#endif

    for (size_t i = 0; i < 16; i++)
    {
        g_sharedConstants.texture2DIndices[i] = TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D;
        g_sharedConstants.textureSizes[i][0] = 1.0f;
        g_sharedConstants.textureSizes[i][1] = 1.0f;
        g_sharedConstants.texture3DIndices[i] = TEXTURE_DESCRIPTOR_NULL_TEXTURE_3D;
        g_sharedConstants.textureCubeIndices[i] = TEXTURE_DESCRIPTOR_NULL_TEXTURE_CUBE;
    }
    std::fill_n(g_sharedConstants.halfTexel, 2, 0.5f);
    g_sharedConstants.gatherableSlots = 0;

    memset(g_textures, 0, sizeof(g_textures));

    if (Config::GITextureFiltering == EGITextureFiltering::Bicubic)
        g_pipelineState.specConstants |= SPEC_CONSTANT_BICUBIC_GI_FILTER;
    else
        g_pipelineState.specConstants &= ~SPEC_CONSTANT_BICUBIC_GI_FILTER;

    auto& commandList = g_commandLists[g_frame];

#if defined(__SWITCH__)
    GpuPhaseBeforeList();
    PrepassBeginFrame();
    HalfLayersBeginFrame();
    LastCopyBeginFrame();
#endif
    commandList->begin();
    commandList->resetQueryPool(g_queryPools[g_frame].get(), 0, NUM_QUERIES);
    commandList->writeTimestamp(g_queryPools[g_frame].get(), 0);
#if defined(__SWITCH__)
    PassProfilerBeginFrame();
#endif
    commandList->setGraphicsPipelineLayout(g_pipelineLayout.get());
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 1);
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 2);
    commandList->setGraphicsDescriptorSet(g_samplerDescriptorSet.get(), 3);

    g_readyForCommands = true;
    g_readyForCommands.notify_one();
}

template<typename T>
static void ApplyLowEndDefault(ConfigDef<T> &configDef, T newDefault, bool &changed)
{
    if (configDef.IsDefaultValue() && !configDef.IsLoadedFromConfig)
    {
        configDef = newDefault;
        changed = true;
    }
    
    configDef.DefaultValue = newDefault;
}

static void ApplyLowEndDefaults()
{
    bool changed = false;

#if defined(__SWITCH__)
    // SwitchPostAntiAliasing (CMAA2) smooths the finished scene: MSAA under it would be paid for on top. A config.toml that names one keeps it.
    ApplyLowEndDefault(Config::AntiAliasing, EAntiAliasing::None, changed);
#else
    ApplyLowEndDefault(Config::AntiAliasing, EAntiAliasing::MSAA2x, changed);
#endif
    ApplyLowEndDefault(Config::ShadowResolution, EShadowResolution::Original, changed);
    ApplyLowEndDefault(Config::TransparencyAntiAliasing, false, changed);
    ApplyLowEndDefault(Config::GITextureFiltering, EGITextureFiltering::Bilinear, changed);

    if (changed) 
    {
        Config::Save();
    }
}

bool Video::CreateHostDevice(const char *sdlVideoDriver)
{
#if defined(__SWITCH__)
    // Before the first render command: the batches' producer must not change while commands are queued.
    g_renderQueueTokenEnabled = Config::SwitchRenderQueueToken;
    g_idleRenderThreadBatches = Config::SwitchLargerCommandBatches && Config::SwitchIdleRenderThreadBatches;
    g_renderCommandBatchCapacity = g_idleRenderThreadBatches ? RENDER_COMMAND_BATCH_SIZE : Config::SwitchLargerCommandBatches ? 256 : 128;
    g_renderCommandBatchThreshold = Config::SwitchLargerCommandBatches ? 128 : 64;
    g_zeroCopyBatches = Config::SwitchZeroCopyBatches;
#endif

    for (uint32_t i = 0; i < 16; i++)
        g_inputSlots[i].index = i;

    IMGUI_CHECKVERSION();
    ImGui::CreateContext();
    ImPlot::CreateContext();

    GameWindow::Init(sdlVideoDriver);

#ifdef UNLEASHED_RECOMP_D3D12
    // Wrap the device creation in __try/__except to survive from driver crashes.
    __try
#endif
    {
#if defined(__SWITCH__)
        g_interface = deko3d_port::CreateInterface(GetUserPath());
#else
        g_interface = CreateD3D12Interface();
#endif
        if (g_interface != nullptr)
            g_device = g_interface->createDevice(Config::GraphicsDevice);

        if (g_device != nullptr)
        {
            const RenderDeviceDescription &deviceDescription = g_device->getDescription();

#ifdef UNLEASHED_RECOMP_D3D12
            // Hardware resolve seems to be completely bugged on Intel D3D12 drivers.
            g_hardwareResolve = (deviceDescription.vendor != RenderDeviceVendor::INTEL);
            g_hardwareDepthResolve = (deviceDescription.vendor != RenderDeviceVendor::INTEL);
#endif
            // Enable triangle strip workaround if we are on AMD, as there is a bug where
            // restart indices cause triangles to be culled incorrectly. Converting them to degenerate triangles fixes it.
            g_triangleStripWorkaround = (deviceDescription.vendor == RenderDeviceVendor::AMD);
        }
    }
#ifdef UNLEASHED_RECOMP_D3D12
    __except (EXCEPTION_EXECUTE_HANDLER)
    {
        return false;
    }
#endif

    if (g_device == nullptr)
    {
        return false;
    }

    g_capabilities = g_device->getCapabilities();

    LoadEmbeddedResources();

    constexpr uint64_t LowEndMemoryLimit = 2048ULL * 1024ULL * 1024ULL;
    RenderDeviceDescription deviceDescription = g_device->getDescription();
    bool lowEndType = deviceDescription.type != RenderDeviceType::UNKNOWN && deviceDescription.type != RenderDeviceType::DISCRETE;
    bool lowEndMemory = deviceDescription.dedicatedVideoMemory < LowEndMemoryLimit;
    bool lowEndUMA = deviceDescription.type == RenderDeviceType::UNKNOWN && g_capabilities.uma;
    if (lowEndType || lowEndMemory || lowEndUMA)
    {
        // Switch to low end defaults if a non-discrete GPU was detected or a low amount of VRAM was detected.
        // Checking for UMA on D3D12 seems to be a reliable way to detect integrated GPUs.
        ApplyLowEndDefaults();
    }

    const RenderSampleCounts colourSampleCount = g_device->getSampleCountsSupported(RenderFormat::R16G16B16A16_FLOAT);
    const RenderSampleCounts depthSampleCount  = g_device->getSampleCountsSupported(RenderFormat::D32_FLOAT);
    const RenderSampleCounts commonSampleCount = colourSampleCount & depthSampleCount;

    // Disable specific MSAA levels if they are not supported.
    if ((commonSampleCount & RenderSampleCount::COUNT_2) == 0)
        Config::AntiAliasing.InaccessibleValues.emplace(EAntiAliasing::MSAA2x);
    if ((commonSampleCount & RenderSampleCount::COUNT_4) == 0)
        Config::AntiAliasing.InaccessibleValues.emplace(EAntiAliasing::MSAA4x);
    if ((commonSampleCount & RenderSampleCount::COUNT_8) == 0)
        Config::AntiAliasing.InaccessibleValues.emplace(EAntiAliasing::MSAA8x);

    // Set Anti-Aliasing to nearest supported level.
    Config::AntiAliasing.SnapToNearestAccessibleValue(false);

    g_queue = g_device->createCommandQueue(RenderCommandListType::DIRECT);

    for (auto& commandList : g_commandLists)
        commandList = g_queue->createCommandList();

    for (auto& commandFence : g_commandFences)
        commandFence = g_device->createCommandFence();

    for (auto& queryPool : g_queryPools)
        queryPool = g_device->createQueryPool(NUM_QUERIES);

#if defined(__SWITCH__)
    os::switch_stall_watch::SetStateReporter(ReportRendererState);

    g_sceneScale = deko3d_port::scene_scale::Effective(Config::SwitchSceneScale);
    g_drawProfilerEnabled = Config::SwitchGpuDrawProfiler;
    // The slow-frame report (round 13) needs the pass timestamps: it turns the pass profiler on by itself.
    g_gpuSlowFrameMs = double(std::max<int32_t>(0, Config::SwitchGpuSlowFrameMs));
    g_passProfilerEnabled = Config::SwitchGpuPassProfiler || g_drawProfilerEnabled || g_gpuSlowFrameMs > 0.0;
    if (g_passProfilerEnabled)
    {
        std::istringstream phases(Config::SwitchDeko3DGpuPhases);
        for (std::string phase; phases >> phase;)
            g_gpuPhases.push_back(phase);
        g_gpuPhaseChange = !g_gpuPhases.empty();

        for (auto& frame : g_passProfilerFrames)
        {
            frame.queries = g_device->createQueryPool(PASS_PROFILER_MAX_PASSES + 1);
            if (Config::SwitchGpuPixelCounters)
            {
                frame.pixelQueries = g_device->createQueryPool((PASS_PROFILER_MAX_PASSES + 1) * PIXEL_COUNTERS);
                if (g_drawProfilerEnabled)
                    frame.drawPixelQueries = g_device->createQueryPool(DRAW_PROFILER_POOL_SIZE * DRAW_PROFILER_MAX_POOLS * PIXEL_COUNTERS);
            }

            if (g_drawProfilerEnabled)
            {
                for (auto& pool : frame.drawQueries)
                    pool = g_device->createQueryPool(DRAW_PROFILER_POOL_SIZE);
            }
        }

        if (g_drawProfilerEnabled)
            fprintf(stderr, "GPU pass and draw profiler on: per-pass and per-draw GPU times every 300 frames.\n");
        else
            fprintf(stderr, "GPU pass profiler on: per-pass GPU times every 300 frames.\n");
    }
#endif

    g_copyQueue = g_device->createCommandQueue(RenderCommandListType::COPY);
    g_copyCommandList = g_copyQueue->createCommandList();
    g_copyCommandFence = g_device->createCommandFence();

    // Auto is three as well: with two, a frame that is a little late waits for a whole further refresh, and the game's
    // tick (with the sound engine locked to it) drops to half.
    const uint32_t bufferCount = Config::TripleBuffering == ETripleBuffering::Off ? 2 : 3;

#if defined(__SWITCH__)
    g_swapChain = g_queue->createSwapChain(RenderSwapChainDesc(GameWindow::s_renderWindow, BACKBUFFER_FORMAT, bufferCount, false, Config::MaxFrameLatency));
#else
    g_swapChain = g_queue->createSwapChain(GameWindow::s_renderWindow, bufferCount, BACKBUFFER_FORMAT, Config::MaxFrameLatency);
#endif
    g_swapChain->setVsyncEnabled(Config::VSync);
    g_swapChainValid = !g_swapChain->needsResize();

    for (auto& acquireSemaphore : g_acquireSemaphores)
        acquireSemaphore = g_device->createCommandSemaphore();
    
    for (auto& renderSemaphore : g_renderSemaphores)
        renderSemaphore = g_device->createCommandSemaphore();

    RenderPipelineLayoutBuilder pipelineLayoutBuilder;
    pipelineLayoutBuilder.begin(false, true);
    
#if defined(__SWITCH__)
    if (Config::SwitchCompactTextureHeap)
    {
        g_textureDescriptorCount = TEXTURE_DESCRIPTOR_COMPACT_SIZE;
        g_textureDescriptorAllocator.limit = TEXTURE_DESCRIPTOR_COMPACT_SIZE;
    }
#endif

    RenderDescriptorSetBuilder descriptorSetBuilder;
    descriptorSetBuilder.begin();
    descriptorSetBuilder.addTexture(0, g_textureDescriptorCount);
    descriptorSetBuilder.end(true, g_textureDescriptorCount);

    g_textureDescriptorSet = descriptorSetBuilder.create(g_device.get());
    
    for (size_t i = 0; i < TEXTURE_DESCRIPTOR_NULL_COUNT; i++)
    {
        auto& texture = g_blankTextures[i];
        auto& textureView = g_blankTextureViews[i];

        RenderTextureDesc desc;
        desc.width = 1;
        desc.height = 1;
        desc.depth = 1;
        desc.mipLevels = 1;
        desc.format = RenderFormat::R8_UNORM;

        RenderTextureViewDesc viewDesc;
        viewDesc.format = desc.format;
        viewDesc.componentMapping = RenderComponentMapping(RenderSwizzle::ZERO, RenderSwizzle::ZERO, RenderSwizzle::ZERO, RenderSwizzle::ZERO);
        viewDesc.mipLevels = 1;

        switch (i)
        {
        case TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D:
            desc.dimension = RenderTextureDimension::TEXTURE_2D;
            desc.arraySize = 1;
            viewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
            break;

        case TEXTURE_DESCRIPTOR_NULL_TEXTURE_3D:
            desc.dimension = RenderTextureDimension::TEXTURE_3D;
            desc.arraySize = 1;
            viewDesc.dimension = RenderTextureViewDimension::TEXTURE_3D;
            break;

        case TEXTURE_DESCRIPTOR_NULL_TEXTURE_CUBE:
            desc.dimension = RenderTextureDimension::TEXTURE_2D;
            desc.arraySize = 6;
            desc.flags = RenderTextureFlag::CUBE;
            viewDesc.dimension = RenderTextureViewDimension::TEXTURE_CUBE;
            break;

        default:
            assert(false && "Unknown null descriptor dimension");
            break;
        }

        texture = g_device->createTexture(desc);
        textureView = texture->createTextureView(viewDesc);

        SetTextureDescriptor(g_textureDescriptorSet, uint32_t(i), texture.get(), 1, 1, RenderTextureLayout::SHADER_READ, textureView.get());
    }

#if defined(__SWITCH__)
    g_nullTextureDescriptorsWritten = true;
#endif

    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);
    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);
    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);
    
    descriptorSetBuilder.begin();
    descriptorSetBuilder.addSampler(0, SAMPLER_DESCRIPTOR_SIZE);
    descriptorSetBuilder.end(true, SAMPLER_DESCRIPTOR_SIZE);
    
    g_samplerDescriptorSet = descriptorSetBuilder.create(g_device.get());
    auto& [descriptorIndex, sampler] = g_samplerStates[XXH3_64bits(&g_samplerDescs[0], sizeof(RenderSamplerDesc))];
    descriptorIndex = 1;
    sampler = g_device->createSampler(g_samplerDescs[0]);
    g_samplerDescriptorSet->setSampler(0, sampler.get());

    pipelineLayoutBuilder.addDescriptorSet(descriptorSetBuilder);

#if defined(__SWITCH__) && defined(SPEC_CONSTANT_TEXTURE_SIZE)
    g_textureSizeSpecBits = 0;
    if (Config::SwitchTextureSizeConstants)
        g_textureSizeSpecBits |= SPEC_CONSTANT_TEXTURE_SIZE;
    if (Config::SwitchVerifyTextureSizes)
        g_textureSizeSpecBits |= SPEC_CONSTANT_TEXTURE_SIZE_VERIFY;
#endif

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    g_shadowGatherSpecBits = 0;
    if (Config::SwitchShadowGather || Config::SwitchVerifyShadowGather)
        g_shadowGatherSpecBits |= SPEC_CONSTANT_SHADOW_GATHER;
    if (Config::SwitchVerifyShadowGather)
        g_shadowGatherSpecBits |= SPEC_CONSTANT_SHADOW_GATHER_VERIFY;

    g_bonesSpecialization = Config::SwitchBonesSpecialization;
    g_trimPixelOutputs = Config::SwitchTrimPixelOutputs;
    g_trimVertexOutputs = Config::SwitchTrimVertexOutputs;
#endif
#if defined(__SWITCH__)
    g_streamingBuffers = Config::SwitchStreamingBuffers;
    g_lazyResolves = Config::SwitchLazyResolves;
    g_resolveHandOver = Config::SwitchResolveHandOver;
    g_keepResolvesPending = Config::SwitchKeepResolvesPending;
    g_skipUnusedPixelConstants = Config::SwitchSkipUnusedPixelConstants;
    g_coverageHandOver = Config::SwitchCoverageHandOver;
    g_trimConstantUploads = Config::SwitchTrimConstantUploads;
    g_alphaTestEarlyOutBit = (Config::SwitchAlphaTestEarlyOut) ? SPEC_CONSTANT_ALPHA_TEST_EARLY_OUT : 0;
    g_sparseConstantCopies = Config::SwitchSparseConstantCopies;
    g_batchSeveralDraws = Config::SwitchBatchSeveralDraws;
    g_shadowGatherSpecialization = Config::SwitchShadowGatherSpecialization;
    g_darkLights = g_deko3d && Config::SwitchDeko3DDarkLights;
    g_eagerSampleTransitions = Config::SwitchEagerSampleTransitions;
    g_singleCopyTriangle = Config::SwitchSingleCopyTriangle;
    g_exactCoverage = g_coverageHandOver && Config::SwitchExactCoverage;
    g_skipOverwrittenClears = Config::SwitchSkipOverwrittenClears;
    g_skipNoOpDraws = Config::SwitchSkipNoOpDraws;
    g_skipRestoreDraws = Config::SwitchSkipRestoreDraws;
    g_frameLogEnabled = Config::SwitchFrameLog;
    // Never with the gather verification: its point fetches must not move into the early-out branch.
    g_alphaTestSinkBit = (Config::SwitchAlphaTestSink && !Config::SwitchVerifyShadowGather) ? SPEC_CONSTANT_ALPHA_TEST_SINK : 0;
    g_alphaTestQuadSinkBit = (g_alphaTestSinkBit != 0 && Config::SwitchAlphaTestQuadSink) ? SPEC_CONSTANT_ALPHA_TEST_QUAD_SINK : 0;
    g_skipTransparentPixels = Config::SwitchSkipTransparentPixels;
    g_skipRedundantRenderStates = Config::SwitchSkipRedundantRenderStates;
    g_skipRedundantSamplerStates = Config::SwitchSkipRedundantSamplerStates;
    g_pipelineLookupCache = Config::SwitchPipelineLookupCache;
    g_samplerCache = Config::SwitchSamplerCache;
    g_skipDeadCopies = Config::SwitchSkipDeadCopies;
    g_submitTimeCopies = Config::SwitchSubmitTimeCopies;
    g_sampledSlotResolves = Config::SwitchSampledSlotResolves;
    g_readOnlyDepthSampling = Config::SwitchReadOnlyDepthSampling;
    g_depthRestoreAlias = Config::SwitchDepthRestoreAlias;
    g_presentOnRenderThread = Config::SwitchPresentOnRenderThread;
    g_presentWithoutRecordWait = g_presentOnRenderThread && Config::SwitchPresentWithoutRecordWait;
    g_presentTailWaitFix = Config::SwitchPresentTailWaitFix;
    g_perResourceLockWait = Config::SwitchPerResourceLockWait;
    g_carryClears = g_skipOverwrittenClears && Config::SwitchCarryClears;
    g_deferDepthClears = Config::SwitchSkipOverwrittenDepthClears;
    g_eagerDepthTransitions = Config::SwitchEagerDepthTransitions;
    SceneReadConfig();
    g_hostThreadCoresReady.store(true, std::memory_order_release);
#endif
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    g_precompileBonesVariants = g_bonesSpecialization && Config::SwitchPrecompileBonesVariants;
#endif

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    g_copyKeepsVertexConstants = Config::SwitchCopyKeepsVertexConstants;
    fprintf(stderr, "Switch round 15 GPU: resolve copies decided at submit %s, copies keep the vertex constants %s, "
        "lazy depth resolves by sampled slots %s, read-only depth sampling %s, depth restores aliased %s\n",
        g_submitTimeCopies ? "on" : "off", g_copyKeepsVertexConstants ? "on" : "off",
        g_sampledSlotResolves ? "on" : "off", g_readOnlyDepthSampling ? "on" : "off", g_depthRestoreAlias ? "on" : "off");

#if defined(__SWITCH__)
    // One line per run saying which renderer changes were active, for comparing runs.
    fprintf(stderr, "Switch renderer: deko3d; texture sizes from constants %s%s, "
        "depth-only draws without pixel shader %s, shader cache %s, batched render commands %s, "
        "unread vertex outputs trimmed %s\n",
#if defined(SPEC_CONSTANT_TEXTURE_SIZE)
        (g_textureSizeSpecBits & SPEC_CONSTANT_TEXTURE_SIZE) ? "on" : "off",
        (g_textureSizeSpecBits & SPEC_CONSTANT_TEXTURE_SIZE_VERIFY) ? " (verify mode)" : "",
#else
        "n/a", "",
#endif
        Config::SwitchDepthOnlyWithoutPixelShader ? "on" : "off",
        Config::SwitchPipelineCache ? "on" : "off",
        Config::SwitchBatchRenderCommands ? "on" : "off",
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
        g_trimVertexOutputs ? "on" : "off");

    fprintf(stderr, "Switch shaders: shadow filters as gathers %s%s, skinning specialized per pipeline %s, "
        "unused colour channels trimmed %s, streaming vertex/index buffers %s\n",
        (g_shadowGatherSpecBits & SPEC_CONSTANT_SHADOW_GATHER) ? "on" : "off",
        (g_shadowGatherSpecBits & SPEC_CONSTANT_SHADOW_GATHER_VERIFY) ? " (verify mode)" : "",
        g_bonesSpecialization ? "on" : "off",
        g_trimPixelOutputs ? "on" : "off",
        g_streamingBuffers ? "on" : "off");

    fprintf(stderr, "Switch resolves: lazy %s, hand-over at clears %s, kept pending over present %s, hand-over at draws %s; "
        "unused pixel constants skipped %s, skinning variants built while loading %s, pipeline cache saved during play %s\n",
        g_lazyResolves ? "on" : "off", g_resolveHandOver ? "on" : "off", g_keepResolvesPending ? "on" : "off",
        g_coverageHandOver ? "on" : "off",
        g_skipUnusedPixelConstants ? "on" : "off", g_precompileBonesVariants ? "on" : "off",
        Config::SwitchPipelineCacheSaveDuringPlay ? "on" : "off");

    fprintf(stderr, "Switch round 5: constant uploads trimmed to the registers shaders read %s, "
        "alpha-tested pixels skip the math they would discard %s, CPU sampler %s\n",
        g_trimConstantUploads ? "on" : "off", g_alphaTestEarlyOutBit != 0 ? "on" : "off",
        Config::SwitchCpuProfiler ? "on" : "off");

    fprintf(stderr, "Switch round 6: sparse constant copies %s, render commands handed over every few draws %s, "
        "known-gatherable shadow pipelines %s, early texture transitions %s, relaxed guest atomics %s, "
        "thread cores from the game's hints %s\n",
        g_sparseConstantCopies ? "on" : "off", g_batchSeveralDraws ? "on" : "off",
        g_shadowGatherSpecialization ? "on" : "off", g_eagerSampleTransitions ? "on" : "off",
        Config::SwitchRelaxedAtomics ? "on" : "off", Config::SwitchThreadIdealCores ? "on" : "off");

    fprintf(stderr, "Switch round 7 GPU: one copy triangle %s, exact full-screen hand-overs %s, overwritten clears skipped %s, "
        "no-op draws skipped %s, alpha-test sinking %s (also early-outs for late alpha), transparent pixels skipped %s\n",
        g_singleCopyTriangle ? "on" : "off", g_exactCoverage ? "on" : "off", g_skipOverwrittenClears ? "on" : "off",
        g_skipNoOpDraws ? "on" : "off", g_alphaTestSinkBit != 0 ? "on" : "off", g_skipTransparentPixels ? "on" : "off");
    fprintf(stderr, "Switch round 7 CPU: guest code %s; redundant render states skipped %s, redundant sampler states skipped %s, "
        "larger command batches %s, render queue token %s, native RTTI %s, native shader constants %s, UI modifier cache %s, "
        "host thread cores %s, pipeline lookup cache %s, sampler cache %s\n",
#ifdef UNLEASHED_RECOMP_CLASSIC_CODEGEN
        "classic (volatile memory, all callee saves, FPSCR per block, no hot section)",
#else
        "round 7 (loop barriers, dead callee saves dropped, FPSCR across labels, hot functions grouped)",
#endif
        g_skipRedundantRenderStates ? "on" : "off", g_skipRedundantSamplerStates ? "on" : "off",
        Config::SwitchLargerCommandBatches ? "on" : "off", Config::SwitchRenderQueueToken ? "on" : "off",
        Config::SwitchNativeRtti ? "on" : "off", Config::SwitchNativeShaderConstants ? "on" : "off",
        Config::SwitchModifierCache ? "on" : "off", Config::SwitchHostThreadCores ? "on" : "off",
        g_pipelineLookupCache ? "on" : "off", g_samplerCache ? "on" : "off");
    fprintf(stderr, "Switch round 8: alpha-test quad sinking %s, restore draws skipped %s, native LZX decompression %s%s, "
        "fast critical sections %s, fast events %s, zero-copy command batches %s, frame log %s, stall watchdog %.1f s\n",
        g_alphaTestQuadSinkBit != 0 ? "on" : "off", g_skipRestoreDraws ? "on" : "off",
        Config::SwitchNativeDecompress ? "on" : "off", Config::SwitchVerifyNativeDecompress ? " (verified against the game's)" : "",
        Config::SwitchFastCriticalSections ? "on" : "off", Config::SwitchFastEvents ? "on" : "off",
        g_zeroCopyBatches ? "on" : "off", g_frameLogEnabled ? "on" : "off", double(Config::SwitchStallWatchSeconds));
    fprintf(stderr, "Switch round 9 GPU: dead resolve copies skipped %s, clears carried to their pass %s, overwritten depth clears "
        "skipped %s, early depth transitions %s\n",
        g_skipDeadCopies ? "on" : "off", g_carryClears ? "on" : "off", g_deferDepthClears ? "on" : "off",
        g_eagerDepthTransitions ? "on" : "off");
    fprintf(stderr, "Switch round 9 CPU: present on the render thread %s, larger batches while the render thread waits %s, "
        "render thread priority 0x%X, guest spin locks spin before sleeping %s\n",
        g_presentOnRenderThread ? "on" : "off", g_idleRenderThreadBatches ? "on" : "off",
        uint32_t(Config::SwitchRenderThreadPriority), Config::SwitchGuestSpinBeforeSleep ? "on" : "off");
    fprintf(stderr, "Switch round 11 CPU: present without the record wait %s; native message dispatch %s%s, exact type "
        "comparisons %s; native map find %s, quaternion decoder %s, bone palette %s, layer mask test %s%s; mixer reverb %s, "
        "mix kernels %s, voice kernels %s%s; fast LZX %s, shader cache saved after compiles %s, native "
        "find file %s, native file sizes %s (code generation: see the build id)\n",
        g_presentWithoutRecordWait ? "on" : "off", Config::SwitchNativeMessageDispatch ? "on" : "off",
        Config::SwitchVerifyMessageDispatch ? " (verified)" : "", Config::SwitchExactTypeInfoSet ? "on" : "off",
        Config::SwitchNativeMapFind ? "on" : "off", Config::SwitchNativeQuatDecode ? "on" : "off",
        Config::SwitchNativeBonePalette ? "on" : "off", Config::SwitchNativeLayerMaskTest ? "on" : "off",
        Config::SwitchVerifyNativeHotFunctions ? " (verified)" : "", Config::SwitchNativeReverb ? "on" : "off",
        Config::SwitchNativeMixKernels ? "on" : "off", Config::SwitchNativeVoiceKernels ? "on" : "off",
        Config::SwitchVerifyNativeAudio ? " (verified)" : "", Config::SwitchFastNativeDecompress ? "on" : "off",
        Config::SwitchPipelineCacheSaveAfterCompiles ? "on" : "off",
        Config::SwitchNativeFindFile ? "on" : "off", Config::SwitchNativeFileHandles ? "on" : "off");
    fprintf(stderr, "Switch round 14 CPU: targeted dispatcher wakeups %s, semaphore releases wake one %s, UI modifier "
        "index %s (code generation: see the build id)\n",
        Config::SwitchTargetedDispatcherWakeups ? "on" : "off", Config::SwitchSemaphoreWakeOne ? "on" : "off",
        Config::SwitchModifierIndex ? "on" : "off");
#else
        "n/a");
#endif
#endif

    g_constantsUboSetBuilder.begin();
    g_constantsUboSetBuilder.addConstantBufferDynamic(0);
    g_constantsUboSetBuilder.addConstantBufferDynamic(1);
    g_constantsUboSetBuilder.addConstantBufferDynamic(2);
    g_constantsUboSetBuilder.end();

    // Set 4, after the three texture sets and the sampler set.
    pipelineLayoutBuilder.addDescriptorSet(g_constantsUboSetBuilder);
#endif

#if defined(__SWITCH__)
    // [deko3d] 32 bytes: the gamma pass's constants are pushed themselves (gamma_correction_ps.hlsl).
    pipelineLayoutBuilder.addPushConstant(0, 4, 32, RenderShaderStageFlag::VERTEX | RenderShaderStageFlag::PIXEL);
#else
    pipelineLayoutBuilder.addRootDescriptor(0, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
    pipelineLayoutBuilder.addRootDescriptor(1, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
    pipelineLayoutBuilder.addRootDescriptor(2, 4, RenderRootDescriptorType::CONSTANT_BUFFER);
    pipelineLayoutBuilder.addPushConstant(3, 4, 4, RenderShaderStageFlag::PIXEL); // For copy/resolve shaders.
#endif
    pipelineLayoutBuilder.end();
    
    g_pipelineLayout = pipelineLayoutBuilder.create(g_device.get());

    g_copyShader = CREATE_SHADER(copy_vs);
    g_copyColorShader = CREATE_SHADER(copy_color_ps);
    auto copyDepthShader = CREATE_SHADER(copy_depth_ps);

    RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = g_pipelineLayout.get();
    desc.vertexShader = g_copyShader.get();
    desc.pixelShader = copyDepthShader.get();
    desc.depthFunction = RenderComparisonFunction::ALWAYS;
    desc.depthEnabled = true;
    desc.depthWriteEnabled = true;
    desc.depthTargetFormat = RenderFormat::D32_FLOAT;
    g_copyDepthPipeline = g_device->createGraphicsPipeline(desc);

#if defined(__SWITCH__)
    // (Also SwitchDepthRestoreAlias's copies, decided at submit the same way.)
    if (g_submitTimeCopies || g_depthRestoreAlias)
    {
        g_copyConditionalShader = CREATE_SHADER(copy_conditional_vs);
        desc.vertexShader = g_copyConditionalShader.get();
        g_conditionalCopyDepthPipeline = g_device->createGraphicsPipeline(desc);

        for (uint32_t i = 0; i < NUM_FRAMES; i++)
        {
            g_conditionalCopyBuffers[i] = g_device->createBuffer(RenderBufferDesc::UploadBuffer(CONDITIONAL_COPY_SLOTS * sizeof(uint32_t),
                RenderBufferFlag::CONSTANT));
            g_conditionalCopyWords[i] = reinterpret_cast<uint32_t*>(g_conditionalCopyBuffers[i]->map());
            g_conditionalCopyAddresses[i] = g_conditionalCopyBuffers[i]->getDeviceAddress();
            std::fill_n(g_conditionalCopyWords[i], CONDITIONAL_COPY_SLOTS, 1u);
        }

        g_conditionalCopies.reserve(CONDITIONAL_COPY_SLOTS);
    }
#endif

    g_resolveMsaaColorShaders[0] = CREATE_SHADER(resolve_msaa_color_2x);
    g_resolveMsaaColorShaders[1] = CREATE_SHADER(resolve_msaa_color_4x);
    g_resolveMsaaColorShaders[2] = CREATE_SHADER(resolve_msaa_color_8x);

    for (size_t i = 0; i < std::size(g_resolveMsaaDepthPipelines); i++)
    {
        std::unique_ptr<RenderShader> pixelShader;
        switch (i)
        {
        case 0:
            pixelShader = CREATE_SHADER(resolve_msaa_depth_2x);
            break;
        case 1:
            pixelShader = CREATE_SHADER(resolve_msaa_depth_4x);
            break;
        case 2:
            pixelShader = CREATE_SHADER(resolve_msaa_depth_8x);
            break;
        }

        desc = {};
        desc.pipelineLayout = g_pipelineLayout.get();
        desc.vertexShader = g_copyShader.get();
        desc.pixelShader = pixelShader.get();
        desc.depthFunction = RenderComparisonFunction::ALWAYS;
        desc.depthEnabled = true;
        desc.depthWriteEnabled = true;
        desc.depthTargetFormat = RenderFormat::D32_FLOAT;
        g_resolveMsaaDepthPipelines[i] = g_device->createGraphicsPipeline(desc);
    }

    for (auto& shader : g_gaussianBlurShaders)
        shader = std::make_unique<GuestShader>(ResourceType::PixelShader);

    g_gaussianBlurShaders[GAUSSIAN_BLUR_3X3]->shader = CREATE_SHADER(gaussian_blur_3x3);
    g_gaussianBlurShaders[GAUSSIAN_BLUR_5X5]->shader = CREATE_SHADER(gaussian_blur_5x5);
    g_gaussianBlurShaders[GAUSSIAN_BLUR_7X7]->shader = CREATE_SHADER(gaussian_blur_7x7);
    g_gaussianBlurShaders[GAUSSIAN_BLUR_9X9]->shader = CREATE_SHADER(gaussian_blur_9x9);
    for (auto& shader : g_gaussianBlurShaders)
        shader->neverDiscards = true;

    g_csdFilterShader = std::make_unique<GuestShader>(ResourceType::PixelShader);
    g_csdFilterShader->shader = CREATE_SHADER(csd_filter_ps);

    g_enhancedMotionBlurShader = std::make_unique<GuestShader>(ResourceType::PixelShader);
    g_enhancedMotionBlurShader->shader = CREATE_SHADER(enhanced_motion_blur_ps);
    g_enhancedMotionBlurShader->neverDiscards = true;
#if defined(__SWITCH__)
    CreatePostShaders();
#endif

    CreateImGuiBackend();

    auto gammaCorrectionShader = CREATE_SHADER(gamma_correction_ps);

    desc = {};
    desc.pipelineLayout = g_pipelineLayout.get();
    desc.vertexShader = g_copyShader.get();
    desc.pixelShader = gammaCorrectionShader.get();
    desc.renderTargetFormat[0] = BACKBUFFER_FORMAT;
    desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
    desc.renderTargetCount = 1;
    g_gammaCorrectionPipeline = g_device->createGraphicsPipeline(desc);
#if defined(__SWITCH__)
    plume::Deko3DSetTestVertexShader(g_gammaCorrectionPipeline.get()); // The phase smallvs (copy_vs: no input, the vertex's number alone).
#endif

    // NOTE: We initially allocate this on host memory to make the installer work, even if the 4 GB memory allocation fails.
    g_backBufferHolder = std::make_unique<GuestSurface>(ResourceType::RenderTarget);

    g_backBuffer = g_backBufferHolder.get();
    g_backBuffer->width = 1280;
    g_backBuffer->height = 720;
    g_backBuffer->format = BACKBUFFER_FORMAT;
    g_backBuffer->textureHolder = g_device->createTexture(RenderTextureDesc::Texture2D(1, 1, 1, BACKBUFFER_FORMAT, RenderTextureFlag::RENDER_TARGET));

    Video::ComputeViewportDimensions();
    CheckSwapChain();
    BeginCommandList();

    RenderTextureBarrier blankTextureBarriers[TEXTURE_DESCRIPTOR_NULL_COUNT];
    for (size_t i = 0; i < TEXTURE_DESCRIPTOR_NULL_COUNT; i++)
        blankTextureBarriers[i] = RenderTextureBarrier(g_blankTextures[i].get(), RenderTextureLayout::SHADER_READ);

    g_commandLists[g_frame]->barriers(RenderBarrierStage::NONE, blankTextureBarriers, std::size(blankTextureBarriers));

    return true;
}

static uint32_t g_waitForGPUCount = 0;

void Video::WaitForGPU()
{
    g_waitForGPUCount++;

    // Wait for all queued frames to finish.
    for (size_t i = 0; i < NUM_FRAMES; i++)
    {
        if (g_commandListStates[i])
        {
            g_queue->waitForCommandFence(g_commandFences[i].get());
            g_commandListStates[i] = false;
        }
    }

    // Execute an empty command list and wait for it to end to guarantee that any remaining presentation has finished.
    g_commandLists[0]->begin();
    g_commandLists[0]->end();
    g_queue->executeCommandLists(g_commandLists[0].get(), g_commandFences[0].get());
    g_queue->waitForCommandFence(g_commandFences[0].get());
}

static uint32_t CreateDevice(uint32_t a1, uint32_t a2, uint32_t a3, uint32_t a4, uint32_t a5, be<uint32_t>* a6)
{
    g_xdbfTextureCache = std::unordered_map<uint16_t, GuestTexture *>();

    for (auto &achievement : g_xdbfWrapper.GetAchievements(XDBF_LANGUAGE_ENGLISH))
    {
        // huh?
        if (!achievement.pImageBuffer || !achievement.ImageBufferSize)
            continue;

        g_xdbfTextureCache[achievement.ID] =
            LoadTexture((uint8_t *)achievement.pImageBuffer, achievement.ImageBufferSize).release();
    }

    // Move backbuffer to guest memory.
    assert(!g_memory.IsInMemoryRange(g_backBuffer) && g_backBufferHolder != nullptr);
    g_backBuffer = g_userHeap.AllocPhysical<GuestSurface>(std::move(*g_backBufferHolder));

    // Check for stale reference. BeginCommandList() gets called before CreateDevice() which is where the assignment happens.
    if (g_renderTarget == g_backBufferHolder.get()) g_renderTarget = g_backBuffer;
    if (g_depthStencil == g_backBufferHolder.get()) g_depthStencil = g_backBuffer;

    // Free the host backbuffer.
    g_backBufferHolder = nullptr;

    auto device = g_userHeap.AllocPhysical<GuestDevice>();
    memset(device, 0, sizeof(*device));

    // Append render state functions to the end of guest function table.
    uint32_t functionOffset = PPC_CODE_BASE + PPC_CODE_SIZE;
    g_memory.InsertFunction(functionOffset, HostToGuestFunction<SetRenderStateUnimplemented>);

    for (size_t i = 0; i < std::size(device->setRenderStateFunctions); i++)
        device->setRenderStateFunctions[i] = functionOffset;

    for (auto& [state, function] : g_setRenderStateFunctions)
    {
        functionOffset += 4;
        g_memory.InsertFunction(functionOffset, function);
        device->setRenderStateFunctions[state / 4] = functionOffset;
    }

    for (size_t i = 0; i < std::size(device->setSamplerStateFunctions); i++)
        device->setSamplerStateFunctions[i] = *reinterpret_cast<uint32_t*>(g_memory.Translate(0x8330F3DC + i * 0xC));

    device->viewport.width = 1280.0f;
    device->viewport.height = 720.0f;
    device->viewport.maxZ = 1.0f;

    *a6 = g_memory.MapVirtual(device);

    return 0;
}

#if defined(__SWITCH__)
static void ExecutePendingResolvesOf(GuestSurface* surface, uint32_t trigger);
static void ForgetPendingResolves(GuestResource* resource);
#endif

static void DestructResource(GuestResource* resource) 
{
#if defined(__SWITCH__)
    if (resource->type == ResourceType::VertexBuffer || resource->type == ResourceType::IndexBuffer || resource->type == ResourceType::VertexDeclaration)
        unseen_walk::NewEpoch();
#endif
    RenderCommand cmd;
    cmd.type = RenderCommandType::DestructResource;
    cmd.destructResource.resource = resource;
    EnqueueRenderCommand(cmd);
}

static void ProcDestructResource(const RenderCommand& cmd)
{
    const auto& args = cmd.destructResource;
#if defined(__SWITCH__)
    // SwitchDepthRestoreAlias: the target goes (nothing to copy), or the source (the target gets its copy first).
    if (args.resource == static_cast<const GuestResource*>(g_depthAlias.target))
        g_depthAlias = {};
    else if (args.resource == static_cast<const GuestResource*>(g_depthAlias.source))
        MaterializeDepthAlias(true);

    SceneForgetSurface(args.resource);
    HeldDrawsBeforeDestruct(args.resource);
    ForgetPendingResolves(args.resource);
    if (args.resource->type == ResourceType::Texture || args.resource->type == ResourceType::VolumeTexture)
        NoteConditionalCopyRewrite(reinterpret_cast<const GuestTexture*>(args.resource));
    if (args.resource->type == ResourceType::RenderTarget || args.resource->type == ResourceType::DepthStencil)
        NoteConditionalSurfaceRewrite(reinterpret_cast<const GuestSurface*>(args.resource));
#endif
    g_tempResources[g_frame].push_back(args.resource);
}

static uint32_t ComputeTexturePitch(GuestTexture* texture)
{
    return (texture->width * RenderFormatSize(texture->format) + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
}

#if defined(__SWITCH__)
// SwitchPresentOnRenderThread: before the D3D thread writes a buffer's or texture's memory again (a lock), the
// render thread has finished presenting the previous frame and processes this frame's commands as they come,
// as without it: an earlier unlock of the same memory is copied from it before the new contents can land.
// anyThread: Present's own wait. A loading screen is presented by a thread of its own that never takes the D3D thread's
// place (sub_824ECA00 is only called where loading ends), so it must not be let through without waiting: it would reuse
// the copies and the ImGui draw data of a frame the render thread still reads.
static void WaitForPresentTail(bool fromLock = true, bool anyThread = false)
{
    const uint32_t sent = g_presentTailsSent.load(std::memory_order_acquire);
    uint32_t done = g_presentTailsDone.load(std::memory_order_acquire);
    // "At least as far as", not "equal": while another thread presents (a loading screen's), more frames may be finished
    // before this one looks again, and the two would never be equal then.
    const auto reached = [sent](uint32_t count) { return g_presentTailWaitFix ? int32_t(sent - count) <= 0 : count == sent; };
    if (reached(done) || (!(anyThread && g_presentTailWaitFix) && !IsPresentThread()))
        return;

    const auto start = std::chrono::steady_clock::now();
    while (!reached(done))
    {
        g_presentTailsDone.wait(done, std::memory_order_acquire);
        done = g_presentTailsDone.load(std::memory_order_acquire);
    }

    // SwitchPresentWithoutRecordWait moves Present's wait for the render thread here when a lock comes early.
    if (fromLock)
    {
        g_presentTailLockWaitNanoseconds.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
            std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
    }
}

// [Switch] Round 13, SwitchPerResourceLockWait. What a lock must not overtake is the render thread's copy of an earlier
// frame's unlock of the same buffer or texture (it reads mappedMemory when it gets to the command). Each object counts
// its unlocks sent and not copied yet and remembers the Present count of its last one, and a lock waits only for its
// own, and only when that last unlock was sent before the latest Present: no longer for the whole tail of the previous
// Present (every other object's unlocks and the frame's draws). As before, a lock never waits for the frame being
// recorded, and only the D3D thread waits. The waiter count lets the render thread skip the wake-up when nobody waits;
// both sides use sequentially consistent operations, so a waiter that saw a pending unlock is woken (the decrement
// either comes before its look, or sees the waiter).
static std::atomic<uint32_t> g_unlockWaiters{ 0 };

static void WaitForPendingUnlocks(std::atomic<uint32_t>& pending, uint32_t unlockSerial)
{
    if (!IsPresentThread() || unlockSerial == g_presentTailsSent.load(std::memory_order_relaxed))
        return;

    uint32_t value = pending.load(std::memory_order_seq_cst);
    if (value == 0)
        return;

    const auto start = std::chrono::steady_clock::now();
    g_unlockWaiters.fetch_add(1, std::memory_order_seq_cst);
    while ((value = pending.load(std::memory_order_seq_cst)) != 0)
        pending.wait(value, std::memory_order_seq_cst);
    g_unlockWaiters.fetch_sub(1, std::memory_order_seq_cst);

    g_presentTailLockWaitNanoseconds.fetch_add(uint64_t(std::chrono::duration_cast<std::chrono::nanoseconds>(
        std::chrono::steady_clock::now() - start).count()), std::memory_order_relaxed);
}

static void FinishPendingUnlock(std::atomic<uint32_t>& pending)
{
    if (pending.fetch_sub(1, std::memory_order_seq_cst) == 1 && g_unlockWaiters.load(std::memory_order_seq_cst) != 0)
        pending.notify_all();
}
#endif

static void LockTextureRect(GuestTexture* texture, uint32_t, GuestLockedRect* lockedRect)
{
#if defined(__SWITCH__)
    if (g_perResourceLockWait)
        WaitForPendingUnlocks(texture->pendingUnlocks.value, texture->unlockSerial);
    else
        WaitForPresentTail();
#endif
    uint32_t pitch = ComputeTexturePitch(texture);
    uint32_t slicePitch = pitch * texture->height;

    if (texture->mappedMemory == nullptr)
        texture->mappedMemory = g_userHeap.AllocPhysical(slicePitch, 0x10);

    lockedRect->pitch = pitch;
    lockedRect->bits = g_memory.MapVirtual(texture->mappedMemory);
}

static void UnlockTextureRect(GuestTexture* texture) 
{
    assert(std::this_thread::get_id() == g_presentThreadId);

    RenderCommand cmd;
    cmd.type = RenderCommandType::UnlockTextureRect;
    cmd.unlockTextureRect.texture = texture;
#if defined(__SWITCH__)
    texture->pendingUnlocks.value.fetch_add(1, std::memory_order_seq_cst);
    texture->unlockSerial = g_presentTailsSent.load(std::memory_order_relaxed);
#endif
    EnqueueRenderCommand(cmd, true);
}

static void ProcUnlockTextureRect(const RenderCommand& cmd)
{
    const auto& args = cmd.unlockTextureRect;

#if defined(__SWITCH__)
    g_profilerTextureUpdates++;
    HeldDrawsBeforeUpdate(args.texture);
    NoteConditionalCopyRead(args.texture);

    // A copy kept pending over a Present (SwitchKeepResolvesPending) was made before this update.
    if (args.texture->sourceSurface != nullptr && args.texture->pendingCarried)
        ExecutePendingResolvesOf(args.texture->sourceSurface, PASS_PROFILER_COPIES_OTHER);
#endif

    AddBarrier(args.texture, RenderTextureLayout::COPY_DEST);
    FlushBarriers();

    uint32_t pitch = ComputeTexturePitch(args.texture);
    uint32_t slicePitch = pitch * args.texture->height;

    auto allocation = g_uploadAllocators[g_frame].allocate(slicePitch, PLACEMENT_ALIGNMENT);
    memcpy(allocation.memory, args.texture->mappedMemory, slicePitch);
#if defined(__SWITCH__)
    FinishPendingUnlock(args.texture->pendingUnlocks.value);
#endif

    g_commandLists[g_frame]->copyTextureRegion(
        RenderTextureCopyLocation::Subresource(args.texture->texture, 0),
        RenderTextureCopyLocation::PlacedFootprint(allocation.buffer, args.texture->format, args.texture->width, args.texture->height, 1, pitch / RenderFormatSize(args.texture->format), allocation.offset));
}

static void* LockBuffer(GuestBuffer* buffer, uint32_t flags)
{
#if defined(__SWITCH__)
    if (g_perResourceLockWait)
        WaitForPendingUnlocks(buffer->pendingUnlocks.value, buffer->unlockSerial);
    else
        WaitForPresentTail();
#endif
    buffer->lockedReadOnly = (flags & 0x10) != 0;
#if defined(__SWITCH__)
    if (!buffer->lockedReadOnly && buffer->writeLocks.value.fetch_add(1, std::memory_order_seq_cst) == 1)
        unseen_walk::NewEpoch(); // (Written once, it was settled: LeanBufferSettled.)
#endif

    if (buffer->mappedMemory == nullptr)
        buffer->mappedMemory = g_userHeap.AllocPhysical(buffer->dataSize, 0x10);

    return buffer->mappedMemory;
}

static void* LockVertexBuffer(GuestBuffer* buffer, uint32_t, uint32_t, uint32_t flags)
{
    return LockBuffer(buffer, flags);
}

static std::atomic<uint32_t> g_bufferUploadCount = 0;

#if defined(__SWITCH__)
// [Switch] SwitchStreamingBuffers. The game rewrites some vertex and index buffers between the draws of
// a frame, from its D3D thread. Copying every version into place took a barrier on each side of the
// copy, i.e. a GPU pipeline drain per unlock. Instead, the draws after an unlock bind the unlock's copy
// in the upload ring (which stays untouched until this frame slot comes around again), and the last
// version of each buffer is copied into place once, at the end of the frame, behind a single barrier.
// Every draw reads exactly the bytes it read before. Render thread only.
static uint64_t g_streamingFrame = 1;
static std::vector<GuestBuffer*> g_streamingBuffersInFrame;
static std::vector<RenderBufferBarrier> g_streamingBufferBarriers;

// What the vertex streams and the index buffer are bound to, so that a binding follows its buffer to
// the new copy. Cleared when the buffer is destroyed.
static GuestBuffer* g_vertexStreamBuffers[16];
static uint32_t g_vertexStreamOffsets[16];
static GuestBuffer* g_indexStreamBuffer;

static bool IsStreaming(const GuestBuffer* buffer)
{
    return buffer != nullptr && buffer->streamingFrame == g_streamingFrame;
}

static RenderBufferReference GetBufferReference(const GuestBuffer* buffer, uint32_t offset)
{
    if (IsStreaming(buffer))
        return buffer->streamingBuffer->at(buffer->streamingOffset + offset);

    return buffer->buffer->at(offset);
}

static void MarkVertexStreamDirty(uint32_t index)
{
    g_dirtyStates.vertexStreamFirst = std::min<uint8_t>(g_dirtyStates.vertexStreamFirst, index);
    g_dirtyStates.vertexStreamLast = std::max<uint8_t>(g_dirtyStates.vertexStreamLast, index);
}

// Rebinds whatever uses the buffer to its current contents.
static void RebindBuffer(const GuestBuffer* buffer)
{
    for (uint32_t i = 0; i < std::size(g_vertexStreamBuffers); i++)
    {
        if (g_vertexStreamBuffers[i] == buffer)
        {
            bool dirty = false;
            SetDirtyValue(dirty, g_vertexBufferViews[i].buffer, GetBufferReference(buffer, g_vertexStreamOffsets[i]));
            if (dirty)
                MarkVertexStreamDirty(i);
        }
    }

    if (g_indexStreamBuffer == buffer)
        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.buffer, GetBufferReference(buffer, 0));
}

static void StreamBuffer(GuestBuffer* buffer, const UploadAllocation& allocation)
{
    g_profilerStreamedBuffers++;

    if (buffer->streamingFrame != g_streamingFrame)
        g_streamingBuffersInFrame.push_back(buffer);

    buffer->streamingBuffer = allocation.buffer;
    buffer->streamingOffset = allocation.offset;
    buffer->streamingFrame = g_streamingFrame;

    RebindBuffer(buffer);
}

// End of the frame's commands: the buffers take their last contents of the frame, and whatever is
// bound to them binds the buffers themselves again (their ring copies go away with this frame slot).
static void FlushStreamingBuffers(RenderCommandList* commandList)
{
    if (!g_streamingBuffersInFrame.empty())
    {
        g_streamingBufferBarriers.clear();
        for (auto buffer : g_streamingBuffersInFrame)
            g_streamingBufferBarriers.emplace_back(buffer->buffer.get(), RenderBufferAccess::WRITE);

        commandList->barriers(RenderBarrierStage::COPY, g_streamingBufferBarriers);

        for (auto buffer : g_streamingBuffersInFrame)
            commandList->copyBufferRegion(buffer->buffer->at(0), buffer->streamingBuffer->at(buffer->streamingOffset), buffer->dataSize);

        for (auto& barrier : g_streamingBufferBarriers)
            barrier.accessBits = RenderBufferAccess::READ;

        commandList->barriers(RenderBarrierStage::GRAPHICS, g_streamingBufferBarriers);

        for (auto buffer : g_streamingBuffersInFrame)
        {
            buffer->streamingFrame = 0;
            RebindBuffer(buffer);
        }

        g_streamingBuffersInFrame.clear();
    }

    g_streamingFrame++;
}

static void ForgetDestroyedBuffer(const GuestBuffer* buffer)
{
    for (auto& streamBuffer : g_vertexStreamBuffers)
    {
        if (streamBuffer == buffer)
            streamBuffer = nullptr;
    }

    if (g_indexStreamBuffer == buffer)
        g_indexStreamBuffer = nullptr;
}
#endif

template<typename T>
static void UnlockBuffer(GuestBuffer* buffer, bool useCopyQueue)
{
    auto copyBuffer = [&](T* dest)
        {
            auto src = reinterpret_cast<const T*>(buffer->mappedMemory);

            for (size_t i = 0; i < buffer->dataSize; i += sizeof(T))
            {
                *dest = ByteSwap(*src);
                ++dest;
                ++src;
            }
        };

    if (useCopyQueue && g_capabilities.gpuUploadHeap)
    {
        copyBuffer(reinterpret_cast<T*>(buffer->buffer->map()));
        buffer->buffer->unmap();
    }
#if defined(__SWITCH__)
    else if (!useCopyQueue && buffer->dataSize <= UploadBuffer::SIZE)
    {
        // Staging through the per-frame upload ring instead of creating (and destroying at the
        // end of the frame) a buffer for every unlock.
        auto allocation = g_uploadAllocators[g_frame].allocate(buffer->dataSize, 0x10);
        copyBuffer(reinterpret_cast<T*>(allocation.memory));

        if (g_streamingBuffers)
        {
            StreamBuffer(buffer, allocation);
        }
        else
        {
            g_profilerCopiedBuffers++;

            PrepassClose(PREPASS_CLOSE_BUFFER);
            auto& commandList = g_commandLists[g_frame];

            commandList->barriers(RenderBarrierStage::COPY, RenderBufferBarrier(buffer->buffer.get(), RenderBufferAccess::WRITE));
            commandList->copyBufferRegion(buffer->buffer->at(0), allocation.buffer->at(allocation.offset), buffer->dataSize);
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderBufferBarrier(buffer->buffer.get(), RenderBufferAccess::READ));
        }
    }
#endif
    else
    {
        auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(buffer->dataSize));
        copyBuffer(reinterpret_cast<T*>(uploadBuffer->map()));
        uploadBuffer->unmap();

        if (useCopyQueue)
        {
            ExecuteCopyCommandList([&]
                {
                    g_copyCommandList->copyBufferRegion(buffer->buffer->at(0), uploadBuffer->at(0), buffer->dataSize);
                });
        }
        else
        {
#if defined(__SWITCH__)
            PrepassClose(PREPASS_CLOSE_BUFFER);
#endif
            auto& commandList = g_commandLists[g_frame];

            commandList->barriers(RenderBarrierStage::COPY, RenderBufferBarrier(buffer->buffer.get(), RenderBufferAccess::WRITE));
            commandList->copyBufferRegion(buffer->buffer->at(0), uploadBuffer->at(0), buffer->dataSize);
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderBufferBarrier(buffer->buffer.get(), RenderBufferAccess::READ));

            g_tempBuffers[g_frame].emplace_back(std::move(uploadBuffer));
        }
    }

    g_bufferUploadCount++;
}

template<typename T>
static void UnlockBuffer(GuestBuffer* buffer)
{
    if (!buffer->lockedReadOnly)
    {
        if (IsPresentThread())
        {
            RenderCommand cmd;
            cmd.type = (sizeof(T) == 2) ? RenderCommandType::UnlockBuffer16 : RenderCommandType::UnlockBuffer32;
            cmd.unlockBuffer.buffer = buffer;
#if defined(__SWITCH__)
            buffer->pendingUnlocks.value.fetch_add(1, std::memory_order_seq_cst);
            buffer->unlockSerial = g_presentTailsSent.load(std::memory_order_relaxed);
#endif
            EnqueueRenderCommand(cmd, true);
        }
        else
        {
            UnlockBuffer<T>(buffer, true);
        }
    }
}

static void ProcUnlockBuffer16(const RenderCommand& cmd)
{
    UnlockBuffer<uint16_t>(cmd.unlockBuffer.buffer, false);
#if defined(__SWITCH__)
    FinishPendingUnlock(cmd.unlockBuffer.buffer->pendingUnlocks.value);
#endif
}

static void ProcUnlockBuffer32(const RenderCommand& cmd)
{
    UnlockBuffer<uint32_t>(cmd.unlockBuffer.buffer, false);
#if defined(__SWITCH__)
    FinishPendingUnlock(cmd.unlockBuffer.buffer->pendingUnlocks.value);
#endif
}

static void UnlockVertexBuffer(GuestBuffer* buffer)
{
    UnlockBuffer<uint32_t>(buffer);
}

static void GetVertexBufferDesc(GuestBuffer* buffer, GuestBufferDesc* desc) 
{
    desc->size = buffer->dataSize;
}

static void* LockIndexBuffer(GuestBuffer* buffer, uint32_t, uint32_t, uint32_t flags) 
{
    return LockBuffer(buffer, flags);
}

static void UnlockIndexBuffer(GuestBuffer* buffer) 
{
    if (buffer->guestFormat == D3DFMT_INDEX32)
        UnlockBuffer<uint32_t>(buffer);
    else
        UnlockBuffer<uint16_t>(buffer);
}

static void GetIndexBufferDesc(GuestBuffer* buffer, GuestBufferDesc* desc)
{
    desc->format = buffer->guestFormat;
    desc->size = buffer->dataSize;
}

static void GetSurfaceDesc(GuestSurface* surface, GuestSurfaceDesc* desc) 
{
    desc->width = surface->width;
    desc->height = surface->height;
}

static void GetVertexDeclaration(GuestVertexDeclaration* vertexDeclaration, GuestVertexElement* vertexElements, be<uint32_t>* count) 
{
    memcpy(vertexElements, vertexDeclaration->vertexElements.get(), vertexDeclaration->vertexElementCount * sizeof(GuestVertexElement));
    *count = vertexDeclaration->vertexElementCount;
}

static uint32_t HashVertexDeclaration(uint32_t vertexDeclaration) 
{
    // Vertex declarations are cached on host side, so the pointer itself can be used.
    return vertexDeclaration;
}

static const char *DeviceTypeName(RenderDeviceType type)
{
    switch (type) 
    {
    case RenderDeviceType::INTEGRATED:
        return "Integrated";
    case RenderDeviceType::DISCRETE:
        return "Discrete";
    case RenderDeviceType::VIRTUAL:
        return "Virtual";
    case RenderDeviceType::CPU:
        return "CPU";
    default:
        return "Unknown";
    }
}

static void DrawProfiler()
{
    bool toggleProfiler = SDL_GetKeyboardState(nullptr)[SDL_SCANCODE_F1] != 0;

#if defined(__SWITCH__)
    // No F1 key on the console: the profiler follows [Switch] SwitchShowProfiler instead.
    toggleProfiler = false;
    g_profilerVisible = Config::SwitchShowProfiler;
#endif

    if (!g_profilerWasToggled && toggleProfiler)
    {
        g_profilerVisible = !g_profilerVisible;

        GameWindow::SetFullscreenCursorVisibility(App::s_isInit ? g_profilerVisible : true);
    }

    g_profilerWasToggled = toggleProfiler;

    if (!g_profilerVisible)
        return;

    ImFont* font = ImFontAtlasSnapshot::GetFont("FOT-SeuratPro-M.otf");
    float defaultScale = font->Scale;
    font->Scale = ImGui::GetDefaultFont()->FontSize / font->FontSize;
    ImGui::PushFont(font);

    if (ImGui::Begin("Profiler", &g_profilerVisible))
    {
        g_applicationValues[g_profilerValueIndex] = App::s_deltaTime * 1000.0;

        const double applicationAvg = std::accumulate(g_applicationValues, g_applicationValues + PROFILER_VALUE_COUNT, 0.0) / PROFILER_VALUE_COUNT;
        double gpuFrameAvg = g_gpuFrameProfiler.UpdateAndReturnAverage();
        double presentAvg = g_presentProfiler.UpdateAndReturnAverage();
        double updateDirectorAvg = g_updateDirectorProfiler.UpdateAndReturnAverage();
        double renderDirectorAvg = g_renderDirectorProfiler.UpdateAndReturnAverage();
        double frameFenceAvg = g_frameFenceProfiler.UpdateAndReturnAverage();
        double presentWaitAvg = g_presentWaitProfiler.UpdateAndReturnAverage();
        double swapChainAcquireAvg = g_swapChainAcquireProfiler.UpdateAndReturnAverage();

        if (ImPlot::BeginPlot("Frame Time"))
        {
            ImPlot::SetupAxisLimits(ImAxis_Y1, 0.0, 20.0);
            ImPlot::SetupAxis(ImAxis_Y1, "ms", ImPlotAxisFlags_None);
            ImPlot::PlotLine<double>("Application", g_applicationValues, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("GPU Frame", g_gpuFrameProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Present", g_presentProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Update Director", g_updateDirectorProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Render Director", g_renderDirectorProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Frame Fence", g_frameFenceProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Present Wait", g_presentWaitProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::PlotLine<double>("Swap Chain Acquire", g_swapChainAcquireProfiler.values, PROFILER_VALUE_COUNT, 1.0, 0.0, ImPlotLineFlags_None, g_profilerValueIndex);
            ImPlot::EndPlot();
        }

        g_profilerValueIndex = (g_profilerValueIndex + 1) % PROFILER_VALUE_COUNT;

        ImGui::Text("Current Application: %g ms (%g FPS)", App::s_deltaTime * 1000.0, 1.0 / App::s_deltaTime);
        ImGui::Text("Current GPU Frame: %g ms (%g FPS)", g_gpuFrameProfiler.value.load(), 1000.0 / g_gpuFrameProfiler.value.load());
        ImGui::Text("Current Present: %g ms (%g FPS)", g_presentProfiler.value.load(), 1000.0 / g_presentProfiler.value.load());
        ImGui::Text("Current Update Director: %g ms (%g FPS)", g_updateDirectorProfiler.value.load(), 1000.0 / g_updateDirectorProfiler.value.load());
        ImGui::Text("Current Render Director: %g ms (%g FPS)", g_renderDirectorProfiler.value.load(), 1000.0 / g_renderDirectorProfiler.value.load());
        ImGui::Text("Current Frame Fence: %g ms", g_frameFenceProfiler.value.load());
        ImGui::Text("Current Present Wait: %g ms", g_presentWaitProfiler.value.load());
        ImGui::Text("Current Swap Chain Acquire: %g ms", g_swapChainAcquireProfiler.value.load());

        ImGui::NewLine();

        ImGui::Text("Average Application: %g ms (%g FPS)", applicationAvg, 1000.0 / applicationAvg);
        ImGui::Text("Average GPU Frame: %g ms (%g FPS)", gpuFrameAvg, 1000.0 / gpuFrameAvg);
        ImGui::Text("Average Present: %g ms (%g FPS)", presentAvg, 1000.0 / presentAvg);
        ImGui::Text("Average Update Director: %g ms (%g FPS)", updateDirectorAvg, 1000.0 / updateDirectorAvg);
        ImGui::Text("Average Render Director: %g ms (%g FPS)", renderDirectorAvg, 1000.0 / renderDirectorAvg);
        ImGui::Text("Average Frame Fence: %g ms", frameFenceAvg);
        ImGui::Text("Average Present Wait: %g ms", presentWaitAvg);
        ImGui::Text("Average Swap Chain Acquire: %g ms", swapChainAcquireAvg);

        ImGui::NewLine();

        if (g_userHeap.heap != nullptr && g_userHeap.physicalHeap != nullptr)
        {
            O1HeapDiagnostics diagnostics, physicalDiagnostics;
            {
                std::lock_guard lock(g_userHeap.mutex);
                diagnostics = o1heapGetDiagnostics(g_userHeap.heap);
            }
            {
                std::lock_guard lock(g_userHeap.physicalMutex);
                physicalDiagnostics = o1heapGetDiagnostics(g_userHeap.physicalHeap);
            }

            ImGui::Text("Heap Allocated: %d MB", int32_t(diagnostics.allocated / (1024 * 1024)));
            ImGui::Text("Physical Heap Allocated: %d MB", int32_t(physicalDiagnostics.allocated / (1024 * 1024)));
        }

        ImGui::Text("GPU Waits: %d", int32_t(g_waitForGPUCount));
        ImGui::Text("Buffer Uploads: %d", int32_t(g_bufferUploadCount));
        ImGui::NewLine();

        ImGui::Text("Present Wait: %s", g_capabilities.presentWait ? "Supported" : "Unsupported");
        ImGui::Text("Triangle Fan: %s", g_capabilities.triangleFan ? "Supported" : "Unsupported");
        ImGui::Text("Dynamic Depth Bias: %s", g_capabilities.dynamicDepthBias ? "Supported" : "Unsupported");
        ImGui::Text("Triangle Strip Workaround: %s", g_triangleStripWorkaround ? "Enabled" : "Disabled");
        ImGui::Text("Hardware Resolve: %s", g_hardwareResolve ? "Enabled" : "Disabled");
        ImGui::Text("Hardware Depth Resolve: %s", g_hardwareDepthResolve ? "Enabled" : "Disabled");
        ImGui::NewLine();

        ImGui::Text("API: %s", g_deko3d ? "deko3d" : "D3D12");
        ImGui::Text("Device: %s", g_device->getDescription().name.c_str());
        ImGui::Text("Device Type: %s", DeviceTypeName(g_device->getDescription().type));
        ImGui::Text("VRAM: %.2f MiB", (double)(g_device->getDescription().dedicatedVideoMemory) / (1024.0 * 1024.0));
        ImGui::Text("UMA: %s", g_capabilities.uma ? "Supported" : "Unsupported");
        ImGui::Text("GPU Upload Heap: %s", g_capabilities.gpuUploadHeap ? "Supported" : "Unsupported");

        const char* sdlVideoDriver = SDL_GetCurrentVideoDriver();
        if (sdlVideoDriver != nullptr)
            ImGui::Text("SDL Video Driver: %s", sdlVideoDriver);

        ImGui::NewLine();
        ImGui::Checkbox("Show FPS", &Config::ShowFPS.Value);
        ImGui::NewLine();

        if (ImGui::TreeNode("Device Names"))
        {
            ImGui::Indent();

            uint32_t deviceIndex = 0;
            for (const std::string &deviceName : g_interface->getDeviceNames())
            {
                ImGui::Text("Option #%d: %s", deviceIndex++, deviceName.c_str());
            }

            ImGui::Unindent();
            ImGui::TreePop();
        }
    }
    ImGui::End();

    ImGui::PopFont();
    font->Scale = defaultScale;
}

static void DrawFPS()
{
    if (!Config::ShowFPS)
        return;

    double time = ImGui::GetTime();
    static double updateTime = time;
    static double fps = 0;
    static double totalDeltaTime = 0.0;
    static uint32_t totalDeltaCount = 0;

    totalDeltaTime += g_presentProfiler.value.load();
    totalDeltaCount++;

    if (time - updateTime >= 1.0f)
    {
        fps = 1000.0 / std::max(totalDeltaTime / double(totalDeltaCount), 1.0);
        updateTime = time;
        totalDeltaTime = 0.0;
        totalDeltaCount = 0;
    }

    auto drawList = ImGui::GetBackgroundDrawList();

    auto fmt = fmt::format("FPS: {:.2f}", fps);
#if defined(__SWITCH__)
    // With frame generation: the pictures shown, and the game's own.
    if (const float shown = renut::gpu::lsfg_status::g_shown_fps.load(std::memory_order_relaxed); shown > 0.0f)
        fmt = fmt::format("FPS: {:.1f} ({:.1f})", shown, renut::gpu::lsfg_status::g_real_fps.load(std::memory_order_relaxed));
#endif
    auto font = ImFontAtlasSnapshot::GetFont("FOT-SeuratPro-M.otf");
    auto fontSize = Scale(10);
    auto textSize = font->CalcTextSizeA(fontSize, FLT_MAX, 0, fmt.c_str());

    ImVec2 min = { Scale(40), Scale(30) };
    ImVec2 max = { min.x + std::max(Scale(75), textSize.x + Scale(10)), min.y + Scale(15) };
    ImVec2 textPos = { min.x + Scale(2), CENTRE_TEXT_VERT(min, max, textSize) + Scale(0.2f) };

    drawList->AddRectFilled(min, max, IM_COL32(0, 0, 0, 200));
    drawList->AddText(font, fontSize, textPos, IM_COL32_WHITE, fmt.c_str());
}

static void DrawImGui()
{
    ImGui_ImplSDL2_NewFrame();

    auto& io = ImGui::GetIO();
    io.DisplaySize = { float(Video::s_viewportWidth), float(Video::s_viewportHeight) };

    // ImGui doesn't know that we center the screen for specific aspect ratio
    // settings, which causes mouse events to not work correctly. To fix this, 
    // we can adjust the mouse events before ImGui processes them.
    uint32_t width = g_swapChain->getWidth();
    uint32_t height = g_swapChain->getHeight();
    float mousePosScaleX = float(width) / float(GameWindow::s_width);
    float mousePosScaleY = float(height) / float(GameWindow::s_height);
    float mousePosOffsetX = (width - Video::s_viewportWidth) / 2.0f;
    float mousePosOffsetY = (height - Video::s_viewportHeight) / 2.0f;
    for (int i = 0; i < io.Ctx->InputEventsQueue.Size; i++)
    {
        auto& e = io.Ctx->InputEventsQueue[i];
        if (e.Type == ImGuiInputEventType_MousePos)
        {
            if (e.MousePos.PosX != -FLT_MAX)
            {
                e.MousePos.PosX *= mousePosScaleX;
                e.MousePos.PosX -= mousePosOffsetX;
            }

            if (e.MousePos.PosY != -FLT_MAX)
            {
                e.MousePos.PosY *= mousePosScaleY;
                e.MousePos.PosY -= mousePosOffsetY;
            }
        }
    }

    ImGui::NewFrame();

    ResetImGuiCallbacks();

#ifdef ASYNC_PSO_DEBUG
    if (ImGui::Begin("Async PSO Stats"))
    {
        ImGui::Text("Pipelines Created In Render Thread: %d", g_pipelinesCreatedInRenderThread.load());
        ImGui::Text("Pipelines Created Asynchronously: %d", g_pipelinesCreatedAsynchronously.load());
        ImGui::Text("Pipelines Dropped: %d", g_pipelinesDropped.load());
        ImGui::Text("Pipelines Currently Compiling: %d", g_pipelinesCurrentlyCompiling.load());
        ImGui::Text("Compiling Pipeline Task Count: %d", g_compilingPipelineTaskCount.load());
        ImGui::Text("Pending Pipeline Task Count: %d", g_pendingPipelineTaskCount.load());

        std::lock_guard lock(g_debugMutex);
        ImGui::TextUnformatted(g_pipelineDebugText.c_str());
    }
    ImGui::End();
#endif

    AchievementMenu::Draw();
    OptionsMenu::Draw();
    AchievementOverlay::Draw();
    InstallerWizard::Draw();
    MessageWindow::Draw();
    ButtonGuide::Draw();
    Fader::Draw();
    BlackBar::Draw();

    assert(ImGui::GetBackgroundDrawList()->_ClipRectStack.Size == 1 && "Some clip rects were not removed from the stack!");

    DrawFPS();
    DrawProfiler();
    ImGui::Render();

    auto drawData = ImGui::GetDrawData();
    if (drawData->CmdListsCount != 0)
    {
        RenderCommand cmd;
        cmd.type = RenderCommandType::DrawImGui;
        EnqueueRenderCommand(cmd, true);
    }
}

static void SetFramebuffer(GuestSurface *renderTarget, GuestSurface *depthStencil, bool settingForClear);

#if defined(__SWITCH__)
// After a pass of the port's own among the game's draws: the game's layout and state again (its two tables are still bound).
static void RestoreStateAfterOwnPass()
{
    g_commandLists[g_frame]->setGraphicsPipelineLayout(g_pipelineLayout.get());
#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    g_constantsUboBinding.boundSet = nullptr;
#endif
    g_dirtyStates.renderTargetAndDepthStencil = true;
    g_dirtyStates.viewport = true;
    g_dirtyStates.pipelineState = true;
    g_dirtyStates.scissorRect = true;
    g_dirtyStates.vertexShaderConstants = true;
    g_dirtyStates.pixelShaderConstants = true;
    g_dirtyStates.depthBias = true;
}

static bool FrameDumpDue();
static void RecordFrameDump(uint32_t which, RenderTexture* texture, uint32_t width, uint32_t height);

// `slot`: the surface's place in the texture table. The surface is a colour target afterwards.
static void RunCmaa2(GuestSurface* surface, uint32_t slot)
{
    // Its textures are made anew for another size: the frames still on the GPU use the old ones.
    static uint32_t s_width, s_height;
    if (s_width != surface->width || s_height != surface->height)
    {
        WaitForEarlierFrames();
        s_width = surface->width;
        s_height = surface->height;
    }

    AddBarrier(surface, RenderTextureLayout::COLOR_WRITE);
    FlushBarriers();
    g_dirtyStates.renderTargetAndDepthStencil = true;
    SetFramebuffer(surface, nullptr, false);

    // tools/deko3d/cmaa2_check.py holds the one against the other.
    const bool dump = FrameDumpDue();
    const auto save = [&](uint32_t which)
        {
            RecordFrameDump(which, surface->texture, surface->width, surface->height);
            g_commandLists[g_frame]->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(surface->texture, RenderTextureLayout::COLOR_WRITE));
        };
    if (dump)
        save(4);

    static uint32_t slots[3];
    if (slots[0] == 0)
    {
        for (auto& slot : slots)
            slot = g_textureDescriptorAllocator.allocate();
    }

    // The game's samplers are numbered from 1 up, a few dozen in all: the last two slots are free.
    const deko3d_port::cmaa2::Tables tables = { g_device.get(), g_imPipelineLayout.get(), g_textureDescriptorSet.get(), g_samplerDescriptorSet.get(),
        { slots[0], slots[1], slots[2] }, { SAMPLER_DESCRIPTOR_SIZE - 2, SAMPLER_DESCRIPTOR_SIZE - 1 },
        g_post.steps ? PassProfilerStep : nullptr };
    const deko3d_port::cmaa2::Picture picture = { surface->texture, g_framebuffer, slot, surface->width, surface->height, surface->format };

    if (deko3d_port::cmaa2::Run(g_commandLists[g_frame].get(), tables, picture, { g_post.cmaa2FewRegisters, g_post.cmaa2Gathered }))
        RestoreStateAfterOwnPass();
    g_dirtyStates.renderTargetAndDepthStencil = true;
    if (dump)
        save(5);
}
#endif

// Into the framebuffer that is bound. `apart` (SwitchLsfgSceneOnly): the back buffer is the picture with the interface.
static void RecordImGui(bool apart)
{
    auto& commandList = g_commandLists[g_frame];
    const RenderPipeline* blended = g_imPipeline.get();
    const RenderPipeline* additive = g_imAdditivePipeline.get();
#if defined(__SWITCH__)
    if (apart && !g_sceneOnly.mixed)
    {
        blended = g_sceneOnly.imGui.get();
        additive = g_sceneOnly.imGuiAdditive.get();
    }
#endif
    auto pipeline = blended;

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    g_constantsUboBinding.boundSet = nullptr;
#endif

    commandList->setGraphicsPipelineLayout(g_imPipelineLayout.get());
    commandList->setPipeline(pipeline);
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
    commandList->setGraphicsDescriptorSet(g_samplerDescriptorSet.get(), 1);

    auto& drawData = *ImGui::GetDrawData();
    commandList->setViewports(RenderViewport(drawData.DisplayPos.x, drawData.DisplayPos.y, drawData.DisplaySize.x, drawData.DisplaySize.y));

    ImGuiPushConstants pushConstants{};
    pushConstants.displaySize = drawData.DisplaySize;
    pushConstants.inverseDisplaySize = { 1.0f / drawData.DisplaySize.x, 1.0f / drawData.DisplaySize.y };
    commandList->setGraphicsPushConstants(0, &pushConstants);

    size_t pushConstantRangeMin = ~0;
    size_t pushConstantRangeMax = 0;

    auto setPushConstants = [&](void* destination, const void* source, size_t size)
        {
            bool dirty = memcmp(destination, source, size) != 0;

            memcpy(destination, source, size);

            if (dirty)
            {
                size_t offset = reinterpret_cast<size_t>(destination) - reinterpret_cast<size_t>(&pushConstants);
                pushConstantRangeMin = std::min(pushConstantRangeMin, offset);
                pushConstantRangeMax = std::max(pushConstantRangeMax, offset + size);
            }
        };

    ImRect clipRect{};

    for (int i = 0; i < drawData.CmdListsCount; i++)
    {
        auto& drawList = drawData.CmdLists[i];

        auto vertexBufferAllocation = g_uploadAllocators[g_frame].allocate<false>(drawList->VtxBuffer.Data, drawList->VtxBuffer.Size * sizeof(ImDrawVert), alignof(ImDrawVert));
        auto indexBufferAllocation = g_uploadAllocators[g_frame].allocate<false>(drawList->IdxBuffer.Data, drawList->IdxBuffer.Size * sizeof(uint16_t), alignof(uint16_t));

        const RenderVertexBufferView vertexBufferView(vertexBufferAllocation.buffer->at(vertexBufferAllocation.offset), drawList->VtxBuffer.Size * sizeof(ImDrawVert));
        const RenderInputSlot inputSlot(0, sizeof(ImDrawVert));
        commandList->setVertexBuffers(0, &vertexBufferView, 1, &inputSlot);

        const RenderIndexBufferView indexBufferView(indexBufferAllocation.buffer->at(indexBufferAllocation.offset), drawList->IdxBuffer.Size * sizeof(uint16_t), RenderFormat::R16_UINT);
        commandList->setIndexBuffer(&indexBufferView);

        for (int j = 0; j < drawList->CmdBuffer.Size; j++)
        {
            auto& drawCmd = drawList->CmdBuffer[j];
            if (drawCmd.UserCallback != nullptr)
            {
                auto callbackData = reinterpret_cast<const ImGuiCallbackData*>(drawCmd.UserCallbackData);

                switch (static_cast<ImGuiCallback>(reinterpret_cast<size_t>(drawCmd.UserCallback)))
                {
                case ImGuiCallback::SetGradient:
                    setPushConstants(&pushConstants.boundsMin, &callbackData->setGradient, sizeof(callbackData->setGradient));
                    break;       
                case ImGuiCallback::SetShaderModifier:
                    setPushConstants(&pushConstants.shaderModifier, &callbackData->setShaderModifier, sizeof(callbackData->setShaderModifier));
                    break;
                case ImGuiCallback::SetOrigin:
                    setPushConstants(&pushConstants.origin, &callbackData->setOrigin, sizeof(callbackData->setOrigin));
                    break;
                case ImGuiCallback::SetScale:
                    setPushConstants(&pushConstants.scale, &callbackData->setScale, sizeof(callbackData->setScale));
                    break;       
                case ImGuiCallback::SetMarqueeFade:
                    setPushConstants(&pushConstants.boundsMin, &callbackData->setMarqueeFade, sizeof(callbackData->setMarqueeFade));
                    break;
                case ImGuiCallback::SetOutline:
                    setPushConstants(&pushConstants.outline, &callbackData->setOutline, sizeof(callbackData->setOutline));
                    break;
                case ImGuiCallback::SetProceduralOrigin:
                    setPushConstants(&pushConstants.proceduralOrigin, &callbackData->setProceduralOrigin, sizeof(callbackData->setProceduralOrigin));
                    break;
                case ImGuiCallback::SetAdditive:
                {
                    auto pipelineToSet = callbackData->setAdditive.enabled ? additive : blended;
                    if (pipeline != pipelineToSet)
                    {
                        commandList->setPipeline(pipelineToSet);
                        pipeline = pipelineToSet;
                    }
                    break;
                }
                default:
                    assert(false && "Unknown ImGui callback type.");
                    break;
                }
            }
            else
            {
                if (drawCmd.ClipRect.z <= drawCmd.ClipRect.x || drawCmd.ClipRect.w <= drawCmd.ClipRect.y)
                    continue;

                auto texture = reinterpret_cast<GuestTexture*>(drawCmd.TextureId);
                uint32_t descriptorIndex = TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D;
                if (texture != nullptr)
                {
                    if (texture->layout != RenderTextureLayout::SHADER_READ)
                    {
                        commandList->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COPY,
                            RenderTextureBarrier(texture->texture, RenderTextureLayout::SHADER_READ));

                        texture->layout = RenderTextureLayout::SHADER_READ;
                    }

                    descriptorIndex = texture->descriptorIndex;
#if defined(__SWITCH__)
                    setPushConstants(&pushConstants.textureIndex, &descriptorIndex, sizeof(descriptorIndex));
#endif

                    if (texture == g_imFontTexture.get())
                        descriptorIndex |= 0x80000000;

                    setPushConstants(&pushConstants.texture2DDescriptorIndex, &descriptorIndex, sizeof(descriptorIndex));
                }

                if (pushConstantRangeMin < pushConstantRangeMax)
                {
                    commandList->setGraphicsPushConstants(0, reinterpret_cast<const uint8_t*>(&pushConstants) + pushConstantRangeMin, pushConstantRangeMin, pushConstantRangeMax - pushConstantRangeMin);
                    pushConstantRangeMin = ~0;
                    pushConstantRangeMax = 0;
                }

                if (memcmp(&clipRect, &drawCmd.ClipRect, sizeof(clipRect)) != 0)
                {
                    commandList->setScissors(RenderRect(int32_t(drawCmd.ClipRect.x), int32_t(drawCmd.ClipRect.y), int32_t(drawCmd.ClipRect.z), int32_t(drawCmd.ClipRect.w)));
                    clipRect = drawCmd.ClipRect;
                }

#if defined(__SWITCH__)
                if (apart)
                    SceneOnlyImGuiDraw(*drawList, drawCmd, pushConstants);
#endif
                commandList->drawIndexedInstanced(drawCmd.ElemCount, 1, drawCmd.IdxOffset, drawCmd.VtxOffset, 0);
            }
        }
    }
}

static void ProcDrawImGui(const RenderCommand& cmd)
{
#if defined(__SWITCH__)
    HeldDrawsBeforeOverlay();
#endif
    // Make sure the backbuffer is the current target.
    AddBarrier(g_backBuffer, RenderTextureLayout::COLOR_WRITE);
    FlushBarriers();
    SetFramebuffer(g_backBuffer, nullptr, false);

#if defined(__SWITCH__)
    RecordImGui(g_sceneOnly.apart);
    if (g_sceneOnly.apart && SceneOnlyImGuiAgain())
        RecordImGui(false);
#else
    RecordImGui(false);
#endif

#if defined(__SWITCH__)
    if (g_cmaa2OnWholePicture && g_backBuffer->texture == g_intermediaryBackBufferTexture.get())
        RunCmaa2(g_backBuffer, g_intermediaryBackBufferTextureDescriptorIndex);
#endif
}

// We have to check for this to properly handle the following situation:
// 1. Wait on swap chain.
// 2. Create loading thread.
// 3. Loading thread also waits on swap chain.
// 4. Loading thread presents and quits.
// 5. After the loading thread quits, application also presents.
static bool g_pendingWaitOnSwapChain = true;

#if defined(__SWITCH__)
// Writes the shaders compiled on the console off the main thread. The save itself returns early when
// no shader was added since the last one. Requested when a loading screen ends and at most
// once a minute; saving at exit is not an option (closing from HOME kills the process).
static std::mutex g_pipelineCacheSaveMutex;
static std::condition_variable g_pipelineCacheSaveCondition;
static bool g_pipelineCacheSaveRequested = false;
static std::thread* g_pipelineCacheSaveThread = nullptr; // Never destroyed on purpose.

static void RequestPipelineCacheSave()
{
    if (!Config::SwitchPipelineCache || g_device == nullptr)
        return;

    if (g_pipelineCacheSaveThread == nullptr)
    {
        g_pipelineCacheSaveThread = new std::thread([]
            {
                // Stays at the libnx default (0x3B, time-sliced). Not lower: a save holds the lock of the compiled
                // shaders that pipeline creation on the render thread also takes.

                while (true)
                {
                    {
                        std::unique_lock lock(g_pipelineCacheSaveMutex);
                        g_pipelineCacheSaveCondition.wait(lock, [] { return g_pipelineCacheSaveRequested; });
                        g_pipelineCacheSaveRequested = false;
                    }

                    deko3d_port::SaveShaderCache();
                }
            });
    }

    {
        std::lock_guard lock(g_pipelineCacheSaveMutex);
        g_pipelineCacheSaveRequested = true;
    }

    g_pipelineCacheSaveCondition.notify_one();
}

static void UpdatePipelineCacheSaving()
{
    using namespace std::chrono_literals;

    static bool s_wasLoading = false;
    static auto s_lastRequest = std::chrono::steady_clock::now();

    // Null in the installer, which presents frames before the game is loaded.
    if (SWA::SGlobals::ms_IsLoading == nullptr)
        return;

    const bool loading = *SWA::SGlobals::ms_IsLoading;
    const auto now = std::chrono::steady_clock::now();

    // During play, a save holds the lock of the compiled shaders while pipelines may be created on the
    // render thread; by default it only happens when a loading screen ends (SwitchPipelineCacheSaveDuringPlay).
    const bool periodic = Config::SwitchPipelineCacheSaveDuringPlay && (now - s_lastRequest) >= 60s;
    if ((s_wasLoading && !loading) || periodic)
    {
        RequestPipelineCacheSave();
        s_lastRequest = now;
    }

    s_wasLoading = loading;
}
#endif

void Video::WaitOnSwapChain()
{
#if defined(__SWITCH__)
    // SwitchPresentOnRenderThread: the swap chain belongs to the render thread (and there is no present wait).
    if (g_presentOnRenderThread && g_gamePresenting.load(std::memory_order_acquire))
        return;
#endif

    if (g_pendingWaitOnSwapChain)
    {
        if (g_swapChainValid)
        {
            g_presentWaitProfiler.Begin();
            g_swapChain->wait();
            g_presentWaitProfiler.End();
        }

        g_pendingWaitOnSwapChain = false;
    }
}

static bool g_shouldPrecompilePipelines;
static std::atomic<bool> g_executedCommandList;

#if defined(__SWITCH__)
// FrameTime: milliseconds since `since`, which moves on to now.
static double FrameTimeLap(std::chrono::steady_clock::time_point& since)
{
    const auto now = std::chrono::steady_clock::now();
    const double ms = std::chrono::duration<double, std::milli>(now - since).count();
    since = now;
    return ms;
}

static std::chrono::steady_clock::time_point g_frameTimeLastPresentEnd;
#endif

#if defined(__SWITCH__)
static void SetSceneScale(float key);
#endif

#if defined(__SWITCH__)
static void UnseenPresent(); // unseen_walk.inl
#endif

void Video::Present()
{
#if defined(__SWITCH__)
    g_phaseThreads[0].store(threadGetCurHandle(), std::memory_order_relaxed);
    if (g_phasePresents.fetch_add(1, std::memory_order_relaxed) % 1800 == 1799)
        ReportSceneNatives(); // (patches/native_scene.h: what the natives refused, and the checked build's result)
    UnseenPresent();
    os::switch_cpu_profiler::FrameWorkEnd();
    auto frameTimeLap = std::chrono::steady_clock::now();
    double frameTimes[FRAME_TIME_COUNT]{};
    if (g_frameTimeLastPresentEnd.time_since_epoch().count() != 0)
        frameTimes[FRAME_TIME_WORK] = std::chrono::duration<double, std::milli>(frameTimeLap - g_frameTimeLastPresentEnd).count();
#endif

    g_readyForCommands = false;

#if defined(__SWITCH__)
    // SwitchPresentOnRenderThread: decided per frame and sent with the command, so both threads agree.
    const bool pipelined = g_presentOnRenderThread && g_gamePresenting.load(std::memory_order_acquire);

    // SwitchPresentWithoutRecordWait: Present no longer waits for the render thread to record the frame it sends
    // (below); instead the previous frame is recorded, submitted and presented before this one builds its ImGui
    // draw data (which the previous frame's DrawImGui command reads), reads the swap chain's size or reuses the
    // previous frame's intermediary copies. The render thread had a whole frame for that, so this rarely waits.
    const bool withoutRecordWait = pipelined && g_presentWithoutRecordWait;
    if (withoutRecordWait)
    {
        WaitForPresentTail(false, true);
        frameTimes[FRAME_TIME_RENDER_THREAD] = FrameTimeLap(frameTimeLap);
    }

    if (const float asked = g_sceneScaleAsked.exchange(-1.0f, std::memory_order_relaxed); asked > 0.0f)
        SetSceneScale(asked);
#endif

    RenderCommand cmd;
    cmd.type = RenderCommandType::ExecutePendingStretchRectCommands;
    EnqueueRenderCommand(cmd, true);

    DrawImGui();

    cmd.type = RenderCommandType::ExecuteCommandList;
#if defined(__SWITCH__)
    cmd.executeCommandList.pipelined = pipelined;
    cmd.executeCommandList.captured = withoutRecordWait;
    if (withoutRecordWait)
    {
        cmd.executeCommandList.xboxColorCorrection = Config::XboxColorCorrection;
        cmd.executeCommandList.brightness = Config::Brightness;
        cmd.executeCommandList.viewportWidth = Video::s_viewportWidth;
        cmd.executeCommandList.viewportHeight = Video::s_viewportHeight;
    }
    if (pipelined)
        g_presentTailsSent.fetch_add(1, std::memory_order_acq_rel);
#endif
    EnqueueRenderCommand(cmd, true);

    // All the shaders are available at this point. We can precompile embedded PSOs then.
    if (g_shouldPrecompilePipelines)
    {
        EnqueuePipelineTask(PipelineTaskType::PrecompilePipelines, {});
        g_shouldPrecompilePipelines = false;
    }

#if defined(__SWITCH__)
    if (pipelined)
    {
        if (withoutRecordWait)
        {
            // The render thread records this frame while this thread goes on: its copies stay in the current
            // allocator, and the next frame's go to the other one, whose frame was recorded before the wait at
            // the start of Present returned.
            g_intermediaryUploadAllocatorIndex ^= 1;
            CurrentIntermediaryUploadAllocator().reset();
            frameTimes[FRAME_TIME_RENDER_THREAD] += FrameTimeLap(frameTimeLap);
        }
        else
        {
            // The render thread has read everything this frame sent (this thread's copies of shader constants
            // and vertices included); it submits, presents and gets the next frame ready (PresentOnRenderThread).
            g_recordedCommandList.wait(false);
            g_recordedCommandList = false;
            frameTimes[FRAME_TIME_RENDER_THREAD] = FrameTimeLap(frameTimeLap);
        }

        os::switch_overlay::OnPresent(Video::s_viewportWidth, Video::s_viewportHeight);
        UpdatePipelineCacheSaving();
        if (!withoutRecordWait)
            CurrentIntermediaryUploadAllocator().reset();
    }
    else
    {
#endif
    g_executedCommandList.wait(false);
    g_executedCommandList = false;
#if defined(__SWITCH__)
    frameTimes[FRAME_TIME_RENDER_THREAD] = FrameTimeLap(frameTimeLap);
#endif

    if (g_swapChainValid)
    {
        if (g_pendingWaitOnSwapChain)
        {
            g_presentWaitProfiler.Begin();
            g_swapChain->wait(); // Never gonna happen outside loading threads as explained above.
            g_presentWaitProfiler.End();
        }

#if defined(__SWITCH__)
        if (!g_frameGeneration.frame) // (Its thread presents.)
#endif
        {
            RenderCommandSemaphore* signalSemaphores[] = { g_renderSemaphores[g_frame].get() };
            g_swapChainValid = g_swapChain->present(g_backBufferIndex, signalSemaphores, std::size(signalSemaphores));
        }
    }

#if defined(__SWITCH__)
    // FPS, frame times and render resolution for Status Monitor / SaltyNX overlays.
    os::switch_overlay::OnPresent(Video::s_viewportWidth, Video::s_viewportHeight);
#endif

    g_pendingWaitOnSwapChain = true;

#if defined(__SWITCH__)
    UpdatePipelineCacheSaving();
    frameTimes[FRAME_TIME_PRESENT] = FrameTimeLap(frameTimeLap);
#endif

    g_frame = g_nextFrame;
    g_nextFrame = (g_frame + 1) % NUM_FRAMES;

    if (g_commandListStates[g_frame])
    {
        g_frameFenceProfiler.Begin();
        g_queue->waitForCommandFence(g_commandFences[g_frame].get());
        g_frameFenceProfiler.End();
        g_commandListStates[g_frame] = false;

        // Update the GPU profiler with the results from the timestamps of the frame.
        g_queryPools[g_frame]->queryResults();
        const uint64_t *frameTimestamps = g_queryPools[g_frame]->getResults();
        double gpuFrameTime = double(frameTimestamps[1] - frameTimestamps[0]) / 1000000.0;
#if defined(__SWITCH__)
        PassProfilerCollect(gpuFrameTime);
        DynamicSceneFrame(gpuFrameTime);
#endif
        g_gpuFrameProfiler.Set(gpuFrameTime);
    }

    g_dirtyStates = DirtyStates(true);
    g_uploadAllocators[g_frame].reset();
    for (auto& allocator : g_intermediaryUploadAllocators)
        allocator.reset();
    g_triangleFanIndexData.reset();
    g_quadIndexData.reset();

#if defined(__SWITCH__)
    frameTimes[FRAME_TIME_GPU] = FrameTimeLap(frameTimeLap);
#endif
    CheckSwapChain();
#if defined(__SWITCH__)
    frameTimes[FRAME_TIME_ACQUIRE] = FrameTimeLap(frameTimeLap);
    }
#endif

    cmd.type = RenderCommandType::BeginCommandList;
    EnqueueRenderCommand(cmd, true);

    if (const int32_t frameRateLimit = FrameRateLimit(); frameRateLimit != 0)
    {
        using namespace std::chrono_literals;

        static std::chrono::steady_clock::time_point s_next;

        auto now = std::chrono::steady_clock::now();

        if (now < s_next)
        {
#if defined(__SWITCH__)
            // svcSleepThread is precise to microseconds; the 2ms yield spin
            // below both burns a shared core and loses to the scheduler.
            std::this_thread::sleep_until(s_next);
            now = std::chrono::steady_clock::now();
#else
            std::this_thread::sleep_for(std::chrono::floor<std::chrono::milliseconds>(s_next - now - 2ms));

            while ((now = std::chrono::steady_clock::now()) < s_next)
                std::this_thread::yield();
#endif
        }
        else
        {
            s_next = now;
        }

        s_next += 1000000000ns / frameRateLimit;
    }

#if defined(__SWITCH__)
    // (Null in the installer, which presents frames before the game is loaded.)
    os::switch_stall_watch::OnFrame(SWA::SGlobals::ms_IsLoading != nullptr && *SWA::SGlobals::ms_IsLoading);

    frameTimes[FRAME_TIME_LIMITER] = FrameTimeLap(frameTimeLap);
    g_frameTimeLastPresentEnd = frameTimeLap;
    os::switch_cpu_profiler::FrameWorkStart();
    os::switch_cpu_profiler::CountCore();
    if (frameTimes[FRAME_TIME_WORK] != 0.0)
    {
        std::lock_guard lock(g_frameTimesMutex);
        for (uint32_t i = 0; i < FRAME_TIME_COUNT; i++)
            g_profilerFrameTimes[i] += frameTimes[i];
        g_profilerLongestWork = std::max(g_profilerLongestWork, frameTimes[FRAME_TIME_WORK]);
        g_profilerFrameTimeFrames++;
    }
#endif

    g_presentProfiler.Reset();
}

int32_t Video::FrameRateLimit()
{
    const int32_t limit = Config::FPS >= FPS_MIN && Config::FPS < FPS_MAX ? int32_t(Config::FPS) : 0;
#if defined(__SWITCH__)
    // Frame generation holds the game to the frames that it shows twice (30, 25 or 20 a second).
    if (const int32_t held = lsfg_port::g_heldFrameRate.load(std::memory_order_relaxed); held > 0 && (limit == 0 || held < limit))
        return held;
#endif
    return limit;
}

void Video::StartPipelinePrecompilation()
{
    g_shouldPrecompilePipelines = true;
}

#if !defined(__SWITCH__)
static void SetRootDescriptor(const UploadAllocation& allocation, size_t index)
{
    g_commandLists[g_frame]->setGraphicsRootDescriptor(allocation.buffer->at(allocation.offset), index);
}
#endif

// A block of the game's constants (0 vertex, 1 pixel, 2 shared) for the next draws.
static void SetConstantsForDraw(const UploadAllocation& allocation, size_t index)
{
#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    g_constantsUboBinding.Record(index, allocation);
#else
    SetRootDescriptor(allocation, index);
#endif
}

#if defined(__SWITCH__)
// SwitchPresentOnRenderThread: what Present does after the frame is submitted, on the render thread right after
// the submission (the D3D thread has gone on to its next frame): present the image, move to the next frame slot
// and wait for the GPU to finish the frame that used it last, reset that slot's allocators and the render state,
// acquire the next image. The next frame's commands (BeginCommandList first) wait in the queue meanwhile.
static void PresentOnRenderThread()
{
    auto lap = std::chrono::steady_clock::now();
    double times[FRAME_TIME_COUNT]{};

    if (g_swapChainValid && !g_frameGeneration.frame) // (Else LSFG's thread presents.)
    {
        RenderCommandSemaphore* signalSemaphores[] = { g_renderSemaphores[g_frame].get() };
        g_swapChainValid = g_swapChain->present(g_backBufferIndex, signalSemaphores, std::size(signalSemaphores));
    }
    times[FRAME_TIME_PRESENT] = FrameTimeLap(lap);

    g_frame = g_nextFrame;
    g_nextFrame = (g_frame + 1) % NUM_FRAMES;

    if (g_commandListStates[g_frame])
    {
        g_frameFenceProfiler.Begin();
        g_queue->waitForCommandFence(g_commandFences[g_frame].get());
        g_frameFenceProfiler.End();
        g_commandListStates[g_frame] = false;

        // Update the GPU profiler with the results from the timestamps of the frame (see Present).
        g_queryPools[g_frame]->queryResults();
        const uint64_t* frameTimestamps = g_queryPools[g_frame]->getResults();
        const double gpuFrameTime = double(frameTimestamps[1] - frameTimestamps[0]) / 1000000.0;
        PassProfilerCollect(gpuFrameTime);
        DynamicSceneFrame(gpuFrameTime);
        g_gpuFrameProfiler.Set(gpuFrameTime);
    }

    g_dirtyStates = DirtyStates(true);
    g_uploadAllocators[g_frame].reset();
    g_triangleFanIndexData.reset();
    g_quadIndexData.reset();
    times[FRAME_TIME_GPU] = FrameTimeLap(lap);

    CheckSwapChain();
    times[FRAME_TIME_ACQUIRE] = FrameTimeLap(lap);

    {
        std::lock_guard lock(g_frameTimesMutex);
        for (uint32_t i = 0; i < FRAME_TIME_COUNT; i++)
            g_profilerFrameTimes[i] += times[i];
    }

    g_presentTailsDone.fetch_add(1, std::memory_order_acq_rel);
    g_presentTailsDone.notify_all();
}
#endif

#if defined(__SWITCH__)
// SwitchFrameDumpEvery: a picture is copied into the frame's own buffer and written once the frame's fence has passed.
struct FrameDump
{
    std::unique_ptr<RenderBuffer> buffer;
    uint32_t width = 0;
    uint32_t height = 0;
    uint32_t rowWidth = 0;
    uint64_t number = 0;
    bool waiting = false;
};

static constexpr const char* FRAME_DUMP_NAMES[] = { "frame", "final", "small", "large", "before", "after" };
static FrameDump g_frameDumps[NUM_FRAMES][std::size(FRAME_DUMP_NAMES)]; // The game's picture, the shown one; the upscaler's two, the anti-aliasing's two.
static uint64_t g_frameDumpFrame;
static uint32_t g_frameDumpCount;
static uint64_t FrameDumpNumber() { return g_frameDumpFrame; }

static bool FrameDumpDue()
{
    return Config::SwitchFrameDumpEvery > 0 && g_frameDumpCount < 60 && g_frameDumpFrame % uint64_t(Config::SwitchFrameDumpEvery) == 0;
}

static void RecordFrameDump(uint32_t which, RenderTexture* texture, uint32_t width, uint32_t height)
{
    auto& dump = g_frameDumps[g_frame][which];
    const uint32_t rowWidth = (width + 63) & ~63u;
    if (dump.buffer == nullptr || dump.rowWidth * dump.height != rowWidth * height)
        dump.buffer = g_device->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(rowWidth) * height * 4));

    dump.width = width;
    dump.height = height;
    dump.rowWidth = rowWidth;
    dump.number = g_frameDumpFrame;
    dump.waiting = true;
    if (which == 1 && !g_gpuPhases.empty())
        fprintf(stderr, "[frame dump] %06llu: phase %s\n", (unsigned long long)g_frameDumpFrame, g_gpuPhases[g_gpuPhase].c_str());

    auto& commandList = g_commandLists[g_frame];
    commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture, RenderTextureLayout::COPY_SOURCE));
    commandList->copyTextureRegion(
        RenderTextureCopyLocation::PlacedFootprint(dump.buffer.get(), BACKBUFFER_FORMAT, width, height, 1, rowWidth),
        RenderTextureCopyLocation::Subresource(texture));
}

// The frame's previous use of its command list is finished.
static void WriteFrameDumps()
{
    for (uint32_t which = 0; which < std::size(FRAME_DUMP_NAMES); which++)
    {
        auto& dump = g_frameDumps[g_frame][which];
        if (!dump.waiting)
            continue;
        dump.waiting = false;

        const auto folder = GetUserPath() / "frames";
        std::error_code ec;
        std::filesystem::create_directories(folder, ec);
        FILE* file = fopen((folder / fmt::format("{}_{:06}.bmp", FRAME_DUMP_NAMES[which], dump.number)).string().c_str(), "wb");
        if (file == nullptr)
            continue;

        // 32 bits a pixel, top row first; the masks name the channels' order (BI_BITFIELDS).
        const bool rgba = BACKBUFFER_FORMAT == RenderFormat::R8G8B8A8_UNORM;
        const uint32_t header[16] =
        {
            54 + 12 + dump.width * dump.height * 4, 0, 54 + 12, 40, dump.width, 0u - dump.height, 1 | (32 << 16), 3,
            dump.width * dump.height * 4, 2835, 2835, 0, 0, rgba ? 0xFFu : 0xFF0000u, 0xFF00, rgba ? 0xFF0000u : 0xFFu
        };
        fwrite("BM", 1, 2, file);
        fwrite(header, 1, sizeof(header), file);
        const RenderRange everything(0, uint64_t(dump.rowWidth) * dump.height * 4);
        const auto* pixels = reinterpret_cast<const uint8_t*>(dump.buffer->map(0, &everything));
        for (uint32_t y = 0; y < dump.height && pixels != nullptr; y++)
            fwrite(pixels + size_t(y) * dump.rowWidth * 4, 4, dump.width, file);
        dump.buffer->unmap(0, nullptr);
        fclose(file);
    }
}
#endif

static void ProcExecuteCommandList(const RenderCommand& cmd)
{    
#if defined(__SWITCH__)
    HeldDrawsBeforeOverlay();
    const bool frameDumpDue = FrameDumpDue();
    if (g_sceneOnly.watch)
        SceneOnlyEndFrame();
#endif
    if (g_swapChainValid)
    {
        RenderTexture* swapChainTexture = OutputTexture();
#if defined(__SWITCH__)
        const auto outputLayout = g_frameGeneration.frame ? RenderTextureLayout::COPY_SOURCE : RenderTextureLayout::PRESENT;
#else
        const auto outputLayout = RenderTextureLayout::PRESENT;
#endif
        if (g_backBuffer->texture == g_intermediaryBackBufferTexture.get())
        {
            bool xboxColorCorrection = Config::XboxColorCorrection;
            float brightness = Config::Brightness;
            uint32_t viewportWidth = Video::s_viewportWidth;
            uint32_t viewportHeight = Video::s_viewportHeight;
#if defined(__SWITCH__)
            if (cmd.executeCommandList.captured)
            {
                xboxColorCorrection = cmd.executeCommandList.xboxColorCorrection;
                brightness = cmd.executeCommandList.brightness;
                viewportWidth = cmd.executeCommandList.viewportWidth;
                viewportHeight = cmd.executeCommandList.viewportHeight;
            }
#endif

            const GammaPassConstants constants = GammaConstantsFor(xboxColorCorrection, brightness, viewportWidth, viewportHeight);

            auto &framebuffer = g_backBuffer->framebuffers[swapChainTexture];
            if (!framebuffer)
            {
                RenderFramebufferDesc desc;
                desc.colorAttachments = const_cast<const RenderTexture **>(&swapChainTexture);
                desc.colorAttachmentsCount = 1;
                framebuffer = g_device->createFramebuffer(desc);
            }

            RenderTextureBarrier srcBarriers[] =
            {
                RenderTextureBarrier(g_intermediaryBackBufferTexture.get(), RenderTextureLayout::SHADER_READ),
                RenderTextureBarrier(swapChainTexture, RenderTextureLayout::COLOR_WRITE)
            };

            auto &commandList = g_commandLists[g_frame];
#if defined(__SWITCH__)
            if (frameDumpDue)
                RecordFrameDump(0, g_intermediaryBackBufferTexture.get(), g_intermediaryBackBufferTextureWidth, g_intermediaryBackBufferTextureHeight);
#endif
            commandList->barriers(RenderBarrierStage::GRAPHICS, srcBarriers, std::size(srcBarriers));
            commandList->setGraphicsPipelineLayout(g_pipelineLayout.get());
            commandList->setPipeline(g_gammaCorrectionPipeline.get());
            commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
#if defined(__SWITCH__)
            commandList->setGraphicsPushConstants(0, &constants, 0, sizeof(constants));
#else
            SetRootDescriptor(g_uploadAllocators[g_frame].allocate<false>(&constants, sizeof(constants), 0x100), 2);
#endif
            commandList->setFramebuffer(framebuffer.get());
            commandList->setViewports(RenderViewport(0.0f, 0.0f, g_swapChain->getWidth(), g_swapChain->getHeight()));
            commandList->setScissors(RenderRect(0, 0, g_swapChain->getWidth(), g_swapChain->getHeight()));
#if defined(__SWITCH__)
            // [Switch] SwitchSingleCopyTriangle: copy_vs builds one triangle over the whole target from
            // vertices 0-2; vertices 3-5 made a second one that covered half of it again.
            commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);
#else
            commandList->drawInstanced(6, 1, 0, 0);
#endif
#if defined(__SWITCH__)
            if (frameDumpDue)
                RecordFrameDump(1, swapChainTexture, g_swapChain->getWidth(), g_swapChain->getHeight());
#endif
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(swapChainTexture, outputLayout));
        }
        else
        {
            AddBarrier(g_backBuffer, outputLayout);
            FlushBarriers();
        }
    }

    auto &commandList = g_commandLists[g_frame];
#if defined(__SWITCH__)
    g_frameDumpCount += frameDumpDue;
    g_frameDumpFrame++;
    AdvanceInputScript(g_frameDumpFrame);
    AdvanceMissTrace(g_frameDumpFrame);
    FlushStreamingBuffers(commandList.get());
    PrepassClose(PREPASS_CLOSE_END);
    HalfLayersClose();
    PassProfilerEndFrame();
    FrameLogEnd();
    FinishConditionalCopies();
#endif
    commandList->writeTimestamp(g_queryPools[g_frame].get(), 1);
    commandList->end();
#if defined(__SWITCH__)
    if (plume::g_deko3dTrace)
    {
        plume::g_deko3dTrace = false;
        fprintf(stderr, "[deko3d] frame %llu: %s\n", (unsigned long long)(g_frameDumpFrame - 1), plume::Deko3DTraceTake().c_str());
    }
#endif
#if defined(__SWITCH__)
    g_commandListOpen = false;

    // SwitchPresentOnRenderThread: every command of the frame is recorded; the D3D thread may go on.
    const bool pipelined = cmd.executeCommandList.pipelined;
    if (pipelined && !cmd.executeCommandList.captured)
    {
        g_recordedCommandList = true;
        g_recordedCommandList.notify_one();
    }
#endif

#if defined(__SWITCH__)
    // SwitchDepthPrepass: a frame of three lists, in their order.
    const RenderCommandList *commandLists[3];
    const uint32_t commandListCount = PrepassFrameLists(commandList.get(), commandLists);
#else
    const RenderCommandList *commandLists[] = { commandList.get() };
    const uint32_t commandListCount = std::size(commandLists);
#endif

    if (g_swapChainValid)
    {
        RenderCommandSemaphore *waitSemaphores[] = { g_acquireSemaphores[g_frame].get() };
        RenderCommandSemaphore *signalSemaphores[] = { g_renderSemaphores[g_frame].get() };

#if defined(__SWITCH__)
        if (g_frameGeneration.frame)
            FrameGenerationBeforeSubmit();
#endif

        g_queue->executeCommandLists(
            commandLists, commandListCount,
            waitSemaphores, std::size(waitSemaphores),
            signalSemaphores, std::size(signalSemaphores),
            g_commandFences[g_frame].get());

#if defined(__SWITCH__)
        if (g_frameGeneration.frame)
            FrameGenerationSubmit();
#endif
    }
    else
    {
        g_queue->executeCommandLists(commandLists, commandListCount, nullptr, 0, nullptr, 0, g_commandFences[g_frame].get());
    }

    g_commandListStates[g_frame] = true;

#if defined(__SWITCH__)
    if (pipelined)
    {
        PresentOnRenderThread();
        return;
    }
#endif

    g_executedCommandList = true;
    g_executedCommandList.notify_one();
}

static void ProcBeginCommandList(const RenderCommand& cmd)
{
#if defined(__SWITCH__)
    WriteFrameDumps();
#endif
    DestructTempResources();
#if defined(__SWITCH__)
    // The back end's own account of a saved frame: draws, clears, target binds, barriers (Deko3DTraceToken).
    plume::g_deko3dTrace = FrameDumpDue();
#endif
    BeginCommandList();
#if defined(__SWITCH__)
    FrameLogBegin();
    g_commandListOpen = true;
    g_vertexConstantBytesUploaded = 0;
    g_pixelConstantBytesUploaded = 0;
    g_lastColorSurface = nullptr;
    g_lastDepthSurface = nullptr;
    g_deadCopyWaitBudgetUs = DEAD_COPY_WAIT_FRAME_US;
#endif

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    // New command buffer: nothing is bound, and every block is re-uploaded (all states are dirty).
    g_constantsUboBinding = {};
#endif
#if defined(__SWITCH__)
    g_pushedConstants.BeginList(g_device.get());
#endif

}

static GuestSurface* GetBackBuffer() 
{
    g_backBuffer->AddRef();
    return g_backBuffer;
}

void Video::ComputeViewportDimensions()
{
    uint32_t width = g_swapChain->getWidth();
    uint32_t height = g_swapChain->getHeight();
    float aspectRatio = float(width) / float(height);

    switch (Config::AspectRatio)
    {
    case EAspectRatio::Wide:
    {
        if (aspectRatio > WIDE_ASPECT_RATIO)
        {
            s_viewportWidth = height * 16 / 9;
            s_viewportHeight = height;
        }
        else
        {
            s_viewportWidth = width;
            s_viewportHeight = width * 9 / 16;
        }

        break;
    }

    case EAspectRatio::Narrow:
    case EAspectRatio::OriginalNarrow:
    {
        if (aspectRatio > NARROW_ASPECT_RATIO)
        {
            s_viewportWidth = height * 4 / 3;
            s_viewportHeight = height;
        }
        else
        {
            s_viewportWidth = width;
            s_viewportHeight = width * 3 / 4;
        }

        break;
    }

    default:
        s_viewportWidth = width;
        s_viewportHeight = height;
        break;
    }

    AspectRatioPatches::ComputeOffsets();
}

// The scene's size, which the game makes its targets for (SetResolution): the screen's, by Resolution Scale, or by
// SwitchSceneScale in its place.
static uint32_t SceneSide(uint32_t screen)
{
#if defined(__SWITCH__)
    const float scale = g_sceneScale.load(std::memory_order_relaxed);
    if (deko3d_port::scene_scale::On(scale))
        return deko3d_port::scene_scale::Side(screen, scale);
    return deko3d_port::scene_scale::OptionSide(screen, Config::ResolutionScale);
#else
    return uint32_t(round(screen * Config::ResolutionScale));
#endif
}

uint32_t Video::SceneWidth()
{
    return SceneSide(s_viewportWidth);
}

uint32_t Video::SceneHeight()
{
    return SceneSide(s_viewportHeight);
}

#if defined(__SWITCH__)
// On the game's thread, the render thread waiting: the game makes its targets anew at the next frame (sub_8258CAE0).
static void SetSceneScale(float key)
{
    const float scale = deko3d_port::scene_scale::Effective(key);
    if (g_sceneScale.exchange(scale, std::memory_order_relaxed) == scale)
        return;

    g_needsResize = true;
    fprintf(stderr, "[scene scale] %.3f: %ux%u on a screen of %ux%u\n", scale, Video::SceneWidth(), Video::SceneHeight(),
        Video::s_viewportWidth, Video::s_viewportHeight);
}
#endif

static RenderFormat ConvertFormat(uint32_t format)
{
    switch (format)
    {
    case D3DFMT_A16B16G16R16F:
    case D3DFMT_A16B16G16R16F_2:
        return RenderFormat::R16G16B16A16_FLOAT;
    case D3DFMT_A8B8G8R8:
    case D3DFMT_A8R8G8B8:
    case D3DFMT_X8R8G8B8:
        return RenderFormat::R8G8B8A8_UNORM;
    case D3DFMT_D24FS8:
    case D3DFMT_D24S8:
        return RenderFormat::D32_FLOAT;
    case D3DFMT_G16R16F:
    case D3DFMT_G16R16F_2:
        return RenderFormat::R16G16_FLOAT;
    case D3DFMT_INDEX16:
        return RenderFormat::R16_UINT;
    case D3DFMT_INDEX32:
        return RenderFormat::R32_UINT;
    case D3DFMT_L8:
    case D3DFMT_L8_2:
        return RenderFormat::R8_UNORM;
    default:
        assert(false && "Unknown format");
        return RenderFormat::R16G16B16A16_FLOAT;
    }
}

static GuestTexture* CreateTexture(uint32_t width, uint32_t height, uint32_t depth, uint32_t levels, uint32_t usage, uint32_t format, uint32_t pool, uint32_t type) 
{
    const auto texture = g_userHeap.AllocPhysical<GuestTexture>(type == 17 ? ResourceType::VolumeTexture : ResourceType::Texture);

    RenderTextureDesc desc;
    desc.dimension = texture->type == ResourceType::VolumeTexture ? RenderTextureDimension::TEXTURE_3D : RenderTextureDimension::TEXTURE_2D;
    desc.width = width;
    desc.height = height;
    desc.depth = depth;
    desc.mipLevels = levels;
    desc.arraySize = 1;
    desc.format = ConvertFormat(format);
#if defined(__SWITCH__)
    desc.format = SceneImageFormat(desc.format, usage != 0, texture->type == ResourceType::Texture && levels == 1 && depth <= 1, width, height);
#endif

    if (desc.format == RenderFormat::D32_FLOAT)
        desc.flags = RenderTextureFlag::DEPTH_TARGET;
    else if (usage != 0)
        desc.flags = RenderTextureFlag::RENDER_TARGET;
    else
        desc.flags = RenderTextureFlag::NONE;

    texture->textureHolder = g_device->createTexture(desc);
    texture->texture = texture->textureHolder.get();

    RenderTextureViewDesc viewDesc;
    viewDesc.format = desc.format;
    viewDesc.dimension = texture->type == ResourceType::VolumeTexture ? RenderTextureViewDimension::TEXTURE_3D : RenderTextureViewDimension::TEXTURE_2D;
    viewDesc.mipLevels = levels;

    switch (format)
    {
    case D3DFMT_D24FS8:
    case D3DFMT_D24S8:
    case D3DFMT_L8:
    case D3DFMT_L8_2:
        viewDesc.componentMapping = RenderComponentMapping(RenderSwizzle::R, RenderSwizzle::R, RenderSwizzle::R, RenderSwizzle::ONE);
        break;

    case D3DFMT_X8R8G8B8:
        viewDesc.componentMapping = RenderComponentMapping(RenderSwizzle::G, RenderSwizzle::B, RenderSwizzle::A, RenderSwizzle::ONE);
        break;
    }

    texture->textureView = texture->texture->createTextureView(viewDesc);

    texture->width = width;
    texture->height = height;
    texture->depth = depth;
    texture->format = desc.format;
    texture->viewDimension = viewDesc.dimension;
    texture->descriptorIndex = g_textureDescriptorAllocator.allocate();

    SetTextureDescriptor(g_textureDescriptorSet, texture->descriptorIndex, texture->texture, width, height, RenderTextureLayout::SHADER_READ, texture->textureView.get(),
        texture->type == ResourceType::VolumeTexture ? 0 : levels);

#if defined(__SWITCH__)
    // A single-level 2D render target texture is created exactly like a surface of its format and size
    // (same flags, hence the same image), so a surface's image can take its place (TryResolveHandOver).
    texture->viewDesc = viewDesc;
    texture->handOverCapable = texture->type == ResourceType::Texture && levels == 1 && depth <= 1 &&
        desc.flags != RenderTextureFlag::NONE;
#endif
   
#ifdef _DEBUG 
    texture->texture->setName(fmt::format("Texture {:X}", g_memory.MapVirtual(texture)));
#endif

    return texture;
}

static RenderHeapType GetBufferHeapType()
{
    return g_capabilities.gpuUploadHeap ? RenderHeapType::GPU_UPLOAD : RenderHeapType::DEFAULT;
}

static GuestBuffer* CreateVertexBuffer(uint32_t length) 
{
    auto buffer = g_userHeap.AllocPhysical<GuestBuffer>(ResourceType::VertexBuffer);
    buffer->buffer = g_device->createBuffer(RenderBufferDesc::VertexBuffer(length, GetBufferHeapType(), RenderBufferFlag::INDEX));
    buffer->dataSize = length;
#ifdef _DEBUG 
    buffer->buffer->setName(fmt::format("Vertex Buffer {:X}", g_memory.MapVirtual(buffer)));
#endif
    return buffer;
}

static GuestBuffer* CreateIndexBuffer(uint32_t length, uint32_t, uint32_t format)
{
    auto buffer = g_userHeap.AllocPhysical<GuestBuffer>(ResourceType::IndexBuffer);
    buffer->buffer = g_device->createBuffer(RenderBufferDesc::IndexBuffer(length, GetBufferHeapType()));
    buffer->dataSize = length;
    buffer->format = ConvertFormat(format);
    buffer->guestFormat = format;
#ifdef _DEBUG 
    buffer->buffer->setName(fmt::format("Index Buffer {:X}", g_memory.MapVirtual(buffer)));
#endif
    return buffer;
}

static GuestSurface* CreateSurface(uint32_t width, uint32_t height, uint32_t format, uint32_t multiSample) 
{
    RenderTextureDesc desc;
    desc.dimension = RenderTextureDimension::TEXTURE_2D;
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arraySize = 1;
    desc.multisampling.sampleCount = multiSample != 0 && Config::AntiAliasing != EAntiAliasing::None ? int32_t(Config::AntiAliasing.Value) : RenderSampleCount::COUNT_1;
    desc.format = ConvertFormat(format);
#if defined(__SWITCH__)
    desc.format = SceneImageFormat(desc.format, true, true, width, height);
#endif
    desc.flags = desc.format == RenderFormat::D32_FLOAT ? RenderTextureFlag::DEPTH_TARGET : RenderTextureFlag::RENDER_TARGET;

    auto surface = g_userHeap.AllocPhysical<GuestSurface>(desc.format == RenderFormat::D32_FLOAT ? 
        ResourceType::DepthStencil : ResourceType::RenderTarget);

    surface->textureHolder = g_device->createTexture(desc);
    surface->texture = surface->textureHolder.get();
    surface->width = width;
    surface->height = height;
    surface->format = desc.format;
    surface->guestFormat = format;
    surface->sampleCount = desc.multisampling.sampleCount;

    RenderTextureViewDesc viewDesc;
    viewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
    viewDesc.format = desc.format;
    viewDesc.mipLevels = 1;
    surface->textureView = surface->textureHolder->createTextureView(viewDesc);
    surface->descriptorIndex = g_textureDescriptorAllocator.allocate();
    SetTextureDescriptor(g_textureDescriptorSet, surface->descriptorIndex, surface->textureHolder.get(), width, height, RenderTextureLayout::SHADER_READ, surface->textureView.get(),
        desc.multisampling.sampleCount == RenderSampleCount::COUNT_1 ? 1 : 0);

#if defined(__SWITCH__)
    g_liveSurfaces.emplace(surface);
#endif

#ifdef _DEBUG 
    surface->texture->setName(fmt::format("{} {:X}", desc.flags & RenderTextureFlag::RENDER_TARGET ? "Render Target" : "Depth Stencil", g_memory.MapVirtual(surface)));
#endif

    return surface;
}

#if defined(__SWITCH__)
// SwitchFsr3: a draw into a scene of the whole size against a depth buffer of one sample, by a vertex shader that turns
// positions (not a full-screen pass: those keep their pixels). Its projection and view are counted, and it is shifted.
static void NoteTemporalDraw()
{
    auto& t = g_temporal;
    const GuestSurface* const depth = g_depthStencil;
    const GuestShader* const shader = g_pipelineState.vertexShader;
    bool shifted = false;
    if (depth != nullptr && depth->sampleCount == RenderSampleCount::COUNT_1 && depth->width == Video::SceneWidth() &&
        depth->height == Video::SceneHeight() && g_viewport.x == 0.0f && g_viewport.y == 0.0f && g_viewport.width == float(depth->width) &&
        g_viewport.height == float(depth->height) && shader != nullptr && shader->shaderCacheEntry != nullptr &&
        (shader->shaderCacheEntry->flags & SHADER_FLAG_POSITION_PASS_THROUGH) == 0)
    {
        shifted = t.camera.Note(depth, (g_pipelineState.specConstants & SPEC_CONSTANT_REVERSE_Z) != 0, g_vertexShaderConstants) && t.jittered;
    }
    if (shifted != t.shifted)
    {
        t.shifted = shifted;
        g_dirtyStates.viewport = true;
    }
}
#endif

static void FlushViewport()
{
    auto& commandList = g_commandLists[g_frame];

    if (g_dirtyStates.viewport)
    {
        auto viewport = g_viewport;

        if (viewport.minDepth > viewport.maxDepth)
            std::swap(viewport.minDepth, viewport.maxDepth);

#if defined(__SWITCH__)
        if (g_temporal.shifted)
        {
            viewport.x += g_temporal.jitter[0];
            viewport.y += g_temporal.jitter[1];
        }
#endif

        commandList->setViewports(viewport);

        g_dirtyStates.viewport = false;
    }

    if (g_dirtyStates.scissorRect)
    {
        auto scissorRect = g_scissorTestEnable ? g_scissorRect : RenderRect(
            g_viewport.x,
            g_viewport.y,
            g_viewport.x + g_viewport.width,
            g_viewport.y + g_viewport.height);

        commandList->setScissors(scissorRect);

        g_dirtyStates.scissorRect = false;
    }
}

static void StretchRect(GuestDevice* device, uint32_t flags, uint32_t, GuestTexture* texture)
{
    RenderCommand cmd;
    cmd.type = RenderCommandType::StretchRect;
    cmd.stretchRect.flags = flags;
    cmd.stretchRect.texture = texture;
    EnqueueRenderCommand(cmd);
}

static void SetTextureInRenderThread(uint32_t index, GuestTexture* texture);
static void SetSurface(uint32_t index, GuestSurface* surface);

static void ProcStretchRect(const RenderCommand& cmd)
{
    const auto& args = cmd.stretchRect;

    const bool isDepthStencil = (args.flags & 0x4) != 0;
    const auto surface = isDepthStencil ? g_depthStencil : g_renderTarget;
#if defined(__SWITCH__)
    PrepassClose(PREPASS_CLOSE_RESOLVE);
    HalfLayersClose();
    HeldDrawsBeforeResolve(surface);
    FrameLogResolve(surface, args.texture);
    if (g_sceneOnly.apart && surface == g_backBuffer)
        SceneOnlyCannot("a copy of the back buffer behind the scene's");

    // SwitchDepthRestoreAlias: a resolve of the target reads its values (the copy first); SwitchSubmitTimeCopies: a
    // surface given a copy decided at submit is read.
    if (surface == g_depthAlias.target)
        MaterializeDepthAlias(false);
    NoteConditionalSurfaceUse(surface);
#endif

    // Erase previous pending command so it doesn't cause the texture to be overriden.
    if (args.texture->sourceSurface != nullptr)
        args.texture->sourceSurface->destinationTextures.erase(args.texture);

    args.texture->sourceSurface = surface;
    surface->destinationTextures.emplace(args.texture);
#if defined(__SWITCH__)
    args.texture->pendingCarried = false;

    // SwitchSubmitTimeCopies: a colour resolve rewrites every texel of the texture before its own image can be read
    // again (until then its slots sample the surface; the copy or hand-over comes before the surface changes, before
    // a CPU update of the texture, before a draw that samples it from a multisampled surface, or at the end of the
    // frame; render targets are destroyed only on the D3D thread, never between a frame's end and the next one's
    // start, where a pending resolve would be forgotten). A depth resolve still pending at the end of the frame is
    // dropped instead, so for depth only the copy itself counts.
    if (surface->format != RenderFormat::D32_FLOAT)
        NoteConditionalCopyRewrite(args.texture);
#endif

    // If the texture is assigned to any slots, set it again. This'll also push the barrier.
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        if (g_textures[i] == args.texture)
        {
            // Set the original texture for MSAA textures as they always get resolved.
            if (surface->sampleCount != RenderSampleCount::COUNT_1)
            {
                SetTextureInRenderThread(i, args.texture);
                g_pendingMsaaResolves.emplace(surface);
            }
            else
            {
                SetSurface(i, surface);
            }
        }
    }

    // Remember to clear later.
    g_pendingSurfaceCopies.emplace(surface);
}

static void SetDefaultViewport(GuestDevice* device, GuestSurface* surface)
{
    if (surface != nullptr)
    {
        SendRenderCommand([&](RenderCommand& cmd)
        {
            cmd.type = RenderCommandType::SetViewport;
            cmd.setViewport.x = 0.0f;
            cmd.setViewport.y = 0.0f;
            cmd.setViewport.width = float(surface->width);
            cmd.setViewport.height = float(surface->height);
            cmd.setViewport.minDepth = 0.0f;
            cmd.setViewport.maxDepth = 1.0f;
        });

        device->viewport.x = 0.0f;
        device->viewport.y = 0.0f;
        device->viewport.width = float(surface->width);
        device->viewport.height = float(surface->height);
        device->viewport.minZ = 0.0f;
        device->viewport.maxZ = 1.0f;
    }
}

static void SetRenderTarget(GuestDevice* device, uint32_t index, GuestSurface* renderTarget) 
{
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetRenderTarget;
        cmd.setRenderTarget.renderTarget = renderTarget;
    });

    SetDefaultViewport(device, renderTarget);
}

static void ProcSetRenderTarget(const RenderCommand& cmd)
{
    const auto& args = cmd.setRenderTarget;

    SetDirtyValue(g_dirtyStates.renderTargetAndDepthStencil, g_renderTarget, args.renderTarget);
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.renderTargetFormat, args.renderTarget != nullptr ? args.renderTarget->format : RenderFormat::UNKNOWN);
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.sampleCount, args.renderTarget != nullptr ? args.renderTarget->sampleCount : RenderSampleCount::COUNT_1);

    // When alpha to coverage is enabled, update the alpha test mode as it's dependent on sample count.
    SetAlphaTestMode((g_pipelineState.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0);
}

static void SetDepthStencilSurface(GuestDevice* device, GuestSurface* depthStencil) 
{
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetDepthStencilSurface;
        cmd.setDepthStencilSurface.depthStencil = depthStencil;
    });

    SetDefaultViewport(device, depthStencil);
}

static void ProcSetDepthStencilSurface(const RenderCommand& cmd)
{
    const auto& args = cmd.setDepthStencilSurface;

    SetDirtyValue(g_dirtyStates.renderTargetAndDepthStencil, g_depthStencil, args.depthStencil);
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.depthStencilFormat, args.depthStencil != nullptr ? args.depthStencil->format : RenderFormat::UNKNOWN);
}

static bool PopulateBarriersForStretchRect(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    bool addedAny = false;

    for (const auto surface : { renderTarget, depthStencil })
    {
        if (surface != nullptr && !surface->destinationTextures.empty())
        {
            const bool multiSampling = surface->sampleCount != RenderSampleCount::COUNT_1;

            RenderTextureLayout srcLayout;
            RenderTextureLayout dstLayout;
            bool shaderResolve = true;

            if (multiSampling && g_hardwareResolve)
            {
                // Hardware depth resolve is only supported on D3D12 when programmable sample positions are available.
                bool hardwareDepthResolveAvailable = g_hardwareDepthResolve && !g_deko3d && g_capabilities.sampleLocations;

                if (surface->format != RenderFormat::D32_FLOAT || hardwareDepthResolveAvailable)
                {
                    srcLayout = RenderTextureLayout::RESOLVE_SOURCE;
                    dstLayout = RenderTextureLayout::RESOLVE_DEST;
                    shaderResolve = false;
                }
            }
            
            if (shaderResolve)
            {
                srcLayout = RenderTextureLayout::SHADER_READ;
                dstLayout = (surface->format == RenderFormat::D32_FLOAT ? RenderTextureLayout::DEPTH_WRITE : RenderTextureLayout::COLOR_WRITE);
            }

            AddBarrier(surface, srcLayout);

            for (const auto texture : surface->destinationTextures)
                AddBarrier(texture, dstLayout);

            addedAny = true;
        }
    }

    return addedAny;
}

static void ExecutePendingStretchRectCommands(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& commandList = g_commandLists[g_frame];

    for (const auto surface : { renderTarget, depthStencil })
    {
        if (surface != nullptr && !surface->destinationTextures.empty())
        {
            const bool multiSampling = surface->sampleCount != RenderSampleCount::COUNT_1;

            for (const auto texture : surface->destinationTextures)
            {
#if defined(__SWITCH__)
                PassProfilerCopy(surface, texture);
                texture->pendingCarried = false;
                NoteConditionalCopyRewrite(texture);
#endif
                bool shaderResolve = true;

                if (multiSampling && g_hardwareResolve)
                {
                    bool hardwareDepthResolveAvailable = g_hardwareDepthResolve && !g_deko3d && g_capabilities.sampleLocations;

                    if (surface->format != RenderFormat::D32_FLOAT || hardwareDepthResolveAvailable)
                    {
                        if (surface->format == RenderFormat::D32_FLOAT)
                            commandList->resolveTextureRegion(texture->texture, 0, 0, surface->texture, nullptr, RenderResolveMode::MIN);
                        else
                            commandList->resolveTexture(texture->texture, surface->texture);

                        shaderResolve = false;
                    }
                }

                if (shaderResolve)
                {
                    RenderPipeline* pipeline = nullptr;

                    if (multiSampling)
                    {
                        uint32_t pipelineIndex = 0;

                        switch (surface->sampleCount)
                        {
                        case RenderSampleCount::COUNT_2:
                            pipelineIndex = 0;
                            break;
                        case RenderSampleCount::COUNT_4:
                            pipelineIndex = 1;
                            break;
                        case RenderSampleCount::COUNT_8:
                            pipelineIndex = 2;
                            break;
                        default:
                            assert(false && "Unsupported MSAA sample count");
                            break;
                        }

                        if (texture->format == RenderFormat::D32_FLOAT)
                        {
                            pipeline = g_resolveMsaaDepthPipelines[pipelineIndex].get();
                        }
                        else
                        {
                            auto& resolveMsaaColorPipeline = g_resolveMsaaColorPipelines[surface->format][pipelineIndex];
                            if (resolveMsaaColorPipeline == nullptr)
                            {
                                RenderGraphicsPipelineDesc desc;
                                desc.pipelineLayout = g_pipelineLayout.get();
                                desc.vertexShader = g_copyShader.get();
                                desc.pixelShader = g_resolveMsaaColorShaders[pipelineIndex].get();
                                desc.renderTargetFormat[0] = texture->format;
                                desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
                                desc.renderTargetCount = 1;
                                resolveMsaaColorPipeline = g_device->createGraphicsPipeline(desc);
                            }

                            pipeline = resolveMsaaColorPipeline.get();
                        }
                    }
                    else
                    {
                        if (texture->format == RenderFormat::D32_FLOAT)
                        {
                            pipeline = g_copyDepthPipeline.get();
                        }
                        else
                        {
                            auto& copyColorPipeline = g_copyColorPipelines[surface->format];
                            if (copyColorPipeline == nullptr)
                            {
                                RenderGraphicsPipelineDesc desc;
                                desc.pipelineLayout = g_pipelineLayout.get();
                                desc.vertexShader = g_copyShader.get();
                                desc.pixelShader = g_copyColorShader.get();
                                desc.renderTargetFormat[0] = texture->format;
                                desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
                                desc.renderTargetCount = 1;
                                copyColorPipeline = g_device->createGraphicsPipeline(desc);
                            }

                            pipeline = copyColorPipeline.get();
                        }
                    }

#if defined(__SWITCH__)
                    // SwitchSubmitTimeCopies: whether the copy draws anything is decided at submit.
                    uint32_t conditionalSlot = UINT32_MAX;
                    if (!multiSampling && CanCopyConditionally(texture))
                    {
                        conditionalSlot = BeginConditionalCopy(texture);
                        pipeline = ConditionalCopyPipeline(texture->format);
                    }
#endif

                    if (texture->framebuffer == nullptr)
                    {
                        if (texture->format == RenderFormat::D32_FLOAT)
                        {
                            RenderFramebufferDesc desc;
                            desc.depthAttachment = texture->texture;
                            texture->framebuffer = g_device->createFramebuffer(desc);
                        }
                        else
                        {
                            RenderFramebufferDesc desc;
                            desc.colorAttachments = const_cast<const RenderTexture**>(&texture->texture);
                            desc.colorAttachmentsCount = 1;
                            texture->framebuffer = g_device->createFramebuffer(desc);
                        }
                    }

                    if (g_framebuffer != texture->framebuffer.get())
                    {
                        commandList->setFramebuffer(texture->framebuffer.get());
                        g_framebuffer = texture->framebuffer.get();
#if defined(__SWITCH__)
                        if (texture->format == RenderFormat::D32_FLOAT)
                            SceneNoteDepthBound(texture->texture);
                        g_profilerFramebufferChanges++;
#endif
                    }

                    commandList->setPipeline(pipeline);
                    commandList->setViewports(RenderViewport(0.0f, 0.0f, float(texture->width), float(texture->height), 0.0f, 1.0f));
                    commandList->setScissors(RenderRect(0, 0, texture->width, texture->height));
#if defined(__SWITCH__)
                    if (conditionalSlot != UINT32_MAX)
                    {
                        PushConditionalCopyConstants(commandList.get(), surface->descriptorIndex, conditionalSlot);
                    }
                    else
#endif
                    commandList->setGraphicsPushConstants(0, &surface->descriptorIndex, 0, sizeof(uint32_t));
#if defined(__SWITCH__)
                    commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);
#else
                    commandList->drawInstanced(6, 1, 0, 0);
#endif

                    g_dirtyStates.renderTargetAndDepthStencil = true;
                    g_dirtyStates.viewport = true;
                    g_dirtyStates.pipelineState = true;
                    g_dirtyStates.scissorRect = true;

                    if (g_deko3d)
                    {
#if defined(__SWITCH__)
                        // SwitchCopyKeepsVertexConstants (from MarathonRecomp-NX): the block uploaded last is still bound and intact.
                        if (!g_copyKeepsVertexConstants)
#endif
                        g_dirtyStates.vertexShaderConstants = true;
                        g_dirtyStates.depthBias = true; // Static depth bias in copy pipeline invalidates dynamic depth bias.
                    }
                }

                texture->sourceSurface = nullptr;

                // Check if any texture slots had this texture assigned, and make it point back at the original texture.
                for (uint32_t i = 0; i < std::size(g_textures); i++)
                {
                    if (g_textures[i] == texture)
                        SetTextureInRenderThread(i, texture);
                }
            }

            surface->destinationTextures.clear();
        }
    }
}

#if defined(__SWITCH__)
// [Switch] SwitchKeepResolvesPending: a colour resolve still pending at the end of the frame stays
// pending instead of being copied then. The texture keeps sampling the surface directly, as it did all
// frame, and the copy is made when the surface is about to change (a draw into it, a clear, which may
// hand the image over instead, or its destruction) or the texture gets a CPU update. Every read sees
// the same texels as with the copy at the end of the frame. Not for the back buffer (its image changes
// every frame) nor multisampled surfaces.
static bool CanKeepResolvePending(const GuestSurface* surface)
{
    return surface != g_backBuffer && surface->textureHolder != nullptr && surface->sampleCount == RenderSampleCount::COUNT_1;
}

static void ExecutePendingResolvesOf(GuestSurface* surface, uint32_t trigger)
{
    if (surface->destinationTextures.empty())
        return;

    const bool depth = surface->format == RenderFormat::D32_FLOAT;
    g_resolveCopyTrigger = trigger;
    if (PopulateBarriersForStretchRect(depth ? nullptr : surface, depth ? surface : nullptr))
    {
        FlushBarriers();
        ExecutePendingStretchRectCommands(depth ? nullptr : surface, depth ? surface : nullptr);
    }
}

// Render thread, when the game releases a resource: no texture stays linked to a destroyed surface.
static void ForgetPendingResolves(GuestResource* resource)
{
    switch (resource->type)
    {
    case ResourceType::Texture:
    case ResourceType::VolumeTexture:
    {
        auto texture = reinterpret_cast<GuestTexture*>(resource);
        if (texture->sourceSurface != nullptr)
        {
            texture->sourceSurface->destinationTextures.erase(texture);
            texture->sourceSurface = nullptr;
        }
        break;
    }

    case ResourceType::RenderTarget:
    case ResourceType::DepthStencil:
    {
        auto surface = reinterpret_cast<GuestSurface*>(resource);
        if (!surface->destinationTextures.empty())
        {
            // The textures still read this surface: they get their copy before it goes.
            if (g_commandListOpen)
            {
                ExecutePendingResolvesOf(surface, PASS_PROFILER_COPIES_OTHER);
            }
            else
            {
                for (const auto texture : surface->destinationTextures)
                    texture->sourceSurface = nullptr;

                surface->destinationTextures.clear();
            }
        }

        g_pendingSurfaceCopies.erase(surface);
        g_pendingMsaaResolves.erase(surface);
        break;
    }

    default:
        break;
    }
}
#endif

static void ProcExecutePendingStretchRectCommands(const RenderCommand& cmd)
{
#if defined(__SWITCH__)
    HeldDrawsBeforeOverlay();
    g_resolveCopyTrigger = PASS_PROFILER_COPIES_AT_PRESENT;

    if (g_keepResolvesPending)
    {
        // The same test as below decides whether depth resolves are dropped (they are transient).
        bool foundAny = false;
        bool copyAny = false;
        for (const auto surface : g_pendingSurfaceCopies)
        {
            if (surface->format != RenderFormat::D32_FLOAT && !surface->destinationTextures.empty())
            {
                foundAny = true;
                if (!CanKeepResolvePending(surface))
                    copyAny |= PopulateBarriersForStretchRect(surface, nullptr);
            }
        }

        if (copyAny)
        {
            FlushBarriers();

            for (const auto surface : g_pendingSurfaceCopies)
            {
                if (surface->format != RenderFormat::D32_FLOAT && !CanKeepResolvePending(surface))
                    ExecutePendingStretchRectCommands(surface, nullptr);
            }
        }

        for (const auto surface : g_pendingSurfaceCopies)
        {
            if (surface->format == RenderFormat::D32_FLOAT)
            {
                if (foundAny)
                {
                    g_profilerDepthDropped += surface->destinationTextures.size();

                    for (const auto texture : surface->destinationTextures)
                        texture->sourceSurface = nullptr;

                    surface->destinationTextures.clear();
                }
            }
            else
            {
                g_profilerCopiesKept += surface->destinationTextures.size();

                for (const auto texture : surface->destinationTextures)
                    texture->pendingCarried = true;
            }
        }

        g_pendingSurfaceCopies.clear();
        g_pendingMsaaResolves.clear();
        return;
    }
#endif

    bool foundAny = false;

    for (const auto surface : g_pendingSurfaceCopies)
    {
        // Depth stencil textures in this game are guaranteed to be transient.
        if (surface->format != RenderFormat::D32_FLOAT)
            foundAny |= PopulateBarriersForStretchRect(surface, nullptr);
    }

    if (foundAny)
    {
        FlushBarriers();

        for (const auto surface : g_pendingSurfaceCopies)
        {
            if (surface->format != RenderFormat::D32_FLOAT)
                ExecutePendingStretchRectCommands(surface, nullptr);
#if defined(__SWITCH__)
            else
                g_profilerDepthDropped += surface->destinationTextures.size();
#endif

            for (const auto texture : surface->destinationTextures)
                texture->sourceSurface = nullptr;

            surface->destinationTextures.clear();
        }
    }

    g_pendingSurfaceCopies.clear();
    g_pendingMsaaResolves.clear();
}

static void SetFramebuffer(GuestSurface* renderTarget, GuestSurface* depthStencil, bool settingForClear)
{
#if defined(__SWITCH__)
    // SwitchReadOnlyDepthSampling: a framebuffer with the depth buffer attached read-only is one of its own (its key
    // tagged with bit 0: a texture pointer is never odd), selected again when draws switch between the two. (Any other
    // binding of a framebuffer marks the targets dirty, so this needs only the last draw's choice.)
    const bool depthReadOnly = g_depthReadOnly && depthStencil != nullptr && !settingForClear;
    if (!settingForClear && depthReadOnly != g_lastFramebufferDepthReadOnly)
        g_dirtyStates.renderTargetAndDepthStencil = true;
#endif

    if (settingForClear || g_dirtyStates.renderTargetAndDepthStencil)
    {
        GuestSurface* framebufferContainer = nullptr;
        RenderTexture* framebufferKey = nullptr;

        if (renderTarget != nullptr && depthStencil != nullptr)
        {
            framebufferContainer = depthStencil; // Backbuffer texture changes per frame so we can't use the depth stencil as the key.
            framebufferKey = renderTarget->texture;
        }
        else if (renderTarget != nullptr && depthStencil == nullptr)
        {
            framebufferContainer = renderTarget;
            framebufferKey = renderTarget->texture; // Backbuffer texture changes per frame so we can't assume nullptr for it.
        }
        else if (renderTarget == nullptr && depthStencil != nullptr)
        {
            framebufferContainer = depthStencil;
            framebufferKey = nullptr;
        }

        auto& commandList = g_commandLists[g_frame];

#if defined(__SWITCH__)
        if (depthReadOnly)
            framebufferKey = reinterpret_cast<RenderTexture*>(reinterpret_cast<uintptr_t>(framebufferKey) | 1);

        if (!settingForClear)
            g_lastFramebufferDepthReadOnly = depthReadOnly;
#endif

        if (framebufferContainer != nullptr)
        {
            auto& framebuffer = framebufferContainer->framebuffers[framebufferKey];

            if (framebuffer == nullptr)
            {
                RenderFramebufferDesc desc;

                if (renderTarget != nullptr)
                {
                    desc.colorAttachments = const_cast<const RenderTexture**>(&renderTarget->texture);
                    desc.colorAttachmentsCount = 1;
                }

                if (depthStencil != nullptr)
                    desc.depthAttachment = depthStencil->texture;

#if defined(__SWITCH__)
                desc.depthAttachmentReadOnly = depthReadOnly;
#endif
                framebuffer = g_device->createFramebuffer(desc);
            }

            if (g_framebuffer != framebuffer.get())
            {
#if defined(__SWITCH__)
                PassProfilerFramebuffer(renderTarget, depthStencil);
                SceneNoteDepthBound(depthStencil != nullptr ? depthStencil->texture : nullptr);
                FrameLogPass(renderTarget, depthStencil);
                g_profilerFramebufferChanges++;
#endif
                commandList->setFramebuffer(framebuffer.get());
                g_framebuffer = framebuffer.get();
            }
        }
        else if (g_framebuffer != nullptr)
        {
            commandList->setFramebuffer(nullptr);
            g_framebuffer = nullptr;
        }

        if (g_framebuffer != nullptr)
        {
            SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfPixelOffsetX, 1.0f / float(g_framebuffer->getWidth()));
            SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfPixelOffsetY, -1.0f / float(g_framebuffer->getHeight()));
        }

        g_dirtyStates.renderTargetAndDepthStencil = settingForClear;
    }
}

static void Clear(GuestDevice* device, uint32_t flags, uint32_t, be<float>* color, double z) 
{
    RenderCommand cmd;
    cmd.type = RenderCommandType::Clear;
    cmd.clear.flags = flags;
    cmd.clear.color[0] = color[0];
    cmd.clear.color[1] = color[1];
    cmd.clear.color[2] = color[2];
    cmd.clear.color[3] = color[3];
    cmd.clear.z = float(z);
    EnqueueRenderCommand(cmd);
}

#if defined(__SWITCH__)
// [Switch] SwitchResolveHandOver. A surface resolved into exactly one texture is about to be cleared
// completely: instead of copying the surface into the texture and clearing the surface, the texture
// takes the surface's image (which holds exactly what the copy would have written) and the surface
// takes the texture's old image, which the clear then overwrites entirely. Only when both images were
// created alike (same format, size, one level, same kind of target, one sample), so every later read
// and write sees the same texels as with the copy. The texture is sampled through a view made from its
// own view description (component mapping included); both get new descriptors, and the old views,
// descriptors and framebuffers stay alive until the frame's commands, which may use them, are done.
static bool CanHandOver(const GuestSurface* surface, const GuestTexture* texture)
{
    // (SwitchDepthRestoreAlias: neither image of an alias changes hands while it holds.)
    return CanKeepResolvePending(surface) && texture->handOverCapable && texture->textureHolder != nullptr && !LastCopyHasSwapImage(surface) &&
        surface != g_depthAlias.target && surface != g_depthAlias.source &&
        texture->patchedTexture == nullptr && texture->recreatedCubeMapTexture == nullptr && texture->width == surface->width &&
        texture->height == surface->height && texture->format == surface->format;
}

// The swap itself. Returns the surface's previous descriptor: a plain view of the image the texture now
// holds, valid until the frame's commands are done.
static uint32_t HandOverSurfaceImage(GuestSurface* surface, GuestTexture* texture)
{
    // SwitchSubmitTimeCopies: the texture's image is replaced (its old one goes to the surface, overwritten there); the
    // surface's image is read (it becomes the texture's).
    NoteConditionalCopyRewrite(texture);
    NoteConditionalSurfaceUse(surface);

    // Barriers still pending are keyed by image and stay right across the swap (each object's layout
    // moves with its image), so they go out with the caller's batch instead of one of their own.
    const uint32_t oldSurfaceDescriptor = surface->descriptorIndex;

    const uint32_t frame = g_frame;
    g_handOverViews[frame].push_back(std::move(surface->textureView));
    g_handOverViews[frame].push_back(std::move(texture->textureView));
    g_handOverDescriptors[frame].push_back(surface->descriptorIndex);
    g_handOverDescriptors[frame].push_back(texture->descriptorIndex);

    if (texture->framebuffer != nullptr)
    {
        if (g_framebuffer == texture->framebuffer.get())
            g_framebuffer = nullptr;

        g_handOverFramebuffers[frame].push_back(std::move(texture->framebuffer));
    }

    // A depth surface's cached framebuffers all name its image as their depth attachment. (A colour
    // surface's are keyed by its image, so they are simply not found for the new one.)
    if (surface->format == RenderFormat::D32_FLOAT)
    {
        for (auto& [key, framebuffer] : surface->framebuffers)
        {
            if (g_framebuffer == framebuffer.get())
                g_framebuffer = nullptr;

            g_handOverFramebuffers[frame].push_back(std::move(framebuffer));
        }

        surface->framebuffers.clear();
    }

    std::swap(surface->textureHolder, texture->textureHolder);
    std::swap(surface->texture, texture->texture);
    std::swap(surface->layout, texture->layout);
    texture->hadSurfaceImage = true;

    texture->textureView = texture->texture->createTextureView(texture->viewDesc);
    texture->descriptorIndex = g_textureDescriptorAllocator.allocate();
    SetTextureDescriptor(g_textureDescriptorSet, texture->descriptorIndex, texture->texture, texture->width, texture->height,
        RenderTextureLayout::SHADER_READ, texture->textureView.get(), 1);

    RenderTextureViewDesc surfaceViewDesc;
    surfaceViewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
    surfaceViewDesc.format = surface->format;
    surfaceViewDesc.mipLevels = 1;
    surface->textureView = surface->texture->createTextureView(surfaceViewDesc);
    surface->descriptorIndex = g_textureDescriptorAllocator.allocate();
    SetTextureDescriptor(g_textureDescriptorSet, surface->descriptorIndex, surface->texture, surface->width, surface->height,
        RenderTextureLayout::SHADER_READ, surface->textureView.get(), 1);

    texture->sourceSurface = nullptr;
    texture->pendingCarried = false;
    surface->destinationTextures.erase(texture);

    // Slots that read the texture through the surface now read the texture itself.
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        if (g_textures[i] == texture)
            SetTextureInRenderThread(i, texture);
    }

    g_dirtyStates.renderTargetAndDepthStencil = true;
    return oldSurfaceDescriptor;
}

static void TryResolveHandOver(GuestSurface* surface)
{
    if (surface->destinationTextures.size() != 1)
        return;

    GuestTexture* texture = *surface->destinationTextures.begin();
    if (!CanHandOver(surface, texture))
        return;

    HandOverSurfaceImage(surface, texture);
    g_profilerHandOvers++;
}

// [Switch] SwitchCoverageHandOver. A surface resolved into one texture is about to be drawn into, so today
// its pending copy is made first. When the draw neither blends nor leaves a channel of the target
// unwritten, only the pixels the draw does not write need the old contents: the texture takes the surface's
// image (the copy's exact result, as with a hand-over at a clear), the surface takes the texture's old
// image, and the draw also marks every pixel it writes with stencil 1 in a stencil buffer of the surface's
// size (cleared first; the pass has no depth buffer, so the colour output is untouched). Right after the
// draw, the pixels still at 0 (not covered, or discarded by the pixel shader) get the old contents with
// the same copy shader, from the image the texture now holds. Every pixel then holds exactly what the copy
// followed by the draw gave. A full-screen pass, the usual case, copies nothing: the fix-up is rejected by
// the stencil test before shading. The stencil variant of the draw's pipeline is compiled in the
// background; until it exists the copy is made as before.
struct CoverageStencil
{
    std::unique_ptr<RenderTexture> texture;
    RenderTextureLayout layout = RenderTextureLayout::UNKNOWN;
    uint32_t width = 0;
    uint32_t height = 0;
    // The reference the next hand-over writes (1-255). Each value is used by one hand-over between two
    // clears of the buffer, so the pixels holding the current one are exactly the ones its draw wrote:
    // the buffer is cleared only when it is new and when the values run out, not before every draw.
    uint32_t nextReference = 0;
};

struct CoverageFramebuffer
{
    const RenderTexture* colorImage;
    const CoverageStencil* stencil;
    std::unique_ptr<RenderFramebuffer> framebuffer;
};

struct CoverageFixup
{
    bool pending = false;
    bool clearStencil = false;
    uint32_t reference = 0;
    GuestSurface* surface = nullptr;
    CoverageStencil* stencil = nullptr;
    uint32_t sourceDescriptor = 0;
    RenderPipeline* drawPipeline = nullptr;
};

static std::vector<std::unique_ptr<CoverageStencil>> g_coverageStencils;
static std::vector<CoverageFramebuffer> g_coverageFramebuffers;
static ankerl::unordered_dense::map<RenderFormat, std::unique_ptr<RenderPipeline>> g_coverageFixupPipelines;
static ankerl::unordered_dense::set<XXH64_hash_t> g_coverageVariantsRequested;
static CoverageFixup g_coverageFixup;

static void EnqueueSwitchPipelineVariant(const PipelineState& pipelineState, XXH64_hash_t hash);
static void SanitizePipelineState(PipelineState& pipelineState);

static void ForgetCoverageFramebuffersOf(const RenderTexture* image)
{
    for (size_t i = 0; i < g_coverageFramebuffers.size();)
    {
        if (g_coverageFramebuffers[i].colorImage == image)
        {
            if (g_framebuffer == g_coverageFramebuffers[i].framebuffer.get())
                g_framebuffer = nullptr;

            g_coverageFramebuffers[i] = std::move(g_coverageFramebuffers.back());
            g_coverageFramebuffers.pop_back();
        }
        else
        {
            i++;
        }
    }
}

static CoverageStencil* GetCoverageStencil(uint32_t width, uint32_t height)
{
    for (auto& stencil : g_coverageStencils)
    {
        if (stencil->width == width && stencil->height == height)
            return stencil.get();
    }

    RenderTextureDesc desc;
    desc.dimension = RenderTextureDimension::TEXTURE_2D;
    desc.width = width;
    desc.height = height;
    desc.depth = 1;
    desc.mipLevels = 1;
    desc.arraySize = 1;
    desc.format = RenderFormat::S8_UINT;
    desc.flags = RenderTextureFlag::DEPTH_TARGET;

    auto stencil = std::make_unique<CoverageStencil>();
    stencil->texture = g_device->createTexture(desc);
    if (stencil->texture == nullptr)
        return nullptr;

    stencil->width = width;
    stencil->height = height;
    g_coverageStencils.push_back(std::move(stencil));
    fprintf(stderr, "Switch: %ux%u coverage stencil created (hand-overs at draws)\n", width, height);
    return g_coverageStencils.back().get();
}

static RenderFramebuffer* GetCoverageFramebuffer(const RenderTexture* colorImage, const CoverageStencil* stencil)
{
    for (auto& entry : g_coverageFramebuffers)
    {
        if (entry.colorImage == colorImage && entry.stencil == stencil)
            return entry.framebuffer.get();
    }

    RenderFramebufferDesc desc;
    desc.colorAttachments = const_cast<const RenderTexture**>(&colorImage);
    desc.colorAttachmentsCount = 1;
    desc.depthAttachment = stencil->texture.get();

    CoverageFramebuffer entry{ colorImage, stencil, g_device->createFramebuffer(desc) };
    g_coverageFramebuffers.push_back(std::move(entry));
    return g_coverageFramebuffers.back().framebuffer.get();
}

static RenderPipeline* GetCoverageFixupPipeline(RenderFormat format)
{
    auto& pipeline = g_coverageFixupPipelines[format];
    if (pipeline == nullptr)
    {
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_pipelineLayout.get();
        desc.vertexShader = g_copyShader.get();
        desc.pixelShader = g_copyColorShader.get();
        desc.renderTargetFormat[0] = format;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        desc.renderTargetCount = 1;
        desc.depthTargetFormat = RenderFormat::S8_UINT;
        desc.depthEnabled = false;
        desc.depthWriteEnabled = false;
        desc.stencilEnabled = true;
        desc.stencilReadMask = 0xFF;
        desc.stencilWriteMask = 0;
        desc.dynamicStencilReferenceEnabled = true; // The hand-over's reference: pixels not holding it.
        desc.stencilFrontFace.compareFunction = RenderComparisonFunction::NOT_EQUAL;
        desc.stencilBackFace = desc.stencilFrontFace;
        pipeline = g_device->createGraphicsPipeline(desc);
    }

    return pipeline.get();
}

// The colour channels a surface of this format stores (colour write mask bits).
static uint32_t FormatChannelMask(RenderFormat format)
{
    switch (format)
    {
    case RenderFormat::R8_UNORM:
    case RenderFormat::R32_FLOAT:
    case RenderFormat::R16_FLOAT:
        return 0x1;
    case RenderFormat::R16G16_FLOAT:
    case RenderFormat::R16G16_UNORM:
    case RenderFormat::R32G32_FLOAT:
        return 0x3;
    case RenderFormat::R11G11B10_FLOAT: // SwitchSceneR11G11B10
        return 0x7;
    case RenderFormat::R8G8B8A8_UNORM:
    case RenderFormat::B8G8R8A8_UNORM:
    case RenderFormat::R16G16B16A16_FLOAT:
    case RenderFormat::R16G16B16A16_UNORM:
    case RenderFormat::R32G32B32A32_FLOAT:
        return 0xF;
    default:
        return 0; // Unknown: not handed over.
    }
}

// Blending whose result does not depend on the target: both destination factors are zero and nothing
// else reads it (MIN/MAX ignore the factors, and the source factors must not name the destination).
// Only for UNORM targets, whose texels are finite: a zero factor times an infinity or NaN would not be 0.
static bool BlendIgnoresDestination(const PipelineState& state, RenderFormat format)
{
    switch (format)
    {
    case RenderFormat::R8_UNORM:
    case RenderFormat::R16G16_UNORM:
    case RenderFormat::R8G8B8A8_UNORM:
    case RenderFormat::B8G8R8A8_UNORM:
    case RenderFormat::R16G16B16A16_UNORM:
        break;
    default:
        return false;
    }

    auto readsDestination = [](RenderBlend blend)
        {
            return blend == RenderBlend::DEST_COLOR || blend == RenderBlend::INV_DEST_COLOR ||
                blend == RenderBlend::DEST_ALPHA || blend == RenderBlend::INV_DEST_ALPHA || blend == RenderBlend::SRC_ALPHA_SAT;
        };

    auto combinesLinearly = [](RenderBlendOperation operation)
        {
            return operation == RenderBlendOperation::ADD || operation == RenderBlendOperation::SUBTRACT ||
                operation == RenderBlendOperation::REV_SUBTRACT;
        };

    return state.destBlend == RenderBlend::ZERO && state.destBlendAlpha == RenderBlend::ZERO &&
        combinesLinearly(state.blendOp) && combinesLinearly(state.blendOpAlpha) &&
        !readsDestination(state.srcBlend) && !readsDestination(state.srcBlendAlpha);
}

// The vertices of the DrawPrimitiveUP being flushed (guest data, big-endian; ProcDrawPrimitiveUP), for
// GetFullScreenCoverage. Other draws leave data null.
struct CurrentDrawVertices
{
    const uint8_t* data = nullptr;
    uint32_t count = 0;
    uint32_t stride = 0;
    uint32_t primitiveType = 0;
};

static CurrentDrawVertices g_currentDrawVertices;

// Pixels along the edges of a target (up to four rectangles, one per side).
struct EdgePixels
{
    RenderRect rects[4];
    uint32_t count = 0;
};

// Why a draw was not proven to cover its whole target (profiler).
enum ExactCoverageMiss : uint32_t
{
    EXACT_COVERAGE_MISS_NOT_QUAD,   // not a DrawPrimitiveUP of four vertices as a strip, fan or quad
    EXACT_COVERAGE_MISS_SHADERS,    // position not passed through, or the pixel shader can discard
    EXACT_COVERAGE_MISS_SHAPE,      // not a rectangle split on its diagonal, out of the depth range, or culled
    EXACT_COVERAGE_MISS_EDGES,      // more than a thin frame of the target left uncovered
    EXACT_COVERAGE_MISS_COUNT
};

static_assert(std::size(g_profilerExactCoverageMisses) == EXACT_COVERAGE_MISS_COUNT);

// [Switch] SwitchExactCoverage. Whether the draw being flushed covers every pixel of `surface` except at most
// a frame EDGE_PIXELS wide, returned in `edges`. It must be a DrawPrimitiveUP of one axis-aligned rectangle
// made of two triangles that share its diagonal (a strip, fan or quad of four vertices), through a vertex
// shader whose position is the POSITION input with w = 1 plus the half-pixel offset
// (SHADER_FLAG_POSITION_PASS_THROUGH), inside the depth range and not culled. The GPU then covers each pixel
// whose centre lies inside the rectangle, the viewport and the scissor; a centre on the diagonal belongs to
// exactly one of the two triangles (the top-left rule). Centres on or within EDGE_MARGIN of an
// outer edge depend on the rasterizer's tie rule and sub-pixel rounding: those pixels go into `edges`. The
// caller checks that every covered pixel is written in full.
static bool GetFullScreenCoverage(const GuestSurface* surface, EdgePixels& edges)
{
    static constexpr double EDGE_MARGIN = 1.0 / 64.0; // Pixels; vertices are snapped to 1/256.
    static constexpr int64_t EDGE_PIXELS = 2;

    const auto& draw = g_currentDrawVertices;

    // The two triangles in the GPU's vertex order (facing) and the vertices of the edge they share.
    uint32_t triangles[2][3];
    uint32_t shared0, shared1;
    switch (draw.primitiveType)
    {
    case D3DPT_TRIANGLESTRIP:
        // (0, 1, 2) and (1, 3, 2).
        triangles[0][0] = 0; triangles[0][1] = 1; triangles[0][2] = 2;
        triangles[1][0] = 1; triangles[1][1] = 3; triangles[1][2] = 2;
        shared0 = 1;
        shared1 = 2;
        break;
    case D3DPT_TRIANGLEFAN:
    case D3DPT_QUADLIST:
        // (0, 1, 2) and (0, 2, 3): the quad list's indices, and a fan either as those indices or natively
        // ((1, 2, 0) and (2, 3, 0), the same windings).
        triangles[0][0] = 0; triangles[0][1] = 1; triangles[0][2] = 2;
        triangles[1][0] = 0; triangles[1][1] = 2; triangles[1][2] = 3;
        shared0 = 0;
        shared1 = 2;
        break;
    default:
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_NOT_QUAD]++;
        return false;
    }

    if (draw.data == nullptr || draw.count != 4)
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_NOT_QUAD]++;
        return false;
    }

    // The position input: location 0 (POSITION0), 32-bit floats in stream 0.
    const GuestVertexDeclaration* declaration = g_pipelineState.vertexDeclaration;
    const RenderInputElement* position = nullptr;
    for (uint32_t i = 0; i < declaration->inputElementCount; i++)
    {
        if (declaration->inputElements[i].location == 0)
        {
            position = &declaration->inputElements[i];
            break;
        }
    }

    uint32_t components = 0;
    if (position != nullptr && position->slotIndex == 0)
    {
        switch (position->format)
        {
        case RenderFormat::R32G32_FLOAT:
            components = 2;
            break;
        case RenderFormat::R32G32B32_FLOAT:
            components = 3;
            break;
        case RenderFormat::R32G32B32A32_FLOAT:
            components = 4;
            break;
        default:
            break;
        }
    }

    if (components == 0 || position->alignedByteOffset + components * sizeof(float) > draw.stride)
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_SHAPE]++;
        return false;
    }

    float x[4], y[4];
    for (uint32_t i = 0; i < 4; i++)
    {
        const uint8_t* vertex = draw.data + i * draw.stride + position->alignedByteOffset;
        auto load = [vertex](uint32_t component)
            {
                uint32_t value;
                memcpy(&value, vertex + component * sizeof(uint32_t), sizeof(value));
                return std::bit_cast<float>(ByteSwap(value));
            };

        x[i] = load(0);
        y[i] = load(1);
        // Clipped against 0 <= z <= w (w is 1); a missing z reads as 0.
        const float z = components >= 3 ? load(2) : 0.0f;
        if (!std::isfinite(x[i]) || !std::isfinite(y[i]) || !(z >= 0.0f && z <= 1.0f))
        {
            g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_SHAPE]++;
            return false;
        }
    }

    // Two x and two y values, each corner once, the shared edge a diagonal.
    auto twoValues = [](const float* values, float& low, float& high)
        {
            low = std::min({ values[0], values[1], values[2], values[3] });
            high = std::max({ values[0], values[1], values[2], values[3] });
            for (uint32_t i = 0; i < 4; i++)
            {
                if (values[i] != low && values[i] != high)
                    return false;
            }
            return low < high;
        };

    float xLow, xHigh, yLow, yHigh;
    uint32_t corners = 0;
    if (twoValues(x, xLow, xHigh) && twoValues(y, yLow, yHigh))
    {
        for (uint32_t i = 0; i < 4; i++)
            corners |= 1u << ((x[i] == xHigh ? 1 : 0) | (y[i] == yHigh ? 2 : 0));
    }

    if (corners != 0xF || x[shared0] == x[shared1] || y[shared0] == y[shared1])
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_SHAPE]++;
        return false;
    }

    // Framebuffer coordinates. The vertex shader adds the half-pixel offset of the bound framebuffer (the
    // surface's size, SetFramebuffer); DXC then negates y (-fvk-invert-y), so y grows downwards as in D3D.
    const double offsetX = 1.0f / float(surface->width);
    const double offsetY = -1.0f / float(surface->height);
    double fx[4], fy[4];
    for (uint32_t i = 0; i < 4; i++)
    {
        fx[i] = double(g_viewport.x) + (double(x[i]) + offsetX + 1.0) * double(g_viewport.width) * 0.5;
        fy[i] = double(g_viewport.y) + (1.0 - (double(y[i]) + offsetY)) * double(g_viewport.height) * 0.5;
    }

    // Facing: twice the signed area with y down is positive for a triangle that turns clockwise on screen,
    // which plume's pipelines make the front face (D3DCULL_CW culls FRONT).
    if (g_pipelineState.cullMode != RenderCullMode::NONE)
    {
        for (const auto& triangle : triangles)
        {
            double area = 0.0;
            for (uint32_t k = 0; k < 3; k++)
            {
                const uint32_t a = triangle[k];
                const uint32_t b = triangle[(k + 1) % 3];
                area += fx[a] * fy[b] - fx[b] * fy[a];
            }

            const bool front = area > 0.0;
            if ((g_pipelineState.cullMode == RenderCullMode::FRONT) == front)
            {
                g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_SHAPE]++;
                return false;
            }
        }
    }

    // What is rasterized: the rectangle within the viewport (the clip volume), then the scissor
    // (FlushViewport's rectangle), within the target.
    const double left = std::max(std::min({ fx[0], fx[1], fx[2], fx[3] }), double(g_viewport.x));
    const double right = std::min(std::max({ fx[0], fx[1], fx[2], fx[3] }), double(g_viewport.x) + double(g_viewport.width));
    const double top = std::max(std::min({ fy[0], fy[1], fy[2], fy[3] }), double(g_viewport.y));
    const double bottom = std::min(std::max({ fy[0], fy[1], fy[2], fy[3] }), double(g_viewport.y) + double(g_viewport.height));

    // Within the viewport's extent from here on.
    if (!(left < right) || !(top < bottom))
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_EDGES]++;
        return false;
    }

    const RenderRect scissor = g_scissorTestEnable ? g_scissorRect : RenderRect(
        g_viewport.x,
        g_viewport.y,
        g_viewport.x + g_viewport.width,
        g_viewport.y + g_viewport.height);

    const int64_t width = surface->width;
    const int64_t height = surface->height;
    const int64_t firstColumn = std::max<int64_t>({ int64_t(std::ceil(left + EDGE_MARGIN - 0.5)), scissor.left, 0 });
    const int64_t lastColumn = std::min<int64_t>({ int64_t(std::floor(right - EDGE_MARGIN - 0.5)), int64_t(scissor.right) - 1, width - 1 });
    const int64_t firstRow = std::max<int64_t>({ int64_t(std::ceil(top + EDGE_MARGIN - 0.5)), scissor.top, 0 });
    const int64_t lastRow = std::min<int64_t>({ int64_t(std::floor(bottom - EDGE_MARGIN - 0.5)), int64_t(scissor.bottom) - 1, height - 1 });

    if (firstColumn > EDGE_PIXELS || lastColumn < width - 1 - EDGE_PIXELS || firstRow > EDGE_PIXELS || lastRow < height - 1 - EDGE_PIXELS)
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_EDGES]++;
        return false;
    }

    edges.count = 0;
    auto add = [&](int64_t l, int64_t t, int64_t r, int64_t b)
        {
            if (l < r && t < b)
                edges.rects[edges.count++] = RenderRect(int32_t(l), int32_t(t), int32_t(r), int32_t(b));
        };

    add(0, 0, firstColumn, height);
    add(lastColumn + 1, 0, width, height);
    add(firstColumn, 0, lastColumn + 1, firstRow);
    add(firstColumn, lastRow + 1, lastColumn + 1, height);
    return true;
}

// Whether the draw being flushed, whose state `sanitized` is, writes every pixel of `surface` it covers in
// full and covers all of them but `edges` (GetFullScreenCoverage). The caller has checked the colour mask,
// the blend and the missing depth buffer. Translated pixel shaders discard only through a kill instruction
// (SHADER_FLAG_PIXEL_KILL), the alpha test, alpha to coverage and the blend skip; of the port's own, the
// blur replacements never do (neverDiscards).
static bool IsExactFullScreenDraw(const PipelineState& sanitized, const GuestSurface* surface, EdgePixels& edges)
{
    const GuestShader* vertexShader = sanitized.vertexShader;
    const GuestShader* pixelShader = sanitized.pixelShader;
    const bool pixelShaderMayDiscard = pixelShader == nullptr || (pixelShader->shaderCacheEntry != nullptr ?
        (pixelShader->shaderCacheEntry->flags & SHADER_FLAG_PIXEL_KILL) != 0 : !pixelShader->neverDiscards);

    if (vertexShader->shaderCacheEntry == nullptr || (vertexShader->shaderCacheEntry->flags & SHADER_FLAG_POSITION_PASS_THROUGH) == 0 ||
        pixelShaderMayDiscard || sanitized.enableAlphaToCoverage ||
        (sanitized.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE | SPEC_CONSTANT_BLEND_SKIP_ALPHA | SPEC_CONSTANT_BLEND_SKIP_ZERO)) != 0)
    {
        g_profilerExactCoverageMisses[EXACT_COVERAGE_MISS_SHADERS]++;
        return false;
    }

    return GetFullScreenCoverage(surface, edges);
}

// Work on the edge pixels of the draw being flushed, done once its framebuffer is bound
// (FlushRenderStateForRenderThread): the target's old contents copied in (an exact hand-over, before the
// draw overwrites what it covers of them) or a skipped clear's colour (DeferredClear).
struct PendingEdgePixels
{
    enum class Mode
    {
        NONE,
        COPY,
        CLEAR
    };

    Mode mode = Mode::NONE;
    EdgePixels edges;
    uint32_t sourceDescriptor = 0;
    RenderFormat format = RenderFormat::UNKNOWN;
    RenderColor color;
};

static PendingEdgePixels g_pendingEdgePixels;
static ankerl::unordered_dense::map<RenderFormat, std::unique_ptr<RenderPipeline>> g_edgeCopyPipelines;

static void FinishEdgePixels(const GuestSurface* surface)
{
    auto& pending = g_pendingEdgePixels;
    if (pending.mode == PendingEdgePixels::Mode::NONE)
        return;

    auto& commandList = g_commandLists[g_frame];
    if (pending.mode == PendingEdgePixels::Mode::CLEAR)
    {
        commandList->clearColor(0, pending.color, pending.edges.rects, pending.edges.count);
    }
    else
    {
        auto& pipeline = g_edgeCopyPipelines[pending.format];
        if (pipeline == nullptr)
        {
            RenderGraphicsPipelineDesc desc;
            desc.pipelineLayout = g_pipelineLayout.get();
            desc.vertexShader = g_copyShader.get();
            desc.pixelShader = g_copyColorShader.get();
            desc.renderTargetFormat[0] = pending.format;
            desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
            desc.renderTargetCount = 1;
            pipeline = g_device->createGraphicsPipeline(desc);
        }

        commandList->setPipeline(pipeline.get());
        commandList->setViewports(RenderViewport(0.0f, 0.0f, float(surface->width), float(surface->height), 0.0f, 1.0f));
        commandList->setGraphicsPushConstants(0, &pending.sourceDescriptor, 0, sizeof(uint32_t));
        for (uint32_t i = 0; i < pending.edges.count; i++)
        {
            commandList->setScissors(pending.edges.rects[i]);
            commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);
        }

        // The draw sets its own state again (as after FinishCoverageFixup).
        g_dirtyStates.viewport = true;
        g_dirtyStates.pipelineState = true;
        g_dirtyStates.scissorRect = true;

        if (g_deko3d)
        {
#if defined(__SWITCH__)
            // SwitchCopyKeepsVertexConstants (from MarathonRecomp-NX): the block uploaded last is still bound and intact.
            if (!g_copyKeepsVertexConstants)
#endif
            g_dirtyStates.vertexShaderConstants = true;
            g_dirtyStates.depthBias = true;
        }
    }

    pending.mode = PendingEdgePixels::Mode::NONE;
}

// [Switch] SwitchSkipOverwrittenClears. A colour clear waits for the next command. When that is a draw that
// replaces every pixel of the cleared target (DrawReplacesTarget), the clear is not made: only the edge
// pixels the draw may leave get its colour (FinishEdgePixels). Any other command makes it first, exactly as
// it would have been made (IssueDeferredClear); only commands that neither read nor write images, bind
// targets or record GPU work (KeepsDeferredClear) are processed before it.
struct DeferredClear
{
    bool pending = false;
    GuestSurface* surface = nullptr;
    RenderColor color;
};

static DeferredClear g_deferredClear;

// Round 9: the same for a clear of a depth buffer alone (SwitchSkipOverwrittenDepthClears, DeferredDepthClear).
struct DeferredDepthClear
{
    bool pending = false;
    GuestSurface* surface = nullptr;
    float z = 0.0f;
};

static DeferredDepthClear g_deferredDepthClear;

// Commands that neither read nor write images, bind targets nor record GPU work; draws decide themselves.
static bool KeepsDeferredClears(RenderCommandType type)
{
    switch (type)
    {
    case RenderCommandType::SetRenderState:
    case RenderCommandType::SetSamplerState:
    case RenderCommandType::SetTexture:
    case RenderCommandType::SetViewport:
    case RenderCommandType::SetScissorRect:
    case RenderCommandType::SetBooleans:
    case RenderCommandType::SetVertexShaderConstants:
    case RenderCommandType::SetPixelShaderConstants:
    case RenderCommandType::SetVertexDeclaration:
    case RenderCommandType::SetVertexShader:
    case RenderCommandType::SetPixelShader:
    case RenderCommandType::SetStreamSource:
    case RenderCommandType::SetIndices:
    case RenderCommandType::AddPipeline:
    case RenderCommandType::DrawPrimitive:          // They decide in FlushRenderStateForRenderThread.
    case RenderCommandType::DrawIndexedPrimitive:
    case RenderCommandType::DrawPrimitiveUP:
        return true;
    default:
        return false;
    }
}

// Round 9: also commands that cannot touch `surface` (SwitchCarryClears for colour, always for depth): a change
// of target, a clear (ProcClear decides: one of the same surface replaces the waiting clear), a buffer unlock, a
// resolve from another surface. A resolve from the cleared surface itself needs its contents, so it makes the
// clear first; nothing else reads the surface (its pending resolves were made or handed over by the clear, and
// a new one comes only through such a resolve).
static bool CannotTouchClearedSurface(const RenderCommand& cmd, const GuestSurface* surface)
{
    switch (cmd.type)
    {
    case RenderCommandType::SetRenderTarget:
    case RenderCommandType::SetDepthStencilSurface:
    case RenderCommandType::Clear:
    case RenderCommandType::UnlockBuffer16:
    case RenderCommandType::UnlockBuffer32:
        return true;
    case RenderCommandType::StretchRect:
        return ((cmd.stretchRect.flags & 0x4) != 0 ? g_depthStencil : g_renderTarget) != surface;
    default:
        return false;
    }
}

static bool KeepsDeferredClear(const RenderCommand& cmd)
{
    return KeepsDeferredClears(cmd.type) || (g_carryClears && CannotTouchClearedSurface(cmd, g_deferredClear.surface));
}

static bool KeepsDeferredDepthClear(const RenderCommand& cmd)
{
    return KeepsDeferredClears(cmd.type) || CannotTouchClearedSurface(cmd, g_deferredDepthClear.surface);
}

static void IssueDeferredClear()
{
    auto& clear = g_deferredClear;
    clear.pending = false;

    // Without SwitchCarryClears the render target is still the cleared surface: changing it is not a command that
    // keeps the clear. The depth buffer is bound with it, as ProcClear would have, while it is still a depth attachment.
    GuestSurface* surface = clear.surface;
    if (g_renderTarget != surface)
        g_profilerClearsCarried++;
    GuestSurface* depthStencil = g_depthStencil;
    if (depthStencil != nullptr && (depthStencil->layout != RenderTextureLayout::DEPTH_WRITE ||
        depthStencil->width != surface->width || depthStencil->height != surface->height))
    {
        depthStencil = nullptr;
    }

    AddBarrier(surface, RenderTextureLayout::COLOR_WRITE);
    FlushBarriers();
    SetFramebuffer(surface, depthStencil, true);
    g_commandLists[g_frame]->clearColor(0, clear.color);
}

// Whether the draw being flushed replaces every pixel of `surface` (its render target) but `edges` with
// values that do not depend on the old ones.
static bool DrawReplacesTarget(GuestSurface* surface, GuestSurface* depthStencil, EdgePixels& edges)
{
    const auto& state = g_pipelineState;
    const uint32_t channels = FormatChannelMask(surface->format);
    if (depthStencil != nullptr || channels == 0 || (state.colorWriteEnable & channels) != channels ||
        (state.alphaBlendEnable && !BlendIgnoresDestination(state, surface->format)) ||
        surface->sampleCount != RenderSampleCount::COUNT_1 || state.sampleCount != RenderSampleCount::COUNT_1)
    {
        return false;
    }

    PipelineState sanitized = state;
    SanitizePipelineState(sanitized);
    return IsExactFullScreenDraw(sanitized, surface, edges);
}

// SwitchSkipOverwrittenDepthClears: the waiting depth clear, made on its own before a command that may need it.
static void IssueDeferredDepthClear()
{
    auto& clear = g_deferredDepthClear;
    clear.pending = false;

    PrepassClose(PREPASS_CLOSE_CLEAR);
    SceneDepthReadsBeforeClear(clear.surface);
    AddBarrier(clear.surface, RenderTextureLayout::DEPTH_WRITE);
    FlushBarriers();
    SetFramebuffer(nullptr, clear.surface, true);
    g_commandLists[g_frame]->clearDepth(true, clear.z);
    SceneNoteDepthCleared(clear.surface->texture);
}

// Whether the draw being flushed writes every pixel of `surface` (its depth buffer) but `edges` with depth values
// that do not depend on the old ones: depth test ALWAYS with writes (D32F: no stencil), a vertex shader that
// passes the position through and no way to discard a pixel, on a proven full-screen quad (GetFullScreenCoverage).
// The value written is the fragment's depth or what the pixel shader writes, whatever the old value was.
static bool DrawReplacesDepth(GuestSurface* surface, EdgePixels& edges)
{
    const auto& state = g_pipelineState;
    if (!state.zEnable || !state.zWriteEnable || state.zFunc != RenderComparisonFunction::ALWAYS ||
        surface->format != RenderFormat::D32_FLOAT || surface->sampleCount != RenderSampleCount::COUNT_1 ||
        state.sampleCount != RenderSampleCount::COUNT_1 || state.enableAlphaToCoverage)
    {
        return false;
    }

    PipelineState sanitized = state;
    SanitizePipelineState(sanitized);

    const GuestShader* vertexShader = sanitized.vertexShader;
    const GuestShader* pixelShader = sanitized.pixelShader;
    if (vertexShader == nullptr || vertexShader->shaderCacheEntry == nullptr ||
        (vertexShader->shaderCacheEntry->flags & SHADER_FLAG_POSITION_PASS_THROUGH) == 0)
    {
        return false;
    }

    // No pixel shader (a depth-only pipeline) discards nothing; a translated one only through a kill instruction.
    if (pixelShader != nullptr && (pixelShader->shaderCacheEntry != nullptr ?
        (pixelShader->shaderCacheEntry->flags & SHADER_FLAG_PIXEL_KILL) != 0 : !pixelShader->neverDiscards))
    {
        return false;
    }

    if ((sanitized.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE | SPEC_CONSTANT_BLEND_SKIP_ALPHA |
        SPEC_CONSTANT_BLEND_SKIP_ZERO)) != 0)
    {
        return false;
    }

    return GetFullScreenCoverage(surface, edges);
}

// [Switch] Round 15, SwitchDepthRestoreAlias. After its post-processing the game fills a second depth buffer with the
// main one's values (a full-screen draw of a depth-copy shader that reads the main depth's pending resolve: depth
// test ALWAYS with writes) and draws a late pass against it that only tests depth. The restore is not drawn: the
// second buffer (the target) stands for the first (the source) until the two would differ, and draws that only test
// the target are tested against the source itself, attached read-only (DEPTH_READ, where its pending resolves can
// still be sampled). Exact: the restore would have written every pixel of the target (a proven full-screen quad
// without uncertain edge pixels, no discard, no alpha test or coverage, ALWAYS) with the value of the source's texel
// at that pixel (point sampling, each pixel's own texel), saturated and clamped to the [0, 1] depth range, which
// leaves a depth value unchanged; so a test against the source gives what a test against the target would have.
// Before anything could tell the two apart, the target gets that copy for real (MaterializeDepthAlias): a draw that
// writes the target's depth, a resolve of the target, the source about to change (a draw writing its depth, a depth
// clear of it, its destruction); a depth clear of the target ends the alias with nothing to copy. Hand-overs of either
// image are not made while the alias holds. The copy made because the source changes is decided at submit
// (SwitchSubmitTimeCopies' mechanism): it draws nothing when the target's next use in the frame is a depth clear.
static bool TryDepthRestoreAlias(const uint8_t* vertices, uint32_t vertexCount, uint32_t stride)
{
    const GuestShader* vertexShader = g_pipelineState.vertexShader;
    const GuestShader* pixelShader = g_pipelineState.pixelShader;
    if (pixelShader == nullptr || pixelShader->shaderCacheEntry == nullptr ||
        (pixelShader->shaderCacheEntry->flags & SHADER_FLAG_DEPTH_COPY) == 0 || vertices == nullptr)
    {
        return false;
    }

    constexpr uint32_t PASS_THROUGH = SHADER_FLAG_POSITION_PASS_THROUGH | SHADER_FLAG_TEXCOORD_PASS_THROUGH;
    if (vertexShader == nullptr || vertexShader->shaderCacheEntry == nullptr ||
        (vertexShader->shaderCacheEntry->flags & PASS_THROUGH) != PASS_THROUGH)
    {
        return false;
    }

    const auto& state = g_pipelineState;
    GuestSurface* const renderTarget = state.colorWriteEnable != 0 ? g_renderTarget : nullptr;
    GuestSurface* const target = state.zEnable ? g_depthStencil : nullptr;
    if (target == nullptr || renderTarget != nullptr || !state.zWriteEnable || target->format != RenderFormat::D32_FLOAT ||
        target->sampleCount != RenderSampleCount::COUNT_1 || !target->destinationTextures.empty() ||
        std::min(g_viewport.minDepth, g_viewport.maxDepth) != 0.0f || std::max(g_viewport.minDepth, g_viewport.maxDepth) != 1.0f)
    {
        return false;
    }

    const uint32_t pixelFlags = pixelShader->shaderCacheEntry->flags;
    const uint32_t slot = (pixelFlags >> SHADER_FLAG_COPY_SLOT_SHIFT) & SHADER_FLAG_COPY_SLOT_MASK;
    const GuestTexture* texture = slot < std::size(g_textures) ? g_textures[slot] : nullptr;
    GuestSurface* const source = texture != nullptr ? texture->sourceSurface : nullptr;
    if (source == nullptr || source == target || source->format != RenderFormat::D32_FLOAT ||
        source->sampleCount != RenderSampleCount::COUNT_1 || source->width != target->width || source->height != target->height ||
        g_sharedConstants.texture2DIndices[slot] != source->descriptorIndex ||
        (g_deferredDepthClear.pending && g_deferredDepthClear.surface == source))
    {
        return false;
    }

    const RenderSamplerDesc& sampler = g_samplerDescs[slot];
    if (sampler.minFilter != RenderFilter::NEAREST || sampler.magFilter != RenderFilter::NEAREST || sampler.anisotropyEnabled)
        return false;

    // Each pixel reads its own texel (as IsIdentityRestore: POSITION and TEXCOORD0 passed through, 32-bit floats in
    // stream 0; at every vertex the texture coordinates are the framebuffer position over the size, within 1/64 texel).
    const GuestVertexDeclaration* declaration = state.vertexDeclaration;
    const RenderInputElement* position = nullptr;
    const RenderInputElement* texcoord = nullptr;
    for (uint32_t i = 0; i < declaration->inputElementCount; i++)
    {
        const RenderInputElement& element = declaration->inputElements[i];
        if (element.location == 0)
            position = &element;
        else if (element.location == 4)
            texcoord = &element;
    }

    auto floatComponents = [](const RenderInputElement* element)
        {
            if (element == nullptr || element->slotIndex != 0)
                return 0u;

            switch (element->format)
            {
            case RenderFormat::R32G32_FLOAT:
                return 2u;
            case RenderFormat::R32G32B32_FLOAT:
                return 3u;
            case RenderFormat::R32G32B32A32_FLOAT:
                return 4u;
            default:
                return 0u;
            }
        };

    const uint32_t positionComponents = floatComponents(position);
    const uint32_t texcoordComponents = floatComponents(texcoord);
    if (positionComponents == 0 || texcoordComponents == 0 || position->alignedByteOffset + positionComponents * 4 > stride ||
        texcoord->alignedByteOffset + 8 > stride || vertexCount == 0 || vertexCount > 64 ||
        (declaration->swappedTexcoords & 1) != 0)
    {
        return false;
    }

    const double offsetX = 1.0f / float(target->width);
    const double offsetY = -1.0f / float(target->height);
    const double width = double(target->width);
    const double height = double(target->height);
    constexpr double TOLERANCE = 1.0 / 64.0; // texels

    for (uint32_t i = 0; i < vertexCount; i++)
    {
        const uint8_t* vertex = vertices + size_t(i) * stride;
        auto load = [](const uint8_t* data)
            {
                uint32_t value;
                memcpy(&value, data, sizeof(value));
                return double(std::bit_cast<float>(ByteSwap(value)));
            };

        const double x = load(vertex + position->alignedByteOffset);
        const double y = load(vertex + position->alignedByteOffset + 4);
        const double z = positionComponents >= 3 ? load(vertex + position->alignedByteOffset + 8) : 0.0;
        const double u = load(vertex + texcoord->alignedByteOffset);
        const double v = load(vertex + texcoord->alignedByteOffset + 4);

        const double fx = double(g_viewport.x) + (x + offsetX + 1.0) * double(g_viewport.width) * 0.5;
        const double fy = double(g_viewport.y) + (1.0 - (y + offsetY)) * double(g_viewport.height) * 0.5;

        if (!std::isfinite(fx) || !std::isfinite(fy) || !std::isfinite(u) || !std::isfinite(v) || !(z >= 0.0 && z <= 1.0) ||
            std::abs(u * width - fx) > TOLERANCE || std::abs(v * height - fy) > TOLERANCE)
        {
            return false;
        }
    }

    // Every pixel of the target written whatever its old value, none left uncertain at the edges.
    EdgePixels edges;
    if (!DrawReplacesDepth(target, edges) || edges.count != 0)
        return false;

    // Another alias goes first (its copy decided at submit).
    if (g_depthAlias.target != nullptr && g_depthAlias.target != target)
        MaterializeDepthAlias(true);

    g_depthAlias.target = target;
    g_depthAlias.source = source;

    // The restore rewrites every pixel of the target: a copy into it decided at submit earlier in the frame is never
    // seen (while the alias holds, the target's own image is not used).
    NoteConditionalSurfaceRewrite(target);

    // The target's waiting clear (SwitchSkipOverwrittenDepthClears), which the restore would have overwritten.
    if (g_deferredDepthClear.pending && g_deferredDepthClear.surface == target)
        g_deferredDepthClear.pending = false;

    g_profilerDepthAliasRestores++;
    return true;
}

// The copy the restore draw would have made, of the source's depth into the target, now (before the source changes,
// or before the target is written or read in a way the alias does not cover); `conditional`: decided at submit.
static void MaterializeDepthAlias(bool conditional)
{
    GuestSurface* const target = g_depthAlias.target;
    GuestSurface* const source = g_depthAlias.source;
    g_depthAlias = {};
    if (target == nullptr || !g_commandListOpen)
        return;

    PrepassClose(PREPASS_CLOSE_STATE);
    auto& commandList = g_commandLists[g_frame];
    AddBarrier(source, RenderTextureLayout::SHADER_READ);
    AddBarrier(target, RenderTextureLayout::DEPTH_WRITE);
    FlushBarriers();
    SetFramebuffer(nullptr, target, true);

    uint32_t slot = UINT32_MAX;
    RenderPipeline* pipeline = g_copyDepthPipeline.get();
    if (conditional && g_conditionalCopyDepthPipeline != nullptr && g_conditionalCopies.size() < CONDITIONAL_COPY_SLOTS)
    {
        slot = BeginConditionalSurfaceCopy(target);
        pipeline = g_conditionalCopyDepthPipeline.get();
    }

    commandList->setPipeline(pipeline);
    commandList->setViewports(RenderViewport(0.0f, 0.0f, float(target->width), float(target->height), 0.0f, 1.0f));
    commandList->setScissors(RenderRect(0, 0, target->width, target->height));
    if (slot != UINT32_MAX)
    {
        PushConditionalCopyConstants(commandList.get(), source->descriptorIndex, slot);
    }
    else
    {
        commandList->setGraphicsPushConstants(0, &source->descriptorIndex, 0, sizeof(uint32_t));
    }
    commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);
    g_sceneZcullImage = nullptr; // The pixel shader wrote the depth (plume drops the data: the base's port 426).

    g_dirtyStates.renderTargetAndDepthStencil = true;
    g_dirtyStates.viewport = true;
    g_dirtyStates.pipelineState = true;
    g_dirtyStates.scissorRect = true;
    if (!g_copyKeepsVertexConstants)
        g_dirtyStates.vertexShaderConstants = true;
    g_dirtyStates.depthBias = true;

    g_profilerDepthAliasCopies++;
}

// At the start of FlushRenderStateForRenderThread.
static void ResolveDeferredClear(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    // SwitchCarryClears: a draw that does not write the cleared surface leaves it waiting (see KeepsDeferredClear).
    if (g_carryClears && renderTarget != g_deferredClear.surface)
        return;

    EdgePixels edges;
    if (renderTarget == g_deferredClear.surface && DrawReplacesTarget(renderTarget, depthStencil, edges))
    {
        g_deferredClear.pending = false;
        if (edges.count != 0)
        {
            g_pendingEdgePixels.mode = PendingEdgePixels::Mode::CLEAR;
            g_pendingEdgePixels.edges = edges;
            g_pendingEdgePixels.color = g_deferredClear.color;
        }

        g_profilerClearsSkipped++;
    }
    else
    {
        IssueDeferredClear();
    }
}

// [Switch] SwitchSkipNoOpDraws: a draw that writes no colour channel (no render target or an empty mask) and
// no depth (no depth buffer, depth off or depth writes off). The port has no stencil, occlusion queries or
// shader stores, so it leaves every image as it was. It is not sent; the state it set stays dirty for the
// next draw, and the resolves and barriers the draw would have flushed stay pending until something needs
// them, as they do between draws.
static bool IsNoOpDraw()
{
    const bool writesColor = g_renderTarget != nullptr && g_pipelineState.colorWriteEnable != 0;
    const bool writesDepth = g_depthStencil != nullptr && g_pipelineState.zEnable && g_pipelineState.zWriteEnable;
    return !writesColor && !writesDepth;
}

enum RestoreMiss
{
    RESTORE_MISS_NOT_UP,      // a copy shader in a draw of vertex buffers (only DrawPrimitiveUP data is checked)
    RESTORE_MISS_SHADERS,     // the vertex shader does not pass position and texture coordinates through
    RESTORE_MISS_WRITES,      // blending, a depth write for a colour copy, a colour write for a depth copy...
    RESTORE_MISS_NOT_PENDING, // the texture is not a resolve of the target still pending (the target changed)
    RESTORE_MISS_FILTER,      // not point filtered
    RESTORE_MISS_MAPPING,     // the texture coordinates do not name each pixel's own texel
};

// [Switch] SwitchSkipRestoreDraws. On the Xbox 360, a render target lives in EDRAM, which other targets reuse:
// to draw into it again after a resolve, the game first copies the resolved texture back into it. Here a
// surface keeps its own image, and while a resolve is pending (lazy resolves) the texture reads that image
// itself. A draw that copies such a texture back into its own surface (SHADER_FLAG_PIXEL_COPY: the pixel
// shader outputs the fetched texel; _DEPTH_COPY: its x as the depth) writes every pixel it covers with the
// value that pixel already holds, so it is skipped, and with it the copy of the pending resolve that drawing
// into the surface would have forced first. Exact when:
// - each pixel reads its own texel: point filtering (the fetch takes the texel the sample point lies in) and
//   texture coordinates at every vertex equal to its framebuffer position divided by the surface's size, so
//   that at each pixel centre the interpolated coordinates lie in that pixel's texel (the vertex shader
//   passes both through, w = 1, so the interpolation is linear; the tolerance is 1/64 of a texel against the
//   half texel that would be needed to reach another one);
// - the value survives the round trip: the texture reads the surface's own image in its own format, and a
//   UNORM or float value converts to a float and back to itself; a depth value is in [0, 1], where saturate
//   and the viewport's [0, 1] depth range leave it unchanged;
// - nothing else is written: no blending, no depth write for a colour copy, no colour write for a depth copy
//   (discarded pixels, from the alpha test or any depth test, keep their value anyway).
static bool MapsOwnTexels(const uint8_t* vertices, uint32_t vertexCount, uint32_t stride, const GuestSurface* framebufferSurface,
    const GuestSurface* target, double tolerance = 1.0 / 64.0); // texels

static bool IsIdentityRestore(const uint8_t* vertices, uint32_t vertexCount, uint32_t stride)
{
    const GuestShader* vertexShader = g_pipelineState.vertexShader;
    const GuestShader* pixelShader = g_pipelineState.pixelShader;
    if (pixelShader == nullptr || pixelShader->shaderCacheEntry == nullptr)
        return false;

    const uint32_t pixelFlags = pixelShader->shaderCacheEntry->flags;
    const bool colourCopy = (pixelFlags & SHADER_FLAG_PIXEL_COPY) != 0;
    const bool depthCopy = (pixelFlags & SHADER_FLAG_DEPTH_COPY) != 0;
    if (!colourCopy && !depthCopy)
        return false;

    if (vertices == nullptr)
    {
        g_profilerRestoreMisses[RESTORE_MISS_NOT_UP]++;
        return false;
    }

    constexpr uint32_t PASS_THROUGH = SHADER_FLAG_POSITION_PASS_THROUGH | SHADER_FLAG_TEXCOORD_PASS_THROUGH;
    if (vertexShader == nullptr || vertexShader->shaderCacheEntry == nullptr ||
        (vertexShader->shaderCacheEntry->flags & PASS_THROUGH) != PASS_THROUGH)
    {
        g_profilerRestoreMisses[RESTORE_MISS_SHADERS]++;
        return false;
    }

    const auto& state = g_pipelineState;
    GuestSurface* renderTarget = state.colorWriteEnable != 0 ? g_renderTarget : nullptr;
    GuestSurface* depthStencil = state.zEnable ? g_depthStencil : nullptr;
    GuestSurface* target = colourCopy ? renderTarget : depthStencil;
    const bool writesDepth = depthStencil != nullptr && state.zWriteEnable;

    bool writesOnlyTarget;
    if (colourCopy)
        writesOnlyTarget = target != nullptr && !state.alphaBlendEnable && !writesDepth;
    else
        writesOnlyTarget = target != nullptr && writesDepth && renderTarget == nullptr &&
            std::min(g_viewport.minDepth, g_viewport.maxDepth) == 0.0f && std::max(g_viewport.minDepth, g_viewport.maxDepth) == 1.0f;

    if (!writesOnlyTarget || target->sampleCount != RenderSampleCount::COUNT_1 || state.sampleCount != RenderSampleCount::COUNT_1)
    {
        g_profilerRestoreMisses[RESTORE_MISS_WRITES]++;
        return false;
    }

    const uint32_t slot = (pixelFlags >> SHADER_FLAG_COPY_SLOT_SHIFT) & SHADER_FLAG_COPY_SLOT_MASK;
    const GuestTexture* texture = slot < std::size(g_textures) ? g_textures[slot] : nullptr;
    if (texture == nullptr || texture->sourceSurface != target || g_sharedConstants.texture2DIndices[slot] != target->descriptorIndex)
    {
        g_profilerRestoreMisses[RESTORE_MISS_NOT_PENDING]++;
        return false;
    }

    const RenderSamplerDesc& sampler = g_samplerDescs[slot];
    if (sampler.minFilter != RenderFilter::NEAREST || sampler.magFilter != RenderFilter::NEAREST || sampler.anisotropyEnabled)
    {
        g_profilerRestoreMisses[RESTORE_MISS_FILTER]++;
        return false;
    }

    if (!MapsOwnTexels(vertices, vertexCount, stride, renderTarget != nullptr ? renderTarget : depthStencil, target))
    {
        g_profilerRestoreMisses[RESTORE_MISS_MAPPING]++;
        return false;
    }

    g_profilerRestoresSkipped[colourCopy ? 0 : 1]++;
    return true;
}

// The mapping of the comment above, for a draw of vertices from memory whose vertex shader passes both through:
// TEXCOORD0 names each pixel's own place in a texture that covers `target`.
static bool MapsOwnTexels(const uint8_t* vertices, uint32_t vertexCount, uint32_t stride, const GuestSurface* framebufferSurface,
    const GuestSurface* target, double tolerance)
{
    // POSITION (location 0) and TEXCOORD0 (location 4), 32-bit floats in stream 0.
    const GuestVertexDeclaration* declaration = g_pipelineState.vertexDeclaration;
    const RenderInputElement* position = nullptr;
    const RenderInputElement* texcoord = nullptr;
    for (uint32_t i = 0; i < declaration->inputElementCount; i++)
    {
        const RenderInputElement& element = declaration->inputElements[i];
        if (element.location == 0)
            position = &element;
        else if (element.location == 4)
            texcoord = &element;
    }

    auto floatComponents = [](const RenderInputElement* element)
        {
            if (element == nullptr || element->slotIndex != 0)
                return 0u;

            switch (element->format)
            {
            case RenderFormat::R32G32_FLOAT:
                return 2u;
            case RenderFormat::R32G32B32_FLOAT:
                return 3u;
            case RenderFormat::R32G32B32A32_FLOAT:
                return 4u;
            default:
                return 0u;
            }
        };

    const uint32_t positionComponents = floatComponents(position);
    const uint32_t texcoordComponents = floatComponents(texcoord);
    if (positionComponents == 0 || texcoordComponents == 0 || position->alignedByteOffset + positionComponents * 4 > stride ||
        texcoord->alignedByteOffset + 8 > stride || vertexCount == 0 || vertexCount > 64 ||
        (declaration->swappedTexcoords & 1) != 0) // Only 16-bit texture coordinates are swapped.
    {
        return false;
    }

    // Framebuffer coordinates as in GetFullScreenCoverage: the half-pixel offset of the framebuffer the draw
    // would bind (its colour attachment's size, else its depth attachment's), DXC's y negation, the viewport.
    const double offsetX = 1.0f / float(framebufferSurface->width);
    const double offsetY = -1.0f / float(framebufferSurface->height);
    const double width = double(target->width);
    const double height = double(target->height);

    for (uint32_t i = 0; i < vertexCount; i++)
    {
        const uint8_t* vertex = vertices + size_t(i) * stride;
        auto load = [](const uint8_t* data)
            {
                uint32_t value;
                memcpy(&value, data, sizeof(value));
                return double(std::bit_cast<float>(ByteSwap(value)));
            };

        const double x = load(vertex + position->alignedByteOffset);
        const double y = load(vertex + position->alignedByteOffset + 4);
        const double z = positionComponents >= 3 ? load(vertex + position->alignedByteOffset + 8) : 0.0;
        const double u = load(vertex + texcoord->alignedByteOffset);
        const double v = load(vertex + texcoord->alignedByteOffset + 4);

        const double fx = double(g_viewport.x) + (x + offsetX + 1.0) * double(g_viewport.width) * 0.5;
        const double fy = double(g_viewport.y) + (1.0 - (y + offsetY)) * double(g_viewport.height) * 0.5;

        if (!std::isfinite(fx) || !std::isfinite(fy) || !std::isfinite(u) || !std::isfinite(v) || !(z >= 0.0 && z <= 1.0) ||
            std::abs(u * width - fx) > tolerance || std::abs(v * height - fy) > tolerance)
        {
            return false;
        }
    }

    return true;
}

// Called for the render target of a draw, before its pending copies are made.
static bool TryCoverageHandOver(GuestSurface* surface, GuestSurface* depthStencil)
{
    if (!g_coverageHandOver || surface == nullptr || surface->destinationTextures.empty())
        return false;

    const auto& state = g_pipelineState;
    const uint32_t channels = FormatChannelMask(surface->format);
    if ((state.alphaBlendEnable && !BlendIgnoresDestination(state, surface->format)) || channels == 0 ||
        (state.colorWriteEnable & channels) != channels)
    {
        g_profilerCoverageMissBlend++;
        return false;
    }

    if (depthStencil != nullptr)
    {
        g_profilerCoverageMissDepth++;
        return false;
    }

    if (surface->destinationTextures.size() != 1)
    {
        g_profilerCoverageMissTextures++;
        return false;
    }

    GuestTexture* texture = *surface->destinationTextures.begin();
    if (!CanHandOver(surface, texture) || state.sampleCount != RenderSampleCount::COUNT_1)
    {
        g_profilerCoverageMissImage++;
        return false;
    }

    PipelineState variant = state;
    SanitizePipelineState(variant);

    // [Switch] SwitchExactCoverage: a draw that writes every pixel of the target needs neither the marks nor
    // the fix-up. The few edge pixels whose coverage the rasterizer decides get the old contents first
    // (FinishEdgePixels); the draw then overwrites those it covers, as it would after the copy.
    EdgePixels edges;
    if (g_exactCoverage && IsExactFullScreenDraw(variant, surface, edges))
    {
        const uint32_t sourceDescriptor = HandOverSurfaceImage(surface, texture);
        AddBarrier(texture, RenderTextureLayout::SHADER_READ);

        if (edges.count != 0)
        {
            g_pendingEdgePixels.mode = PendingEdgePixels::Mode::COPY;
            g_pendingEdgePixels.edges = edges;
            g_pendingEdgePixels.sourceDescriptor = sourceDescriptor;
            g_pendingEdgePixels.format = surface->format;
        }

        g_profilerExactHandOvers++;
        g_profilerCoverageHandOvers++;
        return true;
    }

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    // The render thread may pick a skinning variant for such a vertex shader; not worth mirroring here.
    if (variant.vertexShader->shaderCacheEntry != nullptr &&
        (variant.vertexShader->shaderCacheEntry->specConstantsMask & SPEC_CONSTANT_BONES_SPECIALIZED) != 0)
    {
        g_profilerCoverageMissVariant++;
        return false;
    }
#endif

    variant.coverageStencil = 1;
    const XXH64_hash_t hash = XXH3_64bits(&variant, sizeof(variant));
    auto findResult = g_pipelines.find(hash);
    if (findResult == g_pipelines.end() || findResult->second == nullptr)
    {
        if (g_coverageVariantsRequested.emplace(hash).second)
            EnqueueSwitchPipelineVariant(variant, hash);

        g_profilerCoverageMissVariant++;
        return false;
    }

    CoverageStencil* stencil = GetCoverageStencil(surface->width, surface->height);
    if (stencil == nullptr)
    {
        g_profilerCoverageMissImage++;
        return false;
    }

    const uint32_t sourceDescriptor = HandOverSurfaceImage(surface, texture);

    // Flushed with the draw's own barriers: the texture's image is read by the fix-up (and maybe the draw).
    AddBarrier(texture, RenderTextureLayout::SHADER_READ);
    if (stencil->layout != RenderTextureLayout::DEPTH_WRITE)
    {
        g_barrierMap[stencil->texture.get()] = RenderTextureLayout::DEPTH_WRITE;
        stencil->layout = RenderTextureLayout::DEPTH_WRITE;
    }

    // A value no pixel of the buffer holds since its last clear.
    g_coverageFixup.clearStencil = stencil->nextReference == 0 || stencil->nextReference > 0xFF;
    if (g_coverageFixup.clearStencil)
        stencil->nextReference = 1;
    g_coverageFixup.reference = stencil->nextReference++;

    g_coverageFixup.pending = true;
    g_coverageFixup.surface = surface;
    g_coverageFixup.stencil = stencil;
    g_coverageFixup.sourceDescriptor = sourceDescriptor;
    g_coverageFixup.drawPipeline = findResult->second.get();
    g_profilerCoverageHandOvers++;
    return true;
}

// In place of SetFramebuffer for the draw of a coverage hand-over, once every other pending copy is made.
static void BindCoverageFramebuffer()
{
    auto& commandList = g_commandLists[g_frame];
    GuestSurface* surface = g_coverageFixup.surface;
    RenderFramebuffer* framebuffer = GetCoverageFramebuffer(surface->texture, g_coverageFixup.stencil);
    if (g_framebuffer != framebuffer)
    {
        PassProfilerFramebuffer(surface, nullptr);
        g_profilerFramebufferChanges++;
        commandList->setFramebuffer(framebuffer);
        g_framebuffer = framebuffer;
    }

    // What SetFramebuffer does for a new target.
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfPixelOffsetX, 1.0f / float(framebuffer->getWidth()));
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfPixelOffsetY, -1.0f / float(framebuffer->getHeight()));
    g_dirtyStates.renderTargetAndDepthStencil = false;

    if (g_coverageFixup.clearStencil)
        commandList->clearDepthStencil(false, true, 0.0f, 0);
}

// After every draw: the fix-up of a coverage hand-over (see TryCoverageHandOver).
static void FinishCoverageFixup()
{
    if (!g_coverageFixup.pending)
        return;

    g_coverageFixup.pending = false;

    auto& commandList = g_commandLists[g_frame];
    GuestSurface* surface = g_coverageFixup.surface;
    commandList->setPipeline(GetCoverageFixupPipeline(surface->format));
    commandList->setStencilReference(g_coverageFixup.reference);
    commandList->setViewports(RenderViewport(0.0f, 0.0f, float(surface->width), float(surface->height), 0.0f, 1.0f));
    commandList->setScissors(RenderRect(0, 0, surface->width, surface->height));
    commandList->setGraphicsPushConstants(0, &g_coverageFixup.sourceDescriptor, 0, sizeof(uint32_t));
    commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);

    // The next draw goes back to the target's own framebuffer and state.
    g_dirtyStates.renderTargetAndDepthStencil = true;
    g_dirtyStates.viewport = true;
    g_dirtyStates.pipelineState = true;
    g_dirtyStates.scissorRect = true;

    if (g_deko3d)
    {
#if defined(__SWITCH__)
        // SwitchCopyKeepsVertexConstants (from MarathonRecomp-NX): the block uploaded last is still bound and intact.
        if (!g_copyKeepsVertexConstants)
#endif
        g_dirtyStates.vertexShaderConstants = true;
        g_dirtyStates.depthBias = true;
    }
}
#endif

static void ProcClear(const RenderCommand& cmd)
{
    const auto& args = cmd.clear;
#if defined(__SWITCH__)
    PrepassClose(PREPASS_CLOSE_CLEAR);
    HalfLayersClose();
    FrameLogClear(args.flags, args.color, args.z);
    if (SceneSkipsClear(args.flags))
        return;
    HeldDrawsBeforeClear(args.flags);
    if (g_sceneOnly.apart && (args.flags & D3DCLEAR_TARGET) != 0 && g_renderTarget == g_backBuffer)
        SceneOnlyCannot("a clear of the back buffer behind the scene's copy");

    // SwitchDepthRestoreAlias: a depth clear (of the whole buffer) of the target ends the alias with nothing to copy;
    // one of the source changes it, so the target gets its copy first. A depth buffer given a copy decided at submit
    // (SwitchSubmitTimeCopies) is rewritten entirely by it.
    if ((args.flags & D3DCLEAR_ZBUFFER) != 0 && g_depthStencil != nullptr)
    {
        if (g_depthAlias.target == g_depthStencil)
            g_depthAlias = {};
        else if (g_depthAlias.source == g_depthStencil)
            MaterializeDepthAlias(true);

        NoteConditionalSurfaceRewrite(g_depthStencil);
    }

    // Round 9 (SwitchCarryClears, SwitchSkipOverwrittenDepthClears): a waiting clear of a surface this clear
    // clears again is overwritten entirely by it and dropped; one of another surface goes out first, as only one
    // clear of each kind waits.
    if (g_deferredClear.pending && (args.flags & D3DCLEAR_TARGET) != 0 && g_renderTarget != nullptr)
    {
        if (g_renderTarget == g_deferredClear.surface)
        {
            g_deferredClear.pending = false;
            g_profilerClearsReplaced++;
        }
        else
        {
            IssueDeferredClear();
        }
    }

    if (g_temporal.live && (args.flags & D3DCLEAR_ZBUFFER) != 0)
        g_temporal.camera.Cleared(g_depthStencil);

    if (g_deferredDepthClear.pending && (args.flags & D3DCLEAR_ZBUFFER) != 0 && g_depthStencil != nullptr)
    {
        if (g_depthStencil == g_deferredDepthClear.surface)
        {
            g_deferredDepthClear.pending = false;
            g_profilerClearsReplaced++;
        }
        else
        {
            IssueDeferredDepthClear();
        }
    }
#endif

    GuestSurface* resolveTarget = g_renderTarget;
    GuestSurface* resolveDepth = g_depthStencil;

#if defined(__SWITCH__)
    // [Switch] SwitchLazyResolves: only the surfaces this clear overwrites need their pending copies now.
    if (g_lazyResolves)
    {
        if ((args.flags & D3DCLEAR_TARGET) == 0)
            resolveTarget = nullptr;
        if ((args.flags & D3DCLEAR_ZBUFFER) == 0)
            resolveDepth = nullptr;
    }

    // SwitchSkipDeadCopies: pending resolves nothing will read are dropped, not copied or handed over.
    g_resolveCopyTrigger = PASS_PROFILER_COPIES_AT_CLEAR;
    DropDeadPendingResolves(resolveTarget);
    DropDeadPendingResolves(resolveDepth);

    if (g_resolveHandOver)
    {
        if (g_renderTarget != nullptr && (args.flags & D3DCLEAR_TARGET) != 0)
            TryResolveHandOver(g_renderTarget);
        if (g_depthStencil != nullptr && (args.flags & D3DCLEAR_ZBUFFER) != 0)
            TryResolveHandOver(g_depthStencil);
    }

    g_resolveCopyTrigger = PASS_PROFILER_COPIES_AT_CLEAR;
#endif

    if (PopulateBarriersForStretchRect(resolveTarget, resolveDepth))
    {
        FlushBarriers();
        ExecutePendingStretchRectCommands(resolveTarget, resolveDepth);
    }

#if defined(__SWITCH__)
    // [Switch] SwitchSkipOverwrittenClears (DeferredClear): a colour-only clear (or one whose depth part has
    // no depth buffer) of a single-sampled target waits for the next command. Its transition goes out with
    // the next batch.
    if (g_skipOverwrittenClears && g_renderTarget != nullptr && (args.flags & D3DCLEAR_TARGET) != 0 &&
        ((args.flags & D3DCLEAR_ZBUFFER) == 0 || g_depthStencil == nullptr) &&
        g_renderTarget->sampleCount == RenderSampleCount::COUNT_1)
    {
        AddBarrier(g_renderTarget, RenderTextureLayout::COLOR_WRITE);
        g_deferredClear.pending = true;
        g_deferredClear.surface = g_renderTarget;
        g_deferredClear.color = RenderColor(args.color[0], args.color[1], args.color[2], args.color[3]);
        g_profilerClearsDeferred++;
        return;
    }

    // Round 9, SwitchSkipOverwrittenDepthClears (DeferredDepthClear): a clear of the depth buffer alone (D32F, no
    // stencil to clear; single-sampled) waits the same way. Its transition goes out with the next batch.
    if (g_deferDepthClears && g_depthStencil != nullptr && (args.flags & D3DCLEAR_ZBUFFER) != 0 &&
        ((args.flags & D3DCLEAR_TARGET) == 0 || g_renderTarget == nullptr) &&
        g_depthStencil->format == RenderFormat::D32_FLOAT && g_depthStencil->sampleCount == RenderSampleCount::COUNT_1)
    {
        AddBarrier(g_depthStencil, RenderTextureLayout::DEPTH_WRITE);
        g_deferredDepthClear.pending = true;
        g_deferredDepthClear.surface = g_depthStencil;
        g_deferredDepthClear.z = args.z;
        g_profilerDepthClearsDeferred++;
        return;
    }

    if ((args.flags & D3DCLEAR_ZBUFFER) != 0)
        SceneDepthReadsBeforeClear(g_depthStencil);
#endif

    AddBarrier(g_renderTarget, RenderTextureLayout::COLOR_WRITE);
    AddBarrier(g_depthStencil, RenderTextureLayout::DEPTH_WRITE);
    FlushBarriers();

    bool canClearInOnePass = (g_renderTarget == nullptr) || (g_depthStencil == nullptr) ||
        (g_renderTarget->width == g_depthStencil->width && g_renderTarget->height == g_depthStencil->height);

    if (canClearInOnePass)
        SetFramebuffer(g_renderTarget, g_depthStencil, true);

    auto& commandList = g_commandLists[g_frame];

    if (g_renderTarget != nullptr && (args.flags & D3DCLEAR_TARGET) != 0)
    {
        if (!canClearInOnePass)
            SetFramebuffer(g_renderTarget, nullptr, true);

        commandList->clearColor(0, RenderColor(args.color[0], args.color[1], args.color[2], args.color[3]));
    }

    if (g_depthStencil != nullptr && (args.flags & D3DCLEAR_ZBUFFER) != 0)
    {
        if (!canClearInOnePass)
            SetFramebuffer(nullptr, g_depthStencil, true);

        commandList->clearDepth(true, args.z);
#if defined(__SWITCH__)
        SceneNoteDepthCleared(g_depthStencil->texture);
#endif
    }
}

static void SetViewport(GuestDevice* device, GuestViewport* viewport)
{
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetViewport;
        cmd.setViewport.x = viewport->x;
        cmd.setViewport.y = viewport->y;
        cmd.setViewport.width = viewport->width;
        cmd.setViewport.height = viewport->height;
        cmd.setViewport.minDepth = viewport->minZ;
        cmd.setViewport.maxDepth = viewport->maxZ;
    });

    device->viewport.x = float(viewport->x);
    device->viewport.y = float(viewport->y);
    device->viewport.width = float(viewport->width);
    device->viewport.height = float(viewport->height);
    device->viewport.minZ = viewport->minZ;
    device->viewport.maxZ = viewport->maxZ;
}

static void ProcSetViewport(const RenderCommand& cmd)
{
    const auto& args = cmd.setViewport;

    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.x, args.x);
    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.y, args.y);
    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.width, args.width);
    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.height, args.height);
    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.minDepth, args.minDepth);
    SetDirtyValue<float>(g_dirtyStates.viewport, g_viewport.maxDepth, args.maxDepth);
    
    uint32_t specConstants = g_pipelineState.specConstants;
    if (args.minDepth > args.maxDepth)
        specConstants |= SPEC_CONSTANT_REVERSE_Z;
    else 
        specConstants &= ~SPEC_CONSTANT_REVERSE_Z;

    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.specConstants, specConstants);

    g_dirtyStates.scissorRect |= g_dirtyStates.viewport;
}

#if defined(__SWITCH__)
// [Switch] SwitchPatchedTextureTable. A bit for every texture that was given a second picture (DiffPatchTexture), at its address' hash and never taken
// back: no bit, no picture; with the bit the texture itself is asked. Few textures have one, and reading each one's record was a wait for memory.
static std::atomic<uint64_t> g_patchedTextures[16];

static uint32_t PatchedTextureBit(const GuestTexture* texture)
{
    return uint32_t((uint64_t(uintptr_t(texture)) * 0x9E3779B97F4A7C15ull) >> 54);
}

static void NotePatchedTexture(const GuestTexture* texture)
{
    const uint32_t bit = PatchedTextureBit(texture);
    g_patchedTextures[bit / 64].fetch_or(uint64_t(1) << (bit % 64), std::memory_order_release);
}

static bool MayBePatchedTexture(const GuestTexture* texture)
{
    const uint32_t bit = PatchedTextureBit(texture);
    return !g_patchedTextureTable.load(std::memory_order_relaxed) || (g_patchedTextures[bit / 64].load(std::memory_order_relaxed) >> (bit % 64) & 1) != 0;
}
#else
static constexpr bool MayBePatchedTexture(const GuestTexture*) { return true; }
#endif

static void SetTexture(GuestDevice* device, uint32_t index, GuestTexture* texture) 
{
    auto isPlayStation = Config::ControllerIcons == EControllerIcons::PlayStation;

    if (Config::ControllerIcons == EControllerIcons::Auto)
        isPlayStation = hid::g_inputDeviceController == hid::EInputDevice::PlayStation;

    if (isPlayStation && texture != nullptr && MayBePatchedTexture(texture) && texture->patchedTexture != nullptr)
        texture = texture->patchedTexture.get();

#if defined(__SWITCH__)
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::textures, index, uint64_t(uintptr_t(texture)));
#endif

    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetTexture;
        cmd.setTexture.index = index;
        cmd.setTexture.texture = texture;
    });
}

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// g_GatherableSlots bit of a slot, from its 2D texture and its sampler: point filtered both ways and
// without anisotropy (which the sampler state turns on only together with linear filtering).
static void UpdateGatherableSlot(uint32_t index)
{
    if (g_shadowGatherSpecBits == 0 || index >= 16)
        return;

    const uint32_t descriptorIndex = g_sharedConstants.texture2DIndices[index];
    const RenderSamplerDesc& samplerDesc = g_samplerDescs[index];
    const bool gatherable = descriptorIndex < TEXTURE_DESCRIPTOR_SIZE && g_textureDescriptorGatherable[descriptorIndex] &&
        samplerDesc.minFilter == RenderFilter::NEAREST && samplerDesc.magFilter == RenderFilter::NEAREST && !samplerDesc.anisotropyEnabled;

    uint32_t slots = g_sharedConstants.gatherableSlots;
    if (gatherable)
        slots |= 1u << index;
    else
        slots &= ~(1u << index);

#if defined(__SWITCH__)
    // A pipeline built for known-gatherable slots must not outlive the change (SpecializationBits).
    if (g_shadowGatherSpecialization && slots != g_sharedConstants.gatherableSlots)
        g_dirtyStates.pipelineState = true;
#endif

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.gatherableSlots, slots);
}
#endif

static void UpdateTextureSize(uint32_t index)
{
    const uint32_t descriptorIndex = g_sharedConstants.texture2DIndices[index];
    const float width = descriptorIndex < TEXTURE_DESCRIPTOR_SIZE ? g_textureDescriptorSizes[descriptorIndex][0] : 1.0f;
    const float height = descriptorIndex < TEXTURE_DESCRIPTOR_SIZE ? g_textureDescriptorSizes[descriptorIndex][1] : 1.0f;
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.textureSizes[index][0], width);
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.textureSizes[index][1], height);
    if (index == HALF_TEXEL_SLOT)
    {
        SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfTexel[0], 0.5f / width);
        SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.halfTexel[1], 0.5f / height);
    }

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    UpdateGatherableSlot(index);
#endif
}

static void SetTextureInRenderThread(uint32_t index, GuestTexture* texture)
{
    AddBarrier(texture, RenderTextureLayout::SHADER_READ);

    auto viewDimension = texture != nullptr ? texture->viewDimension : RenderTextureViewDimension::UNKNOWN;

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.texture2DIndices[index],
        viewDimension == RenderTextureViewDimension::TEXTURE_2D ? texture->descriptorIndex : TEXTURE_DESCRIPTOR_NULL_TEXTURE_2D);
    UpdateTextureSize(index);

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.texture3DIndices[index], texture != nullptr &&
        viewDimension == RenderTextureViewDimension::TEXTURE_3D ? texture->descriptorIndex : TEXTURE_DESCRIPTOR_NULL_TEXTURE_3D);

    // Check if there's a cubemap texture we recreated and assign it if it's valid. The shader will pick whichever is correct.
    if (viewDimension == RenderTextureViewDimension::TEXTURE_2D && texture->recreatedCubeMapTexture != nullptr)
    {
        texture = texture->recreatedCubeMapTexture.get();
        AddBarrier(texture, RenderTextureLayout::SHADER_READ);
        viewDimension = texture->viewDimension;
    }

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.textureCubeIndices[index], texture != nullptr &&
        viewDimension == RenderTextureViewDimension::TEXTURE_CUBE ? texture->descriptorIndex : TEXTURE_DESCRIPTOR_NULL_TEXTURE_CUBE);
}

static void SetSurface(uint32_t index, GuestSurface* surface)
{
    AddBarrier(surface, RenderTextureLayout::SHADER_READ);

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.texture2DIndices[index], surface->descriptorIndex);
    UpdateTextureSize(index);
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.texture3DIndices[index], uint32_t(TEXTURE_DESCRIPTOR_NULL_TEXTURE_3D));
    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.textureCubeIndices[index], uint32_t(TEXTURE_DESCRIPTOR_NULL_TEXTURE_CUBE));
}

static void ProcSetTexture(const RenderCommand& cmd)
{
    const auto& args = cmd.setTexture;

    // If a pending copy operation is detected, set the source surface. The indices will be fixed later if flushing is necessary.
    bool shouldSetTexture = true;
    if (args.texture != nullptr && args.texture->sourceSurface != nullptr)
    {
        // MSAA surfaces need to be resolved and cannot be used directly.
        if (args.texture->sourceSurface->sampleCount != RenderSampleCount::COUNT_1)
        {
            g_pendingMsaaResolves.emplace(args.texture->sourceSurface);
        }
        else
        {
            SetSurface(args.index, args.texture->sourceSurface);
            shouldSetTexture = false;
        }
    }
    
    if (shouldSetTexture)
        SetTextureInRenderThread(args.index, args.texture);
    
    g_textures[args.index] = args.texture;
}

static void SetScissorRect(GuestDevice* device, GuestRect* rect)
{
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetScissorRect;
        cmd.setScissorRect.top = rect->top;
        cmd.setScissorRect.left = rect->left;
        cmd.setScissorRect.bottom = rect->bottom;
        cmd.setScissorRect.right = rect->right;
    });
}

static void ProcSetScissorRect(const RenderCommand& cmd)
{
    const auto& args = cmd.setScissorRect;

    SetDirtyValue<int32_t>(g_dirtyStates.scissorRect, g_scissorRect.top, args.top);
    SetDirtyValue<int32_t>(g_dirtyStates.scissorRect, g_scissorRect.left, args.left);
    SetDirtyValue<int32_t>(g_dirtyStates.scissorRect, g_scissorRect.bottom, args.bottom);
    SetDirtyValue<int32_t>(g_dirtyStates.scissorRect, g_scissorRect.right, args.right);
}



static RenderShader* GetOrLinkShader(GuestShader* guestShader, uint32_t specConstants)
{
    if (g_deko3d ||
        guestShader->shaderCacheEntry == nullptr || 
        guestShader->shaderCacheEntry->specConstantsMask == 0)
    {
        std::lock_guard lock(guestShader->mutex);

        if (guestShader->shader == nullptr)
        {
            assert(guestShader->shaderCacheEntry != nullptr);

#if defined(__SWITCH__)
            deko3d_port::ShaderFacts facts;
            guestShader->shader = deko3d_port::CreateGameShader(g_device.get(), guestShader->shaderCacheEntry->hash, facts);
            std::copy_n(facts.constantBits, std::size(guestShader->constantBits), guestShader->constantBits);
            guestShader->vertexInputs.store(facts.vertexInputs, std::memory_order_release);
            if (guestShader->type == ResourceType::PixelShader)
            {
                // From what the packer read out of the shader. A Xenos kill instruction is never removable, whatever the
                // compiler made of the discards.
                const uint32_t specConstantsMask = guestShader->shaderCacheEntry->specConstantsMask;
                const uint32_t allowedKills = ((specConstantsMask & SPEC_CONSTANT_ALPHA_TEST) != 0 ? 1 : 0) +
                    ((specConstantsMask & SPEC_CONSTANT_BLEND_SKIP_ALPHA) != 0 ? 2 : 0);
                const bool hasKill = (guestShader->shaderCacheEntry->flags & SHADER_FLAG_PIXEL_KILL) != 0;
                guestShader->removableInDepthOnlyPass.store(
                    Config::SwitchDepthOnlyWithoutPixelShader && !hasKill && !facts.writesDepthOrMemory && facts.kills <= allowedKills,
                    std::memory_order_release);
                for (size_t i = 0; i < std::size(facts.inputComponentsRead); i++)
                    guestShader->inputComponentsRead[i].store(facts.inputComponentsRead[i], std::memory_order_release);
            }
#else
            guestShader->shader = g_device->createShader(g_shaderCache.get() + guestShader->shaderCacheEntry->dxilOffset, 
                guestShader->shaderCacheEntry->dxilSize, "main", RenderShaderFormat::DXIL);
#endif
        }

        return guestShader->shader.get();
    }

    specConstants &= guestShader->shaderCacheEntry->specConstantsMask;

    RenderShader* shader;
    {
        std::lock_guard lock(guestShader->mutex);
        shader = guestShader->linkedShaders[specConstants].get();
    }

#ifdef UNLEASHED_RECOMP_D3D12
    if (shader == nullptr)
    {
        static RecompMutex g_compiledSpecConstantLibraryBlobMutex;
        static ankerl::unordered_dense::map<uint32_t, ComPtr<IDxcBlob>> g_compiledSpecConstantLibraryBlobs;

        thread_local ComPtr<IDxcCompiler3> s_dxcCompiler;
        thread_local ComPtr<IDxcLinker> s_dxcLinker;
        thread_local ComPtr<IDxcUtils> s_dxcUtils;

        wchar_t specConstantsLibName[0x100];
        swprintf_s(specConstantsLibName, L"SpecConstants_%d", specConstants);

        ComPtr<IDxcBlob> specConstantLibraryBlob;
        {
            std::lock_guard lock(g_compiledSpecConstantLibraryBlobMutex);
            specConstantLibraryBlob = g_compiledSpecConstantLibraryBlobs[specConstants];
        }

        if (specConstantLibraryBlob == nullptr)
        {
            if (s_dxcCompiler == nullptr)
            {
                HRESULT hr = DxcCreateInstance(CLSID_DxcCompiler, IID_PPV_ARGS(s_dxcCompiler.GetAddressOf()));
                assert(SUCCEEDED(hr) && s_dxcCompiler != nullptr);
            }

            char libraryHlsl[0x100];
            sprintf_s(libraryHlsl, "export uint g_SpecConstants() { return %d; }", specConstants);

            DxcBuffer buffer{};
            buffer.Ptr = libraryHlsl;
            buffer.Size = strlen(libraryHlsl);

            const wchar_t* args[1];
            args[0] = L"-T lib_6_3";

            ComPtr<IDxcResult> result;
            HRESULT hr = s_dxcCompiler->Compile(&buffer, args, std::size(args), nullptr, IID_PPV_ARGS(result.GetAddressOf()));
            assert(SUCCEEDED(hr) && result != nullptr);

            hr = result->GetResult(specConstantLibraryBlob.GetAddressOf());
            assert(SUCCEEDED(hr) && specConstantLibraryBlob != nullptr);

            std::lock_guard lock(g_compiledSpecConstantLibraryBlobMutex);
            g_compiledSpecConstantLibraryBlobs.emplace(specConstants, specConstantLibraryBlob);
        }

        if (s_dxcLinker == nullptr)
        {
            HRESULT hr = DxcCreateInstance(CLSID_DxcLinker, IID_PPV_ARGS(s_dxcLinker.GetAddressOf()));
            assert(SUCCEEDED(hr) && s_dxcLinker != nullptr);
        }

        s_dxcLinker->RegisterLibrary(specConstantsLibName, specConstantLibraryBlob.Get());

        wchar_t shaderLibName[0x100];
        swprintf_s(shaderLibName, L"Shader_%d", guestShader->shaderCacheEntry->dxilOffset);

        ComPtr<IDxcBlobEncoding> shaderLibraryBlob;
        {
            std::lock_guard lock(guestShader->mutex);
            shaderLibraryBlob = guestShader->libraryBlob;
        }

        if (shaderLibraryBlob == nullptr)
        {
            if (s_dxcUtils == nullptr)
            {
                HRESULT hr = DxcCreateInstance(CLSID_DxcUtils, IID_PPV_ARGS(s_dxcUtils.GetAddressOf()));
                assert(SUCCEEDED(hr) && s_dxcUtils != nullptr);
            }

            HRESULT hr = s_dxcUtils->CreateBlobFromPinned(
                g_shaderCache.get() + guestShader->shaderCacheEntry->dxilOffset,
                guestShader->shaderCacheEntry->dxilSize,
                DXC_CP_ACP,
                shaderLibraryBlob.GetAddressOf());

            assert(SUCCEEDED(hr) && shaderLibraryBlob != nullptr);

            std::lock_guard lock(guestShader->mutex);
            guestShader->libraryBlob = shaderLibraryBlob;
        }

        s_dxcLinker->RegisterLibrary(shaderLibName, shaderLibraryBlob.Get());

        const wchar_t* libraryNames[] = { specConstantsLibName, shaderLibName };

        ComPtr<IDxcOperationResult> result;
        HRESULT hr = s_dxcLinker->Link(L"main", guestShader->type == ResourceType::VertexShader ? L"vs_6_0" : L"ps_6_0",
            libraryNames, std::size(libraryNames), nullptr, 0, result.GetAddressOf());

        assert(SUCCEEDED(hr) && result != nullptr);

        ComPtr<IDxcBlob> blob;
        hr = result->GetResult(blob.GetAddressOf());
        assert(SUCCEEDED(hr) && blob != nullptr);

        {
            std::lock_guard lock(guestShader->mutex);

            auto& linkedShader = guestShader->linkedShaders[specConstants];
            if (linkedShader == nullptr)
            {
                linkedShader = g_device->createShader(blob->GetBufferPointer(), blob->GetBufferSize(), "main", RenderShaderFormat::DXIL);
                guestShader->shaderBlobs.push_back(std::move(blob));
            }

            shader = linkedShader.get();
        }        
    }
#endif

    return shader;
}

#if defined(__SWITCH__)
// [Switch] SwitchSkipTransparentPixels: the SPEC_CONSTANT_BLEND_SKIP_* bit of a sanitized state whose blend
// leaves a pixel of the target exactly as it was when the shader's output is transparent (shader_common.h).
// UNORM targets only: the blend clamps their source values to [0, 1] first, so an output of 0 or less
// contributes exactly 0, and their texels are finite, so a destination factor of 1 keeps them. The discarded
// pixel must have no other effect: no depth write and no alpha to coverage (the port has no stencil or
// occlusion queries). With several samples a discard keeps all of them, as a blend that changes nothing does.
static uint32_t BlendSkipBits(const PipelineState& state)
{
    if (!g_skipTransparentPixels || !state.alphaBlendEnable || state.enableAlphaToCoverage ||
        (state.specConstants & SPEC_CONSTANT_ALPHA_TO_COVERAGE) != 0 ||
        (state.zWriteEnable && state.depthStencilFormat != RenderFormat::UNKNOWN))
    {
        return 0;
    }

    switch (state.renderTargetFormat)
    {
    case RenderFormat::R8_UNORM:
    case RenderFormat::R16G16_UNORM:
    case RenderFormat::R8G8B8A8_UNORM:
    case RenderFormat::B8G8R8A8_UNORM:
    case RenderFormat::R16G16B16A16_UNORM:
        break;
    default:
        return 0;
    }

    auto keepsDestination = [](RenderBlendOperation operation)
        {
            return operation == RenderBlendOperation::ADD || operation == RenderBlendOperation::REV_SUBTRACT;
        };

    // A destination factor of exactly 1 once the source is 0 (colour) or its alpha is 0 (ALPHA).
    auto factorOne = [](RenderBlend factor, bool sourceZero)
        {
            return factor == RenderBlend::ONE || factor == RenderBlend::INV_SRC_ALPHA ||
                (sourceZero && factor == RenderBlend::INV_SRC_COLOR);
        };

    const bool colorWritten = (state.colorWriteEnable & 0x7) != 0;
    const bool alphaWritten = (state.colorWriteEnable & 0x8) != 0;

    // _ALPHA: a source alpha of 0 or less. The colour source term is 0 through a SRC_ALPHA or ZERO factor; the
    // alpha source term is 0 whatever its factor (all are finite).
    const bool alphaSkip =
        (!colorWritten || ((state.srcBlend == RenderBlend::SRC_ALPHA || state.srcBlend == RenderBlend::ZERO) &&
            factorOne(state.destBlend, false) && keepsDestination(state.blendOp))) &&
        (!alphaWritten || (factorOne(state.destBlendAlpha, true) && keepsDestination(state.blendOpAlpha)));

    if (alphaSkip)
        return SPEC_CONSTANT_BLEND_SKIP_ALPHA;

    // _ZERO: all four outputs 0 or less, so every source term is 0 whatever its factor.
    const bool zeroSkip =
        (!colorWritten || (factorOne(state.destBlend, true) && keepsDestination(state.blendOp))) &&
        (!alphaWritten || (factorOne(state.destBlendAlpha, true) && keepsDestination(state.blendOpAlpha)));

    return zeroSkip ? SPEC_CONSTANT_BLEND_SKIP_ZERO : 0;
}
#endif

static void SanitizePipelineState(PipelineState& pipelineState)
{
    if (!pipelineState.zEnable)
    {
        pipelineState.zWriteEnable = false;
        pipelineState.zFunc = RenderComparisonFunction::LESS;
        pipelineState.slopeScaledDepthBias = 0.0f;
        pipelineState.depthBias = 0;
        pipelineState.depthStencilFormat = RenderFormat::UNKNOWN;
    }

    if (pipelineState.slopeScaledDepthBias == 0.0f)
        pipelineState.slopeScaledDepthBias = 0.0f; // Remove sign.

    if (!pipelineState.colorWriteEnable)
    {
        pipelineState.alphaBlendEnable = false;
        pipelineState.renderTargetFormat = RenderFormat::UNKNOWN;
    }

    if (!pipelineState.alphaBlendEnable)
    {
        pipelineState.srcBlend = RenderBlend::ONE;
        pipelineState.destBlend = RenderBlend::ZERO;
        pipelineState.blendOp = RenderBlendOperation::ADD;
        pipelineState.srcBlendAlpha = RenderBlend::ONE;
        pipelineState.destBlendAlpha = RenderBlend::ZERO;
        pipelineState.blendOpAlpha = RenderBlendOperation::ADD;
    }

    for (size_t i = 0; i < 16; i++)
    {
        if (!pipelineState.vertexDeclaration->vertexStreams[i])
            pipelineState.vertexStrides[i] = 0;
    }

    uint32_t specConstantsMask = 0;
    if (pipelineState.vertexShader->shaderCacheEntry != nullptr)
        specConstantsMask |= pipelineState.vertexShader->shaderCacheEntry->specConstantsMask;

    if (pipelineState.pixelShader != nullptr && pipelineState.pixelShader->shaderCacheEntry != nullptr)
        specConstantsMask |= pipelineState.pixelShader->shaderCacheEntry->specConstantsMask;

#if defined(__SWITCH__)
    {
        // The sinking variants only for pipelines whose early-out can skip pixels (alpha test, or transparent
        // pixels of a blend); the others run their code in its place, where the quad variant's two quad
        // shuffles would be for nothing.
        const uint32_t blendSkipBits = BlendSkipBits(pipelineState);
        const bool earlyOutSkips = (pipelineState.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0 ||
            (blendSkipBits & SPEC_CONSTANT_BLEND_SKIP_ALPHA) != 0;
        pipelineState.specConstants |= g_alphaTestEarlyOutBit | blendSkipBits |
            (earlyOutSkips ? g_alphaTestSinkBit | g_alphaTestQuadSinkBit : 0);
    }
#endif
    pipelineState.specConstants &= specConstantsMask;

#if defined(__SWITCH__) && defined(SPEC_CONSTANT_TEXTURE_SIZE)
    // Applied after masking on purpose: the bits are not in any shader's mask, and every pipeline path (render
    // thread, async, precompiled list) goes through here, so their hashes stay consistent.
    pipelineState.specConstants |= g_textureSizeSpecBits;
#endif
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    // Same reasoning. The bones bits (SPEC_CONSTANT_BONES_SPECIALIZED/HAS_BONES) are in the masks of
    // the shaders that use them but never in the state before masking: the render thread adds them to
    // a copy of the sanitized state (CreateGraphicsPipelineInRenderThread).
    pipelineState.specConstants |= g_shadowGatherSpecBits;
#endif
}

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// The render thread's pipeline specialized for the draw: for a vertex shader that branches on mrgHasBone,
// the variant for the draw's value (vertex boolean b0); for a pixel shader whose shadow gathers read only
// slots that are gatherable now, the variant without the check and the point-fetch fallback. Once a
// compiler thread has built it. Until then the skinning-only variant if there is one, else nullptr: the
// generic pipeline draws, exactly as before. All of them produce the same image.
static RenderPipeline* GetSpecializedPipeline(const PipelineState& pipelineState);
#endif

// `depthPrepass` (SwitchDepthPrepass): the same draw into the depth buffer alone, with the very vertex shader the pipeline has without it.
static std::unique_ptr<RenderPipeline> CreateGraphicsPipeline(const PipelineState& pipelineState, bool depthPrepass = false)
{
#ifdef ASYNC_PSO_DEBUG
    ++g_pipelinesCurrentlyCompiling;
#endif

    RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = g_pipelineLayout.get();
    desc.vertexShader = GetOrLinkShader(pipelineState.vertexShader, pipelineState.specConstants);
    desc.pixelShader = pipelineState.pixelShader != nullptr ? GetOrLinkShader(pipelineState.pixelShader, pipelineState.specConstants) : nullptr;
    desc.depthFunction = pipelineState.zFunc;
    desc.depthEnabled = pipelineState.zEnable;
    desc.depthWriteEnabled = pipelineState.zWriteEnable;
    desc.depthBias = pipelineState.depthBias;
    desc.slopeScaledDepthBias = pipelineState.slopeScaledDepthBias;
    desc.dynamicDepthBiasEnabled = g_capabilities.dynamicDepthBias;
    desc.depthClipEnabled = true;
    desc.primitiveTopology = pipelineState.primitiveTopology;
    desc.cullMode = pipelineState.cullMode;
    desc.renderTargetFormat[0] = pipelineState.renderTargetFormat;
    desc.renderTargetBlend[0].blendEnabled = pipelineState.alphaBlendEnable;
    desc.renderTargetBlend[0].srcBlend = pipelineState.srcBlend;
    desc.renderTargetBlend[0].dstBlend = pipelineState.destBlend;
    desc.renderTargetBlend[0].blendOp = pipelineState.blendOp;
    desc.renderTargetBlend[0].srcBlendAlpha = pipelineState.srcBlendAlpha;
    desc.renderTargetBlend[0].dstBlendAlpha = pipelineState.destBlendAlpha;
    desc.renderTargetBlend[0].blendOpAlpha = pipelineState.blendOpAlpha;
    desc.renderTargetBlend[0].renderTargetWriteMask = pipelineState.colorWriteEnable;
    desc.renderTargetCount = pipelineState.renderTargetFormat != RenderFormat::UNKNOWN ? 1 : 0;
    desc.depthTargetFormat = pipelineState.depthStencilFormat;

#if defined(__SWITCH__)
    // [Switch] SwitchLsfgSceneOnly: the game's colours; the alpha times what the draw leaves of what is below it.
    if (pipelineState.interfaceLayer != 0)
    {
        auto& blend = desc.renderTargetBlend[0];
        if (!blend.blendEnabled)
        {
            blend.blendEnabled = true;
            blend.srcBlend = RenderBlend::ONE;
            blend.dstBlend = RenderBlend::ZERO;
            blend.blendOp = RenderBlendOperation::ADD;
        }
        blend.srcBlendAlpha = RenderBlend::ZERO;
        blend.blendOpAlpha = RenderBlendOperation::ADD;
        switch (InterfaceLayer(pipelineState.interfaceLayer))
        {
        case InterfaceLayer::LeavesOneMinusAlpha: blend.dstBlendAlpha = RenderBlend::INV_SRC_ALPHA; break;
        case InterfaceLayer::LeavesAlpha: blend.dstBlendAlpha = RenderBlend::SRC_ALPHA; break;
        case InterfaceLayer::LeavesAll: blend.dstBlendAlpha = RenderBlend::ONE; break;
        default: blend.dstBlendAlpha = RenderBlend::ZERO; break;
        }
        blend.renderTargetWriteMask |= uint8_t(RenderColorWriteEnable::ALPHA);
    }

    // [Switch] SwitchCoverageHandOver: the same draw, marking every pixel it writes with the hand-over's
    // reference in an 8-bit stencil buffer of its own (the pass has no depth buffer; the colour output is
    // untouched).
    if (pipelineState.coverageStencil != 0)
    {
        desc.depthTargetFormat = RenderFormat::S8_UINT;
        desc.depthEnabled = false;
        desc.depthWriteEnabled = false;
        desc.stencilEnabled = true;
        desc.stencilReadMask = 0xFF;
        desc.stencilWriteMask = 0xFF;
        desc.stencilReference = 1;
        desc.dynamicStencilReferenceEnabled = true;
        desc.stencilFrontFace.passOp = RenderStencilOp::REPLACE;
        desc.stencilFrontFace.failOp = RenderStencilOp::KEEP;
        desc.stencilFrontFace.depthFailOp = RenderStencilOp::KEEP;
        desc.stencilFrontFace.compareFunction = RenderComparisonFunction::ALWAYS;
        desc.stencilBackFace = desc.stencilFrontFace;
    }

    // Depth-only draw (shadow maps, depth passes): with no colour target, no alpha test and no
    // alpha to coverage, a pixel shader that cannot write depth, the sample mask or kill has no
    // effect at all, so the pipeline is built without a fragment stage and the GPU skips fragment
    // shading for these draws. Depth, and therefore the image, is identical.
    if (desc.pixelShader != nullptr && desc.renderTargetCount == 0 &&
        pipelineState.depthStencilFormat != RenderFormat::UNKNOWN &&
        !pipelineState.enableAlphaToCoverage &&
        (pipelineState.specConstants & SPEC_CONSTANT_ALPHA_TEST) == 0 &&
        pipelineState.pixelShader->removableInDepthOnlyPass.load(std::memory_order_acquire))
    {
        desc.pixelShader = nullptr;
    }

    // SwitchDepthPrepassLeanVertices: as a pipeline without a pixel shader, whose vertex shader writes the position alone.
    if (depthPrepass && PrepassLeanShader(pipelineState.vertexShader))
        desc.pixelShader = nullptr;
#endif
    desc.multisampling.sampleCount = pipelineState.sampleCount;
    desc.alphaToCoverageEnabled = pipelineState.enableAlphaToCoverage;
    desc.inputElements = pipelineState.vertexDeclaration->inputElements.get();
    desc.inputElementsCount = pipelineState.vertexDeclaration->inputElementCount;
    
    // Constant 0: g_SpecConstants. 1-3: g_SpecUnusedOutputs0-2 (XenosRecomp-switch-perf.patch).
    RenderSpecConstant specConstants[4];
    for (uint32_t i = 0; i < std::size(specConstants); i++)
        specConstants[i].index = i;

    specConstants[0].value = pipelineState.specConstants;
    uint32_t specConstantCount = 1;

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    // Vertex outputs that nothing reads: all but the position without a pixel shader, otherwise every
    // component that no variant of the pixel shader loads (tools/deko3d/pack_shaders.py, input_components). The
    // vertex shader neither computes nor exports them (port_passes.py, vsdrop). Derived from the shaders and the pipeline state
    // alone, which the pipeline key covers. The hand-written shaders have no cache entry and keep all.
    if (g_trimVertexOutputs && pipelineState.vertexShader->shaderCacheEntry != nullptr)
    {
        for (uint32_t i = 0; i < 3; i++)
        {
            uint32_t read = ~0u;
            if (desc.pixelShader == nullptr)
                read = 0;
            else if (pipelineState.pixelShader->shaderCacheEntry != nullptr)
                read = pipelineState.pixelShader->inputComponentsRead[i].load(std::memory_order_acquire);

            const uint32_t components = std::min(SPEC_CONSTANT_UNUSED_OUTPUT_COMPONENT_COUNT - i * 32, 32u);
            specConstants[1 + i].value = ~read & (~0u >> (32 - components));
        }

        specConstantCount = 4;
    }

    // oC0 components nothing uses: not written (colour write mask, no colour target) and not read by
    // blending through a source-alpha factor, the alpha test or alpha to coverage. The translated pixel
    // shader writes 0 to them, so their math is dropped.
    if (g_trimPixelOutputs && desc.pixelShader != nullptr && pipelineState.pixelShader->shaderCacheEntry != nullptr)
    {
        auto readsSourceAlpha = [](RenderBlend blend)
            {
                return blend == RenderBlend::SRC_ALPHA || blend == RenderBlend::INV_SRC_ALPHA || blend == RenderBlend::SRC_ALPHA_SAT;
            };

        const uint32_t written = desc.renderTargetCount != 0 ? (pipelineState.colorWriteEnable & 0xF) : 0;
        uint32_t used = written;

        if (pipelineState.alphaBlendEnable && (written & 0x7) != 0 &&
            (readsSourceAlpha(pipelineState.srcBlend) || readsSourceAlpha(pipelineState.destBlend)))
        {
            used |= 0x8;
        }

        if ((pipelineState.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0 ||
            pipelineState.enableAlphaToCoverage)
        {
            used |= 0x8;
        }

        specConstants[0].value |= (~used & 0xFu) << SPEC_CONSTANT_UNUSED_COLOR_SHIFT;
    }
#endif

#if defined(__SWITCH__)
    // [deko3d] Constant 0 for the vertex shader, 4 for the pixel shader, each value with the bits its shader tests.
    // The hand-written shaders have no specialization constants.
    RenderSpecConstant stageConstants[6];
    for (uint32_t i = 0; i < 4; i++)
    {
        stageConstants[i].index = i;
        stageConstants[i].value = specConstants[i].value & pipelineState.vertexShader->constantBits[i];
    }
    stageConstants[4].index = deko3d_port::PIXEL_SPEC_CONSTANT;
    stageConstants[4].value = desc.pixelShader != nullptr ? specConstants[0].value & pipelineState.pixelShader->constantBits[0] : 0;
    // SwitchDeko3DEarlyZ. A shader that discards normally runs before the depth test. With no depth or stencil written the
    // discard has nothing to undo there, and nothing counts samples, so testing first gives the same pixels and skips
    // the hidden ones.
    stageConstants[5].index = deko3d_port::EARLY_Z_CONSTANT;
    stageConstants[5].value = Config::SwitchDeko3DEarlyZ && desc.depthEnabled && !desc.depthWriteEnabled && !desc.stencilEnabled &&
        desc.depthTargetFormat != RenderFormat::UNKNOWN;
    // SwitchEarlyDepthShaders: and for the listed shaders of draws that write depth.
    if (scene_rules::EarlyDepthDraw(SceneEarlyDepthListed(pipelineState.pixelShader), desc.depthEnabled &&
        desc.depthTargetFormat != RenderFormat::UNKNOWN, desc.depthWriteEnabled, pipelineState.enableAlphaToCoverage ||
        (pipelineState.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0, desc.stencilEnabled))
    {
        stageConstants[5].value = 1;
    }
    desc.specConstants = stageConstants;
    desc.specConstantsCount = std::size(stageConstants);
#else
    if (specConstants[0].value != 0 || specConstantCount > 1)
    {
        desc.specConstants = specConstants;
        desc.specConstantsCount = specConstantCount;
    }
#endif
    
    RenderInputSlot inputSlots[16]{};
    uint32_t inputSlotIndices[16]{};
    uint32_t inputSlotCount = 0;
    
    for (size_t i = 0; i < pipelineState.vertexDeclaration->inputElementCount; i++)
    {
        auto& inputElement = pipelineState.vertexDeclaration->inputElements[i];
        auto& inputSlotIndex = inputSlotIndices[inputElement.slotIndex];
    
        if (inputSlotIndex == NULL)
            inputSlotIndex = ++inputSlotCount;
    
        auto& inputSlot = inputSlots[inputSlotIndex - 1];
        inputSlot.index = inputElement.slotIndex;
        inputSlot.stride = pipelineState.vertexStrides[inputElement.slotIndex];
    
        if (pipelineState.instancing && inputElement.slotIndex != 0 && inputElement.slotIndex != 15)
            inputSlot.classification = RenderInputSlotClassification::PER_INSTANCE_DATA;
        else
            inputSlot.classification = RenderInputSlotClassification::PER_VERTEX_DATA;
    }
    
    desc.inputSlots = inputSlots;
    desc.inputSlotsCount = inputSlotCount;
    
#if defined(__SWITCH__)
    if (depthPrepass)
    {
        // Every specialization constant above is the colour pipeline's; plume picks the vertex shader's variant by the pixel shader and
        // then leaves that stage out.
        desc.renderTargetCount = 0;
        desc.renderTargetFormat[0] = RenderFormat::UNKNOWN;
        desc.alphaToCoverageEnabled = false;
        plume::Deko3DLeavePixelStageOut(true);
    }
#endif
    auto pipeline = g_device->createGraphicsPipeline(desc);
#if defined(__SWITCH__)
    if (depthPrepass)
        plume::Deko3DLeavePixelStageOut(false);
#endif

#ifdef ASYNC_PSO_DEBUG
    --g_pipelinesCurrentlyCompiling;
#endif

    return pipeline;
}

#if defined(__SWITCH__)
// [Switch] SwitchPipelineLookupCache. The render thread looks up the pipeline of every state it binds: it
// sanitizes a copy, hashes it, looks it up (and its specialized variants). Draws come back to the same few
// states, so the last results are kept, keyed by the raw state and the rest of what the lookup reads (the
// skinning boolean, the gatherable slots and the black lights, SpecializationBits). Storing any pipeline in g_pipelines
// (ProcAddPipeline, a creation here) starts a new generation: results found before are not used again.
// Shaders and vertex declarations are kept for good once created (CreateShader), as g_pipelines' keys need.
struct PipelineLookupEntry
{
    PipelineState state;
    uint32_t booleans = 0;
    uint32_t gatherableSlots = 0;
    uint32_t darkLightBits = 0;
    uint32_t generation = 0;
    RenderPipeline* pipeline = nullptr;
};

static PipelineLookupEntry g_pipelineLookups[64];
static uint32_t g_pipelineGeneration = 1;

static PipelineLookupEntry& PipelineLookupSlot(const PipelineState& state)
{
    uint64_t key = reinterpret_cast<uintptr_t>(state.vertexShader) ^ (reinterpret_cast<uintptr_t>(state.pixelShader) >> 3) ^
        (uint64_t(state.specConstants) << 32) ^ (uint64_t(state.colorWriteEnable) << 24) ^ (uint64_t(state.srcBlend) << 40) ^
        (uint64_t(state.destBlend) << 44) ^ (uint64_t(state.alphaBlendEnable) << 48) ^ (uint64_t(state.zEnable) << 49) ^
        (uint64_t(state.zWriteEnable) << 50) ^ (uint64_t(state.cullMode) << 52) ^ (uint64_t(state.renderTargetFormat) << 56) ^
        (uint64_t(g_darkLightBits) << 4);
    key *= 0x9E3779B97F4A7C15ull;
    return g_pipelineLookups[key >> (64 - 6)];
}
#endif

static RenderPipeline* FindOrCreateGraphicsPipeline(PipelineState pipelineState);

static RenderPipeline* CreateGraphicsPipelineInRenderThread(const PipelineState& pipelineState)
{
#if defined(__SWITCH__)
    if (g_pipelineLookupCache)
    {
        auto& entry = PipelineLookupSlot(pipelineState);
        const uint32_t booleans = g_sharedConstants.booleans & 0x1;
        if (entry.generation == g_pipelineGeneration && entry.booleans == booleans &&
            entry.gatherableSlots == g_sharedConstants.gatherableSlots && entry.darkLightBits == g_darkLightBits && memcmp(&entry.state, &pipelineState, sizeof(PipelineState)) == 0)
        {
            g_profilerPipelineCacheHits++;
            return entry.pipeline;
        }

        RenderPipeline* pipeline = FindOrCreateGraphicsPipeline(pipelineState);
        entry.state = pipelineState;
        entry.booleans = booleans;
        entry.gatherableSlots = g_sharedConstants.gatherableSlots;
        entry.darkLightBits = g_darkLightBits;
        entry.generation = g_pipelineGeneration;
        entry.pipeline = pipeline;
        return pipeline;
    }
#endif

    return FindOrCreateGraphicsPipeline(pipelineState);
}

static RenderPipeline* FindOrCreateGraphicsPipeline(PipelineState pipelineState)
{
    SanitizePipelineState(pipelineState);

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    if (RenderPipeline* specialized = GetSpecializedPipeline(pipelineState))
        return specialized;
#endif

    XXH64_hash_t hash = XXH3_64bits(&pipelineState, sizeof(pipelineState));
    auto& pipeline = g_pipelines[hash];
    if (pipeline == nullptr)
    {
#if defined(__SWITCH__)
        const auto createStart = std::chrono::steady_clock::now();
        pipeline = CreateGraphicsPipeline(pipelineState);
        const double createMs = std::chrono::duration<double, std::milli>(std::chrono::steady_clock::now() - createStart).count();
        g_profilerRenderThreadPipelines++;
        g_profilerRenderThreadPipelineMs += createMs;
        g_profilerRenderThreadPipelineLongestMs = std::max(g_profilerRenderThreadPipelineLongestMs, createMs);
#else
        pipeline = CreateGraphicsPipeline(pipelineState);
#endif
#if defined(__SWITCH__)
        g_pipelineGeneration++;
#endif

#ifdef ASYNC_PSO_DEBUG
        bool loading = *SWA::SGlobals::ms_IsLoading;

        if (loading)
            ++g_pipelinesCreatedAsynchronously;
        else
            ++g_pipelinesCreatedInRenderThread;

        pipeline->setName(fmt::format("{} {} {} {:X}", loading ? "ASYNC" : "",
            pipelineState.vertexShader->name, pipelineState.pixelShader != nullptr ? pipelineState.pixelShader->name : "<none>", hash));
        
        if (!loading)
        {
            std::lock_guard lock(g_debugMutex);
            g_pipelineDebugText = fmt::format(
                "PipelineState {:X}:\n"
                "  vertexShader: {}\n"
                "  pixelShader: {}\n"
                "  vertexDeclaration: {:X}\n"
                "  instancing: {}\n"
                "  zEnable: {}\n"
                "  zWriteEnable: {}\n"
                "  srcBlend: {}\n"
                "  destBlend: {}\n"
                "  cullMode: {}\n"
                "  zFunc: {}\n"
                "  alphaBlendEnable: {}\n"
                "  blendOp: {}\n"
                "  slopeScaledDepthBias: {}\n"
                "  depthBias: {}\n"
                "  srcBlendAlpha: {}\n"
                "  destBlendAlpha: {}\n"
                "  blendOpAlpha: {}\n"
                "  colorWriteEnable: {:X}\n"
                "  primitiveTopology: {}\n"
                "  vertexStrides[0]: {}\n"
                "  vertexStrides[1]: {}\n"
                "  vertexStrides[2]: {}\n"
                "  vertexStrides[3]: {}\n"
                "  renderTargetFormat: {}\n"
                "  depthStencilFormat: {}\n"
                "  sampleCount: {}\n"
                "  enableAlphaToCoverage: {}\n"
                "  specConstants: {:X}\n",
                hash,
                pipelineState.vertexShader->name,
                pipelineState.pixelShader != nullptr ? pipelineState.pixelShader->name : "<none>",
                reinterpret_cast<size_t>(pipelineState.vertexDeclaration),
                pipelineState.instancing,
                pipelineState.zEnable,
                pipelineState.zWriteEnable,
                magic_enum::enum_name(pipelineState.srcBlend),
                magic_enum::enum_name(pipelineState.destBlend),
                magic_enum::enum_name(pipelineState.cullMode),
                magic_enum::enum_name(pipelineState.zFunc),
                pipelineState.alphaBlendEnable,
                magic_enum::enum_name(pipelineState.blendOp),
                pipelineState.slopeScaledDepthBias,
                pipelineState.depthBias,
                magic_enum::enum_name(pipelineState.srcBlendAlpha),
                magic_enum::enum_name(pipelineState.destBlendAlpha),
                magic_enum::enum_name(pipelineState.blendOpAlpha),
                pipelineState.colorWriteEnable,
                magic_enum::enum_name(pipelineState.primitiveTopology),
                pipelineState.vertexStrides[0],
                pipelineState.vertexStrides[1],
                pipelineState.vertexStrides[2],
                pipelineState.vertexStrides[3],
                magic_enum::enum_name(pipelineState.renderTargetFormat),
                magic_enum::enum_name(pipelineState.depthStencilFormat),
                pipelineState.sampleCount,
                pipelineState.enableAlphaToCoverage,
                pipelineState.specConstants)
                + g_pipelineDebugText;
        }
#endif

#ifdef PSO_CACHING
        std::lock_guard lock(g_pipelineCacheMutex);
        g_pipelineStatesToCache.emplace(hash, pipelineState);
#endif
    }
    
    return pipeline.get();
}

static RenderTextureAddressMode ConvertTextureAddressMode(size_t value)
{
    switch (value)
    {
    case D3DTADDRESS_WRAP:
        return RenderTextureAddressMode::WRAP;
    case D3DTADDRESS_MIRROR:
        return RenderTextureAddressMode::MIRROR;
    case D3DTADDRESS_CLAMP:
        return RenderTextureAddressMode::CLAMP;
    case D3DTADDRESS_MIRRORONCE:
        return RenderTextureAddressMode::MIRROR_ONCE;
    case D3DTADDRESS_BORDER:
        return RenderTextureAddressMode::BORDER;
    default:
        assert(false && "Unknown texture address mode");
        return RenderTextureAddressMode::UNKNOWN;
    }
}

static RenderFilter ConvertTextureFilter(uint32_t value)
{
    switch (value)
    {
    case D3DTEXF_POINT:
    case D3DTEXF_NONE:
        return RenderFilter::NEAREST;
    case D3DTEXF_LINEAR:
        return RenderFilter::LINEAR;
    default:
        assert(false && "Unknown texture filter");
        return RenderFilter::UNKNOWN;
    }
}

static RenderBorderColor ConvertBorderColor(uint32_t value)
{
    switch (value)
    {
    case 0:
        return RenderBorderColor::TRANSPARENT_BLACK;
    case 1:
        return RenderBorderColor::OPAQUE_WHITE;
    default:
        assert(false && "Unknown border color");
        return RenderBorderColor::UNKNOWN;
    }
}

struct LocalRenderCommandQueue
{
    // Booleans, 16 samplers, up to 4 + 4 constant runs and the draw.
    static constexpr uint32_t MOST = 32;
    RenderCommand own[MOST];
    RenderCommand* commands = own;
    uint32_t count = 0;

#if defined(__SWITCH__)
    // SwitchCommandsInPlace: behind the batch's last command, where they will stay. Nothing else is sent between this and submit() (which looks).
    LocalRenderCommandQueue()
    {
        if (!g_commandsInPlace.load(std::memory_order_relaxed) || !ShouldBatchRenderCommands())
            return;

        auto& batch = g_deferredRenderCommands;
        if (batch.count + MOST > RenderCommandBatchCapacity()) [[unlikely]]
            FlushDeferredRenderCommands();
        commands = batch.commands + batch.count;
        __builtin_prefetch(commands + 5, 1, 3);
        __builtin_prefetch(commands + 7, 1, 3);
    }
#endif

    RenderCommand& enqueue()
    {
        assert(count < MOST);
        return commands[count++];
    }

    void submit()
    {
        if (ShouldBatchRenderCommands())
        {
            // The draw goes out together with the state changes that preceded it.
            auto& batch = g_deferredRenderCommands;
            if (commands == batch.commands + batch.count)
            {
                batch.count += count;
            }
            else
            {
                if (batch.count + count > RenderCommandBatchCapacity())
                    FlushDeferredRenderCommands();

                for (uint32_t i = 0; i < count; i++)
                    batch.commands[batch.count++] = commands[i];
            }

#if defined(__SWITCH__)
            // [Switch] SwitchBatchSeveralDraws. Each hand-over of the batch can wake the render thread,
            // which has usually gone to sleep between two draws: a kernel signal paid on this thread,
            // the bottleneck when the CPU limits the frame rate. The batch now goes out once it holds a
            // few draws' worth of commands (half its size), at the flush points (Present, unlocks, ImGui,
            // everything a caller waits for) or when the next draw would not fit. The order and the
            // content of the commands are unchanged: every one either carries its data or is flushed.
            if (g_batchSeveralDraws && batch.count < RenderCommandBatchThreshold())
                return;
#endif
            FlushDeferredRenderCommands();
        }
        else
        {
            g_renderQueue.enqueue_bulk(commands, count);
        }
    }
};

#if defined(__SWITCH__)
// The changed float constants of one stage, from the device's dirty flags: bit 63 - g means registers
// 4g..4g+3 (64 bytes) changed. Before, the whole span from the first changed group to the last one was
// copied, unchanged registers in between included. [Switch] SwitchSparseConstantCopies copies each run
// of consecutive changed groups instead (at most four; more runs copy the span as before). The render
// thread applies each copy to its own array, which already holds the unchanged registers, so it ends up
// with the same values either way.
static inline uint8_t* CopyConstants(const uint32_t* constants, uint32_t size) // size: a multiple of 64.
{
    auto& allocator = CurrentIntermediaryUploadAllocator();
    if (!g_commandsInPlace.load(std::memory_order_relaxed))
        return allocator.allocate(constants, size);

    uint8_t* const memory = allocator.allocate(size);
    const uint8_t* from = reinterpret_cast<const uint8_t*>(constants);
    for (uint8_t *to = memory, *end = memory + size; to != end; to += 64, from += 64)
    {
        __builtin_prefetch(to + 256, 1, 3); // (The next draws' lie behind it.)
        vst1q_u8_x4(to, vld1q_u8_x4(from));
    }
    return memory;
}

static void EnqueueShaderConstants(LocalRenderCommandQueue& queue, RenderCommandType type, const uint32_t* constants,
    uint64_t dirty, uint32_t groupCount)
{
    static constexpr uint32_t MAX_RUNS = 4;

    auto enqueue = [&](uint32_t group, uint32_t groups)
        {
            const uint32_t index = group * 16;
            const uint32_t size = groups * 64;
            auto& cmd = queue.enqueue();
            cmd.type = type;
            if (type == RenderCommandType::SetVertexShaderConstants)
            {
                cmd.setVertexShaderConstants.memory = CopyConstants(&constants[index], size);
                cmd.setVertexShaderConstants.index = index;
                cmd.setVertexShaderConstants.size = size;
            }
            else
            {
                cmd.setPixelShaderConstants.memory = CopyConstants(&constants[index], size);
                cmd.setPixelShaderConstants.index = index;
                cmd.setPixelShaderConstants.size = size;
            }
            return size;
        };

    // Groups past the stage's registers are not constants.
    if (groupCount < 64)
        dirty &= ~((uint64_t(1) << (64 - groupCount)) - 1);
    if (dirty == 0)
        return;

    const uint32_t first = std::countl_zero(dirty);
    const uint32_t end = 64 - std::countr_zero(dirty);
    const uint32_t spanBytes = (end - first) * 64;
    uint32_t copied = 0;

    bool sparse = false;
    if (g_sparseConstantCopies)
    {
        uint32_t runs = 0;
        for (uint64_t bits = dirty; bits != 0 && runs <= MAX_RUNS; runs++)
        {
            const uint32_t start = std::countl_zero(bits);
            const uint32_t length = std::countl_one(bits << start);
            bits = (start + length >= 64) ? 0 : (bits & (~uint64_t(0) >> (start + length)));
        }

        if (runs <= MAX_RUNS)
        {
            sparse = true;
            for (uint64_t bits = dirty; bits != 0;)
            {
                const uint32_t start = std::countl_zero(bits);
                const uint32_t length = std::countl_one(bits << start);
                copied += enqueue(start, length);
                bits = (start + length >= 64) ? 0 : (bits & (~uint64_t(0) >> (start + length)));
            }
        }
    }

    if (!sparse)
        copied = enqueue(first, end - first);

    AddGameThreadCount(g_profilerMainConstantSpanBytes, spanBytes);
    AddGameThreadCount(g_profilerMainConstantCopiedBytes, copied);
}
#endif

static void FlushRenderStateForMainThread(GuestDevice* device, LocalRenderCommandQueue& queue)
{
    constexpr size_t BOOL_MASK = 0x100000000000000ull;
    if ((device->dirtyFlags[4].get() & BOOL_MASK) != 0)
    {
        auto& cmd = queue.enqueue();
        cmd.type = RenderCommandType::SetBooleans;
        cmd.setBooleans.booleans = (device->vertexShaderBoolConstants[0].get() & 0xFF) | ((device->pixelShaderBoolConstants[0].get() & 0xFF) << 16);

        device->dirtyFlags[4] = device->dirtyFlags[4].get() & ~BOOL_MASK;
    }

#if defined(__SWITCH__)
    // The dirty samplers are bits 31-16 of the word (sampler i is bit 31 - i), read and cleared once.
    const uint64_t samplerDirtyFlags = device->dirtyFlags[3].get();
    if ((samplerDirtyFlags & 0xFFFF0000ull) != 0)
    {
        const bool filter = g_skipRedundantSamplerStates && EnterStateFilter();
        for (uint32_t dirty = uint32_t(samplerDirtyFlags >> 16) & 0xFFFF; dirty != 0;)
        {
            const uint32_t i = std::countl_zero(dirty) - 16;
            dirty &= ~(0x8000u >> i);

            const uint32_t data0 = device->samplerStates[i].data[0];
            const uint32_t data3 = device->samplerStates[i].data[3];
            const uint32_t data5 = device->samplerStates[i].data[5];

            // SwitchSkipRedundantSamplerStates (StateFilter).
            if (filter)
            {
                auto& filterState = g_stateFilter;
                uint32_t* known = filterState.samplerStates[i];
                if ((filterState.samplerStatesKnown & (1u << i)) != 0 && known[0] == data0 && known[1] == data3 && known[2] == data5)
                {
                    AddGameThreadCount(g_profilerStatesSkipped, 1);
                    continue;
                }

                filterState.samplerStatesKnown |= 1u << i;
                known[0] = data0;
                known[1] = data3;
                known[2] = data5;
            }

            auto& cmd = queue.enqueue();
            cmd.type = RenderCommandType::SetSamplerState;
            cmd.setSamplerState.index = i;
            cmd.setSamplerState.data0 = data0;
            cmd.setSamplerState.data3 = data3;
            cmd.setSamplerState.data5 = data5;
        }

        device->dirtyFlags[3] = samplerDirtyFlags & ~0xFFFF0000ull;
    }
#else
    for (uint32_t i = 0; i < 16; i++)
    {
        const size_t mask = 0x8000000000000000ull >> (i + 32);
        if (device->dirtyFlags[3].get() & mask)
        {
            auto& cmd = queue.enqueue();
            cmd.type = RenderCommandType::SetSamplerState;
            cmd.setSamplerState.index = i;
            cmd.setSamplerState.data0 = device->samplerStates[i].data[0];
            cmd.setSamplerState.data3 = device->samplerStates[i].data[3];
            cmd.setSamplerState.data5 = device->samplerStates[i].data[5];

            device->dirtyFlags[3] = device->dirtyFlags[3].get() & ~mask;
        }
    }
#endif

#if defined(__SWITCH__)
    uint64_t dirtyFlags = device->dirtyFlags[0].get();
    if (dirtyFlags != 0)
    {
        EnqueueShaderConstants(queue, RenderCommandType::SetVertexShaderConstants, device->vertexShaderFloatConstants, dirtyFlags, 64);
        device->dirtyFlags[0] = 0;
    }

    dirtyFlags = device->dirtyFlags[1].get();
    if (dirtyFlags != 0)
    {
        EnqueueShaderConstants(queue, RenderCommandType::SetPixelShaderConstants, device->pixelShaderFloatConstants, dirtyFlags, 56);
        device->dirtyFlags[1] = 0;
    }
#else
    uint64_t dirtyFlags = device->dirtyFlags[0].get();
    if (dirtyFlags != 0)
    {
        int startRegister = std::countl_zero(dirtyFlags);
        int endRegister = 64 - std::countr_zero(dirtyFlags);

        uint32_t index = startRegister * 16;
        uint32_t size = (endRegister - startRegister) * 64;

        auto& cmd = queue.enqueue();
        cmd.type = RenderCommandType::SetVertexShaderConstants;
        cmd.setVertexShaderConstants.memory = CurrentIntermediaryUploadAllocator().allocate(&device->vertexShaderFloatConstants[index], size);
        cmd.setVertexShaderConstants.index = index;
        cmd.setVertexShaderConstants.size = size;

        device->dirtyFlags[0] = 0;
    }

    dirtyFlags = device->dirtyFlags[1].get();
    if (dirtyFlags != 0)
    {
        int startRegister = std::countl_zero(dirtyFlags);
        int endRegister = std::min(56, 64 - std::countr_zero(dirtyFlags));

        uint32_t index = startRegister * 16;
        uint32_t size = (endRegister - startRegister) * 64;

        auto& cmd = queue.enqueue();
        cmd.type = RenderCommandType::SetPixelShaderConstants;
        cmd.setPixelShaderConstants.memory = CurrentIntermediaryUploadAllocator().allocate(&device->pixelShaderFloatConstants[index], size);
        cmd.setPixelShaderConstants.index = index;
        cmd.setPixelShaderConstants.size = size;

        device->dirtyFlags[1] = 0;
    }
#endif
}

static void ProcSetBooleans(const RenderCommand& cmd)
{
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    // The bound pipeline may be the variant for the other value of mrgHasBone (vertex boolean b0):
    // choose the pipeline again before the next draw.
    if (g_bonesSpecialization && ((g_sharedConstants.booleans ^ cmd.setBooleans.booleans) & 0x1) != 0)
        g_dirtyStates.pipelineState = true;
#endif

    SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.booleans, cmd.setBooleans.booleans);
}

#if defined(__SWITCH__)
// [Switch] SwitchSamplerCache. The sampler state words' bits ProcSetSamplerState reads (address modes, filters,
// border colour) and the anisotropic filtering setting give its description and descriptor, which are kept
// for the words seen last: a repeated state skips the conversions, the hash and the lookup. Every sampler
// description starts from the same default, and a description's descriptor never changes.
struct SamplerLookupEntry
{
    uint32_t key = ~0u;
    uint32_t anisotropicFiltering = 0;
    RenderSamplerDesc desc;
    uint32_t descriptorIndex = 0;
};

static SamplerLookupEntry g_samplerLookups[64];
#endif

static void ProcSetSamplerState(const RenderCommand& cmd)
{
    const auto& args = cmd.setSamplerState;

#if defined(__SWITCH__)
    SamplerLookupEntry* lookup = nullptr;
    if (g_samplerCache)
    {
        const uint32_t key = ((args.data0 >> 10) & 0x1FF) | (((args.data3 >> 19) & 0x3F) << 9) | ((args.data5 & 0x3) << 15);
        const uint32_t anisotropicFiltering = Config::AnisotropicFiltering;
        lookup = &g_samplerLookups[(key * 0x9E3779B1u) >> (32 - 6)];
        if (lookup->key == key && lookup->anisotropicFiltering == anisotropicFiltering)
        {
            g_profilerSamplerCacheHits++;

            auto& samplerDesc = g_samplerDescs[args.index];
            if (memcmp(&samplerDesc, &lookup->desc, sizeof(RenderSamplerDesc)) != 0)
            {
                samplerDesc = lookup->desc;
                SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.samplerIndices[args.index], lookup->descriptorIndex);

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
                UpdateGatherableSlot(args.index);
#endif
            }

            return;
        }

        lookup->key = key;
        lookup->anisotropicFiltering = anisotropicFiltering;
    }
#endif

    const auto addressU = ConvertTextureAddressMode((args.data0 >> 10) & 0x7);
    const auto addressV = ConvertTextureAddressMode((args.data0 >> 13) & 0x7);
    const auto addressW = ConvertTextureAddressMode((args.data0 >> 16) & 0x7);
    auto magFilter = ConvertTextureFilter((args.data3 >> 19) & 0x3);
    auto minFilter = ConvertTextureFilter((args.data3 >> 21) & 0x3);
    auto mipFilter = ConvertTextureFilter((args.data3 >> 23) & 0x3);
    const auto borderColor = ConvertBorderColor(args.data5 & 0x3);

#if defined(__SWITCH__)
    // Read once, so that a cached description matches the setting it is keyed by.
    const uint32_t anisotropicFiltering = lookup != nullptr ? lookup->anisotropicFiltering : uint32_t(Config::AnisotropicFiltering);
    bool anisotropyEnabled = anisotropicFiltering > 0 && mipFilter == RenderFilter::LINEAR;
#else
    bool anisotropyEnabled = Config::AnisotropicFiltering > 0 && mipFilter == RenderFilter::LINEAR;
#endif
    if (anisotropyEnabled)
    {
        magFilter = RenderFilter::LINEAR;
        minFilter = RenderFilter::LINEAR;
    }

    auto& samplerDesc = g_samplerDescs[args.index];

    bool dirty = false;

    SetDirtyValue(dirty, samplerDesc.addressU, addressU);
    SetDirtyValue(dirty, samplerDesc.addressV, addressV);
    SetDirtyValue(dirty, samplerDesc.addressW, addressW);
    SetDirtyValue(dirty, samplerDesc.minFilter, minFilter);
    SetDirtyValue(dirty, samplerDesc.magFilter, magFilter);
    SetDirtyValue(dirty, samplerDesc.mipmapMode, RenderMipmapMode(mipFilter));
#if defined(__SWITCH__)
    SetDirtyValue(dirty, samplerDesc.maxAnisotropy, anisotropyEnabled ? anisotropicFiltering : 16u);
#else
    SetDirtyValue(dirty, samplerDesc.maxAnisotropy, anisotropyEnabled ? Config::AnisotropicFiltering : 16u);
#endif
    SetDirtyValue(dirty, samplerDesc.anisotropyEnabled, anisotropyEnabled);
    SetDirtyValue(dirty, samplerDesc.borderColor, borderColor);

    if (dirty)
    {
        auto& [descriptorIndex, sampler] = g_samplerStates[XXH3_64bits(&samplerDesc, sizeof(RenderSamplerDesc))];
        if (descriptorIndex == NULL)
        {
            descriptorIndex = g_samplerStates.size();
            sampler = g_device->createSampler(samplerDesc);

            g_samplerDescriptorSet->setSampler(descriptorIndex - 1, sampler.get());
        }

        SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.samplerIndices[args.index], (descriptorIndex - 1) << SAMPLER_WORD_SHIFT);

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
        UpdateGatherableSlot(args.index);
#endif
    }

#if defined(__SWITCH__)
    // The slot's description is now this state's, and its descriptor index the description's.
    if (lookup != nullptr)
    {
        lookup->desc = samplerDesc;
        lookup->descriptorIndex = g_sharedConstants.samplerIndices[args.index];
    }
#endif
}

// Stores the byte-swapped words and says whether any of them changed, in one pass over them (before:
// swap into a copy, compare, copy). The stored values are the same.
static bool StoreSwappedConstants(uint32_t* destination, const uint32_t* source, uint32_t count)
{
    uint32_t difference = 0;
    for (uint32_t i = 0; i < count; i++)
    {
        const uint32_t value = ByteSwap(source[i]);
        difference |= destination[i] ^ value;
        destination[i] = value;
    }

    return difference != 0;
}

#if defined(__SWITCH__)
// The same, and which of the 64-byte groups changed (bit 0: the first; SwitchDeko3DConstantGroups). The words come in whole groups; if they
// ever do not, all of them count as changed.
static uint64_t StoreSwappedGroups(uint32_t* destination, const uint32_t* source, uint32_t index, uint32_t count)
{
    if (((index | count) & 15) != 0 || count > 1024)
        return StoreSwappedConstants(destination, source, count) ? ~0ull : 0;

    uint64_t groups = 0;
    for (uint32_t i = 0; i < count; i += 16)
        groups |= uint64_t(StoreSwappedConstants(destination + i, source + i, 16)) << (i / 16);
    return groups;
}
#endif

static void ProcSetVertexShaderConstants(const RenderCommand& cmd)
{
    auto& args = cmd.setVertexShaderConstants;
    assert((args.index * sizeof(uint32_t) + args.size) <= sizeof(g_vertexShaderConstants));

    // The game often sets constants to the values they already have. Only a real change needs
    // the 4 KB block to be uploaded again (and set 4 to be rebound).
#if defined(__SWITCH__)
    if (const uint64_t groups = StoreSwappedGroups(&g_vertexShaderConstants[args.index], reinterpret_cast<const uint32_t*>(args.memory),
        args.index, args.size / sizeof(uint32_t)); groups != 0)
#else
    if (StoreSwappedConstants(&g_vertexShaderConstants[args.index], reinterpret_cast<const uint32_t*>(args.memory),
        args.size / sizeof(uint32_t)))
#endif
    {
#if defined(__SWITCH__)
        g_pushedConstants.ChangedGroups(0, args.index, args.size / sizeof(uint32_t), groups);
        if (g_prepassOpen)
            g_prepassConstants.ChangedGroups(0, args.index, args.size / sizeof(uint32_t), groups);
#endif
        g_dirtyStates.vertexShaderConstants = true;
    }
}

static void ProcSetPixelShaderConstants(const RenderCommand& cmd)
{
    auto& args = cmd.setPixelShaderConstants;
    assert((args.index * sizeof(uint32_t) + args.size) <= sizeof(g_pixelShaderConstants));

#if defined(__SWITCH__)
    if (const uint64_t groups = StoreSwappedGroups(&g_pixelShaderConstants[args.index], reinterpret_cast<const uint32_t*>(args.memory),
        args.index, args.size / sizeof(uint32_t)); groups != 0)
#else
    if (StoreSwappedConstants(&g_pixelShaderConstants[args.index], reinterpret_cast<const uint32_t*>(args.memory),
        args.size / sizeof(uint32_t)))
#endif
    {
#if defined(__SWITCH__)
        g_pushedConstants.ChangedGroups(1, args.index, args.size / sizeof(uint32_t), groups);
#endif
        g_dirtyStates.pixelShaderConstants = true;
    }
}

static void ProcAddPipeline(const RenderCommand& cmd)
{
    auto& args = cmd.addPipeline;
    auto& pipeline = g_pipelines[args.hash];

    if (pipeline == nullptr)
    {
        pipeline = std::unique_ptr<RenderPipeline>(args.pipeline);
#if defined(__SWITCH__)
        g_pipelineGeneration++; // SwitchPipelineLookupCache: a lookup may now find it.
#endif
#ifdef ASYNC_PSO_DEBUG
        ++g_pipelinesCreatedAsynchronously;
#endif
    }
    else
    {
#ifdef ASYNC_PSO_DEBUG
        ++g_pipelinesDropped;
#endif
        delete args.pipeline;
    }
}

static constexpr int32_t COMMON_DEPTH_BIAS_VALUE = int32_t((1 << 24) * 0.002f);
static constexpr float COMMON_SLOPE_SCALED_DEPTH_BIAS_VALUE = 1.0f;

#if defined(__SWITCH__)
// [Switch] SwitchLazyResolves. A depth surface with pending copies, bound for a draw that does not write
// depth (depth test only), keeps them pending: its contents do not change, so the copies made later
// (when a draw writes it or samples its copy while it is bound, a clear, its destruction) or dropped at
// the end of the frame as before hold the same texels. Only while it is still a depth attachment and no
// texture slot holds one of its textures: then nothing changes layout and nothing needs the copy.
static bool CanLeaveDepthResolvesPending(const GuestSurface* surface)
{
    // Round 9: a depth buffer SwitchEagerDepthTransitions made ready for sampling goes back to being an
    // attachment (the draw's barrier); while no slot holds one of its textures that changes nothing they read.
    // (Round 15: DEPTH_READ too, the layout a read-only draw leaves it in: SwitchReadOnlyDepthSampling,
    // SwitchSampledSlotResolves, SwitchDepthRestoreAlias.)
    const bool attachment = surface->layout == RenderTextureLayout::DEPTH_WRITE || surface->layout == RenderTextureLayout::DEPTH_READ ||
        ((g_eagerDepthTransitions || g_scene.depthReadsBeforeClears) && surface->layout == RenderTextureLayout::SHADER_READ);
    if (surface->sampleCount != RenderSampleCount::COUNT_1 || !attachment)
        return false;

    for (const auto texture : surface->destinationTextures)
    {
        for (uint32_t i = 0; i < std::size(g_textures); i++)
        {
            if (g_textures[i] == texture)
                return false;
        }
    }

    return true;
}

// [Switch] Round 15, SwitchSampledSlotResolves. A draw that only tests its depth buffer while slots hold some of that
// buffer's pending textures, none of them a slot the draw's shaders can sample (the translator's sampler masks; every
// slot for the port's own shaders): the copy waits, and the buffer is attached read-only (DEPTH_READ), a layout in which
// those slots' later draws can still sample it (CanLeaveDepthResolvesPending leaves it waiting only when no slot holds
// one, since it keeps the buffer writable). The draw reads nothing through those slots and leaves the buffer as it is,
// so the copy, made later, holds the same texels.
static bool PendingTexturesBoundButUnsampled(const GuestSurface* surface)
{
    if (surface->sampleCount != RenderSampleCount::COUNT_1 || surface->format != RenderFormat::D32_FLOAT)
        return false;

    const uint32_t slotsRead = TextureSlotsRead(g_pipelineState.vertexShader) | TextureSlotsRead(g_pipelineState.pixelShader);
    bool bound = false;
    for (const auto texture : surface->destinationTextures)
    {
        for (uint32_t i = 0; i < std::size(g_textures); i++)
        {
            if (g_textures[i] == texture)
            {
                if ((slotsRead & (1u << i)) != 0)
                    return false;

                bound = true;
            }
        }
    }

    return bound;
}

// [Switch] Round 15, SwitchReadOnlyDepthSampling (from MarathonRecomp-NX). A draw that tests its depth buffer without
// writing it (this port's depth buffers are D32, without stencil) while a slot samples one of that buffer's pending
// resolves: the buffer is attached read-only (DEPTH_READ, where sampling is allowed too) and the slot keeps sampling
// the buffer itself, as it does while the resolve waits, instead of the copy being made first. The texels sampled are
// the buffer's, which the copy would have held: nothing changes the buffer before its copy is made (a draw writing
// depth, a clear or a resolve of it makes the copy first). The depth test reads the same values. Only for textures
// whose own view would give what the buffer's plain view gives: one level, the same format and size, an identity
// component mapping, single sample.
static bool CanSampleDepthReadOnly(const GuestSurface* surface)
{
    if (surface->sampleCount != RenderSampleCount::COUNT_1 || surface->format != RenderFormat::D32_FLOAT)
        return false;

    for (const auto texture : surface->destinationTextures)
    {
        const RenderComponentMapping& mapping = texture->viewDesc.componentMapping;
        if (!texture->handOverCapable || texture->format != surface->format || texture->width != surface->width ||
            texture->height != surface->height || texture->patchedTexture != nullptr ||
            texture->recreatedCubeMapTexture != nullptr || mapping.r != RenderSwizzle::IDENTITY ||
            mapping.g != RenderSwizzle::IDENTITY || mapping.b != RenderSwizzle::IDENTITY ||
            mapping.a != RenderSwizzle::IDENTITY)
        {
            return false;
        }
    }

    return true;
}

// [Switch] SwitchTrimConstantUploads. The bytes of a constant block a shader can read: its registers from
// c0 up to the end of the last constant it declares (the whole block if it indexes an array by a0 or aL,
// see XenosRecomp), rounded up to 256 bytes. Nothing past them is read, so nothing past them is copied.
// Hand-written shaders (no cache entry) get the whole block.
static uint32_t ConstantBytesToUpload(const GuestShader* shader, uint32_t blockSize)
{
    if (!g_trimConstantUploads || shader == nullptr || shader->shaderCacheEntry == nullptr)
        return blockSize;

    const uint32_t bytes = (shader->shaderCacheEntry->float4ConstantRegisters * 16 + 0xFF) & ~0xFFu;
    return std::min(bytes, blockSize);
}

// The pipeline of this state is built without a fragment stage (CreateGraphicsPipeline), so nothing
// reads the pixel shader constants.
static bool PipelineHasNoPixelStage(const PipelineState& state)
{
    if (state.pixelShader == nullptr)
        return true;

    const bool noColorTarget = !state.colorWriteEnable || state.renderTargetFormat == RenderFormat::UNKNOWN;
    const bool depthTarget = state.zEnable && state.depthStencilFormat != RenderFormat::UNKNOWN;
    return noColorTarget && depthTarget && !state.enableAlphaToCoverage && (state.specConstants & SPEC_CONSTANT_ALPHA_TEST) == 0 &&
        state.pixelShader->removableInDepthOnlyPass.load(std::memory_order_acquire);
}
#endif

#if defined(__SWITCH__)
#include <gpu/scene_passes.inl>
#include <gpu/lean_streams.inl>
#include <gpu/scene_only.inl>
#include <gpu/draw_state_check.inl>
#include <gpu/draw_bounds.inl>
#include <gpu/unseen_walk.inl>
#include <gpu/half_layers.inl>
#endif

static void FlushRenderStateForRenderThread()
{
    auto renderTarget = g_pipelineState.colorWriteEnable ? g_renderTarget : nullptr;
    auto depthStencil = g_pipelineState.zEnable ? g_depthStencil : nullptr;

#if defined(__SWITCH__)
    DrawStateBeforeFlush();
    ToneMapBeforeDraw(renderTarget, depthStencil); // (Before the other: it draws into the same target.)
    LastCopyBeforeDraw(renderTarget, depthStencil);
    if (g_sceneOnly.apart)
        SceneOnlyBeforeDraw(renderTarget);

    // SwitchDepthRestoreAlias: a draw that writes the source's depth changes it, one that writes the target's needs
    // the target's own values: the copy first. One that only tests the target is tested against the source.
    bool aliasedDepth = false;
    if (g_depthAlias.target != nullptr && depthStencil != nullptr)
    {
        if (depthStencil == g_depthAlias.source && g_pipelineState.zWriteEnable)
        {
            MaterializeDepthAlias(true);
        }
        else if (depthStencil == g_depthAlias.target)
        {
            if (g_pipelineState.zWriteEnable)
            {
                MaterializeDepthAlias(false);
            }
            else
            {
                depthStencil = g_depthAlias.source;
                aliasedDepth = true;
            }
        }
    }

    // SwitchSubmitTimeCopies: a depth buffer given a copy decided at submit is used by this draw.
    NoteConditionalSurfaceUse(depthStencil);

    if (g_deferredClear.pending)
        ResolveDeferredClear(renderTarget, depthStencil);

    // Round 9, SwitchSkipOverwrittenDepthClears: the waiting clear of this draw's depth buffer is made inside the
    // draw's own pass, once its framebuffer is bound, or not at all (but for the edge pixels) when the draw writes
    // every depth pixel regardless of the old values. A draw that does not use that depth buffer leaves it waiting.
    bool depthClearNow = false;
    EdgePixels depthClearEdges;
    depthClearEdges.count = 0;
    float depthClearValue = 0.0f;
    if (g_deferredDepthClear.pending && depthStencil != nullptr && depthStencil == g_deferredDepthClear.surface)
    {
        g_deferredDepthClear.pending = false;
        depthClearValue = g_deferredDepthClear.z;

        const bool sameSize = renderTarget == nullptr ||
            (renderTarget->width == depthStencil->width && renderTarget->height == depthStencil->height);
        if (sameSize && DrawReplacesDepth(depthStencil, depthClearEdges))
        {
            g_profilerDepthClearsSkipped++;
        }
        else if (!sameSize)
        {
            // The pass would clear only what both targets have in common.
            depthClearEdges.count = 0;
            IssueDeferredDepthClear();
        }
        else
        {
            depthClearNow = true;
            depthClearEdges.count = 0;
            SceneDepthReadsBeforeClear(depthStencil); // Its barriers go out with the draw's, before the clear.
        }
    }

    g_resolveCopyTrigger = PASS_PROFILER_COPIES_BEFORE_DRAW;

    // SwitchSkipDeadCopies: the pending resolves nothing will read are dropped before any copy or hand-over.
    DropDeadPendingResolves(renderTarget, g_currentDrawVertices.data != nullptr);

    if (renderTarget != nullptr && !renderTarget->destinationTextures.empty())
        TryCoverageHandOver(renderTarget, depthStencil);

    auto depthToResolve = depthStencil;
    g_depthReadOnly = false;
    if (aliasedDepth)
    {
        // SwitchDepthRestoreAlias: the source, read-only (its pending resolves stay; sampling them is allowed).
        depthToResolve = nullptr;
        g_depthReadOnly = true;
        g_profilerDepthAliasDraws++;
    }
    else if (g_lazyResolves && depthToResolve != nullptr && !depthToResolve->destinationTextures.empty() &&
        !g_pipelineState.zWriteEnable && CanLeaveDepthResolvesPending(depthToResolve))
    {
        depthToResolve = nullptr;
    }
    else if (g_sampledSlotResolves && g_lazyResolves && depthToResolve != nullptr && !depthToResolve->destinationTextures.empty() &&
        !g_pipelineState.zWriteEnable && !depthClearNow && depthClearEdges.count == 0 && !g_coverageFixup.pending &&
        PendingTexturesBoundButUnsampled(depthToResolve))
    {
        // SwitchSampledSlotResolves: read-only, its resolves left pending.
        depthToResolve = nullptr;
        g_depthReadOnly = true;
        g_profilerSampledSlotDraws++;
    }
    else if (g_readOnlyDepthSampling && depthToResolve != nullptr && !depthToResolve->destinationTextures.empty() &&
        !g_pipelineState.zWriteEnable && !depthClearNow && depthClearEdges.count == 0 && !g_coverageFixup.pending &&
        CanSampleDepthReadOnly(depthToResolve))
    {
        // SwitchReadOnlyDepthSampling: the buffer attached read-only, its resolves left pending.
        depthToResolve = nullptr;
        g_depthReadOnly = true;
        g_profilerReadOnlyDepthDraws++;
    }

    DropDeadPendingResolves(depthToResolve);

    bool foundAny = PopulateBarriersForStretchRect(renderTarget, depthToResolve);
#else
    auto depthToResolve = depthStencil;
    bool foundAny = PopulateBarriersForStretchRect(renderTarget, depthStencil);
#endif

    for (const auto surface : g_pendingMsaaResolves)
    {
        bool isDepthStencil = (surface->format == RenderFormat::D32_FLOAT);
        foundAny |= PopulateBarriersForStretchRect(isDepthStencil ? nullptr : surface, isDepthStencil ? surface : nullptr);
    }

    if (foundAny)
    {
        FlushBarriers();
        ExecutePendingStretchRectCommands(renderTarget, depthToResolve);

        for (const auto surface : g_pendingMsaaResolves)
        {
            bool isDepthStencil = (surface->format == RenderFormat::D32_FLOAT);
            ExecutePendingStretchRectCommands(isDepthStencil ? nullptr : surface, isDepthStencil ? surface : nullptr);
        }
    }

    if (!g_pendingMsaaResolves.empty())
        g_pendingMsaaResolves.clear();

#if defined(__SWITCH__)
    // [Switch] SwitchEagerSampleTransitions. The colour surface the previous draw rendered to, now left
    // for another one, has pending resolves: its textures sample it from now on. Its transition to
    // SHADER_READ goes out with this batch, which the change of render target makes anyway, instead of
    // in a batch of its own when a later draw of the new pass first samples it (a wait for idle in the
    // middle of the pass). Only the barrier moves; if the surface is rendered to again first, it goes
    // back with that change's batch.
    GuestSurface* const previousColorSurface = g_lastColorSurface;
    if (g_eagerSampleTransitions && g_lastColorSurface != nullptr && g_lastColorSurface != renderTarget &&
        renderTarget != nullptr && !g_lastColorSurface->destinationTextures.empty() &&
        g_lastColorSurface->sampleCount == RenderSampleCount::COUNT_1 && g_lastColorSurface != g_backBuffer)
    {
        AddBarrier(g_lastColorSurface, RenderTextureLayout::SHADER_READ);
    }

    if (renderTarget != nullptr)
        g_lastColorSurface = renderTarget;

    // Round 9, SwitchEagerDepthTransitions: the same for the depth buffer of the previous draw, left with pending
    // resolves for another depth buffer or another render target (not for a draw that only turns depth off, which
    // keeps the target). The shadow maps are sampled from the middle of the main pass, whose first such draw
    // otherwise ends the pass for a barrier batch of its own. A depth buffer bound again for draws that only test
    // depth still keeps its resolves pending (CanLeaveDepthResolvesPending).
    if (g_eagerDepthTransitions && g_lastDepthSurface != nullptr && g_lastDepthSurface != depthStencil &&
        (depthStencil != nullptr || renderTarget != previousColorSurface) && !g_lastDepthSurface->destinationTextures.empty() &&
        g_lastDepthSurface->sampleCount == RenderSampleCount::COUNT_1)
    {
        AddBarrier(g_lastDepthSurface, RenderTextureLayout::SHADER_READ);
    }

    if (depthStencil != nullptr)
        g_lastDepthSurface = depthStencil;

    LastCopyAtDraw(renderTarget, depthStencil);
#endif

    AddBarrier(renderTarget, RenderTextureLayout::COLOR_WRITE);
#if defined(__SWITCH__)
    AddBarrier(depthStencil, g_depthReadOnly ? RenderTextureLayout::DEPTH_READ : RenderTextureLayout::DEPTH_WRITE);
#else
    AddBarrier(depthStencil, RenderTextureLayout::DEPTH_WRITE);
#endif

#if defined(__SWITCH__)
    if (!g_barrierMap.empty() && !g_dirtyStates.renderTargetAndDepthStencil && !g_coverageFixup.pending)
        g_profilerMidPassBarrierBatches++;
#endif
    FlushBarriers();

#if defined(__SWITCH__)
    if (g_coverageFixup.pending)
        BindCoverageFramebuffer();
    else
#endif
    SetFramebuffer(renderTarget, depthStencil, false);
#if defined(__SWITCH__)
    g_depthReadOnly = false;
    FinishEdgePixels(renderTarget);

    // The waiting depth clear, in this pass (a coverage hand-over, whose framebuffer has no depth buffer of the
    // game's, never happens with a depth buffer bound: TryCoverageHandOver).
    if ((depthClearNow || depthClearEdges.count != 0) && !g_coverageFixup.pending)
    {
        g_commandLists[g_frame]->clearDepth(true, depthClearValue, depthClearEdges.count != 0 ? depthClearEdges.rects : nullptr,
            depthClearEdges.count);
        if (depthClearEdges.count == 0)
            SceneNoteDepthCleared(depthStencil->texture);
        PrepassClose(PREPASS_CLOSE_CLEAR);
    }
    if (g_temporal.live)
        NoteTemporalDraw();
    if (!g_scene.halfSizeLayers.empty())
        HalfLayersBeforeDraw(renderTarget, depthStencil);
#endif
    FlushViewport();
#if defined(__SWITCH__)
    if (depthStencil != nullptr)
        (depthStencil->texture == g_sceneZcullImage ? g_sceneCounters.depthDrawsWithZcull : g_sceneCounters.depthDrawsWithoutZcull)++;
    if (g_scene.smallColorFormat)
        SceneNoteColorDraw(renderTarget);
    if (g_passProfilerEnabled)
        SceneNoteLateDepth(renderTarget, depthStencil);
    if (g_scene.depthPrepass)
        PrepassBeforeDraw(renderTarget, depthStencil);
#endif

    auto& commandList = g_commandLists[g_frame];

    // D3D12 resets depth bias values to the pipeline values, even if they are dynamic.
    // We can reduce unnecessary calls by making common depth bias values part of the pipeline.
    if (g_capabilities.dynamicDepthBias && !g_deko3d)
    {
        bool useDepthBias = (g_depthBias != 0) || (g_slopeScaledDepthBias != 0.0f);

        int32_t depthBias = useDepthBias ? COMMON_DEPTH_BIAS_VALUE : 0;
        float slopeScaledDepthBias = useDepthBias ? COMMON_SLOPE_SCALED_DEPTH_BIAS_VALUE : 0.0f;

        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.depthBias, depthBias);
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.slopeScaledDepthBias, slopeScaledDepthBias);
    }

#if defined(__SWITCH__)
    // [deko3d] SwitchDeko3DDarkLights: the draw's lights choose the pixel shader's variant (SpecializationBits).
    if (g_deko3d && g_dirtyStates.pixelShaderConstants)
        SetDirtyValue(g_dirtyStates.pipelineState, g_darkLightBits, g_darkLights ? DarkLightBits() : 0);

    LeanBeforeFlush(g_coverageFixup.pending || g_halfLayers.draws); // (Before the hand-over's pipeline: it may mark the pipeline as new.)

    // A coverage hand-over draws with the stencil variant (its fix-up puts the usual pipeline back).
    if (g_coverageFixup.pending)
    {
        commandList->setPipeline(g_coverageFixup.drawPipeline);
        commandList->setStencilReference(g_coverageFixup.reference);
        g_dirtyStates.pipelineState = false;
    }
#endif

    if (g_dirtyStates.pipelineState)
    {
#if defined(__SWITCH__)
        g_boundScenePipeline = CreateGraphicsPipelineInRenderThread(g_sceneOnly.layer == InterfaceLayer::None ? LeanPipelineState() :
            SceneOnlyPipelineState(LeanPipelineState()));
        commandList->setPipeline(g_halfLayers.draws ? g_halfLayers.pipeline : g_boundScenePipeline);
#else
        commandList->setPipeline(CreateGraphicsPipelineInRenderThread(g_pipelineState));
#endif

        // D3D12 resets the depth bias values. Check if they need to be set again.
        if (g_capabilities.dynamicDepthBias && !g_deko3d)
            g_dirtyStates.depthBias = (g_depthBias != g_pipelineState.depthBias) || (g_slopeScaledDepthBias != g_pipelineState.slopeScaledDepthBias);
    }

    if (g_dirtyStates.depthBias && g_capabilities.dynamicDepthBias)
        commandList->setDepthBias(g_depthBias, 0.0f, g_slopeScaledDepthBias);

    bool uploadVertexShaderConstants = g_dirtyStates.vertexShaderConstants;
    bool uploadPixelShaderConstants = g_dirtyStates.pixelShaderConstants;
    bool uploadSharedConstants = g_dirtyStates.sharedConstants;

#if defined(__SWITCH__)
    // [Switch] SwitchSkipUnusedPixelConstants: a draw without a fragment stage leaves them dirty for the
    // next draw that has one (the retry below uploads all three blocks together if it has to).
    const bool skippedPixelConstants = uploadPixelShaderConstants && g_skipUnusedPixelConstants && PipelineHasNoPixelStage(g_pipelineState);
    if (skippedPixelConstants)
        uploadPixelShaderConstants = false;

    // [Switch] SwitchTrimConstantUploads: a block uploaded for a shader that reads fewer registers does
    // not cover this one's; upload it again.
    const uint32_t vertexConstantBytes = ConstantBytesToUpload(g_pipelineState.vertexShader, sizeof(g_vertexShaderConstants));
    const uint32_t pixelConstantBytes = ConstantBytesToUpload(g_pipelineState.pixelShader, sizeof(g_pixelShaderConstants));
    if (vertexConstantBytes > g_vertexConstantBytesUploaded)
        uploadVertexShaderConstants = true;
    if (!skippedPixelConstants && pixelConstantBytes > g_pixelConstantBytesUploaded)
        uploadPixelShaderConstants = true;

    // SwitchDeko3DPushConstants: what is new goes out with the draw's commands, and nothing is left to upload below.
    if (g_pushedConstants.On())
    {
        g_profilerConstantBytes += g_pushedConstants.Push(commandList.get(), g_vertexShaderConstants, vertexConstantBytes, g_pixelShaderConstants,
            skippedPixelConstants ? 0 : pixelConstantBytes, &g_sharedConstants, uploadSharedConstants, g_constantsUboBinding.boundSet == nullptr);
        g_constantsUboBinding.boundSet = PUSHED_CONSTANTS_BOUND;
        uploadVertexShaderConstants = uploadPixelShaderConstants = uploadSharedConstants = false;
    }
#endif

    for (uint32_t attempt = 0; attempt < 2; attempt++)
    {
        if (uploadVertexShaderConstants)
        {
#if defined(__SWITCH__)
            auto vertexShaderConstants = g_uploadAllocators[g_frame].allocateConstants(g_vertexShaderConstants, vertexConstantBytes,
                sizeof(g_vertexShaderConstants), 0x100);
            g_vertexConstantBytesUploaded = vertexConstantBytes;
            g_profilerConstantBytes += vertexConstantBytes;
            g_profilerConstantBytesSaved += sizeof(g_vertexShaderConstants) - vertexConstantBytes;
#else
            auto vertexShaderConstants = g_uploadAllocators[g_frame].allocate<false>(g_vertexShaderConstants, sizeof(g_vertexShaderConstants), 0x100);
#endif
            SetConstantsForDraw(vertexShaderConstants, 0);
        }

        if (uploadPixelShaderConstants)
        {
#if defined(__SWITCH__)
            auto pixelShaderConstants = g_uploadAllocators[g_frame].allocateConstants(g_pixelShaderConstants, pixelConstantBytes,
                sizeof(g_pixelShaderConstants), 0x100);
            g_pixelConstantBytesUploaded = pixelConstantBytes;
            g_profilerConstantBytes += pixelConstantBytes;
            g_profilerConstantBytesSaved += sizeof(g_pixelShaderConstants) - pixelConstantBytes;
#else
            auto pixelShaderConstants = g_uploadAllocators[g_frame].allocate<false>(g_pixelShaderConstants, sizeof(g_pixelShaderConstants), 0x100);
#endif
            SetConstantsForDraw(pixelShaderConstants, 1);
        }

        if (uploadSharedConstants)
        {
            auto sharedConstants = g_uploadAllocators[g_frame].allocate<false>(&g_sharedConstants, sizeof(g_sharedConstants), 0x100);
#if defined(__SWITCH__)
            // [deko3d] WholeHandles (tools/deko3d/port_passes.py, pass handle): the 2D, 3D and cube words are uploaded with their slot's
            // sampler over the texture's index. Shaders made without the pass mask both words and read the same handle.
            for (uint32_t i = 0; i < 48; i++)
                reinterpret_cast<uint32_t*>(sharedConstants.memory)[i] = reinterpret_cast<const uint32_t*>(&g_sharedConstants)[i] | g_sharedConstants.samplerIndices[i % 16];
#endif
            SetConstantsForDraw(sharedConstants, 2);
        }

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
        if (g_constantsUboBinding.InOneBuffer())
            break;

        // A block rolled over into a new 16 MB upload buffer while the others stayed in the
        // previous one. Upload all three again; they fit together in the fresh buffer.
        uploadVertexShaderConstants = true;
        uploadPixelShaderConstants = true;
        uploadSharedConstants = true;
#else
        break;
#endif
    }

#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
    g_constantsUboBinding.Bind(commandList.get());
#endif

#if defined(__SWITCH__)
    if (LeanBindStreams(commandList.get()))
    {
        g_dirtyStates.vertexStreamFirst = std::max<uint8_t>(g_dirtyStates.vertexStreamFirst, 1);
        g_dirtyStates.indices = false;
    }
#endif

    if (g_dirtyStates.vertexStreamFirst <= g_dirtyStates.vertexStreamLast)
    {
        commandList->setVertexBuffers(
            g_dirtyStates.vertexStreamFirst,
            g_vertexBufferViews + g_dirtyStates.vertexStreamFirst,
            g_dirtyStates.vertexStreamLast - g_dirtyStates.vertexStreamFirst + 1,
            g_inputSlots + g_dirtyStates.vertexStreamFirst);
    }

    if (g_dirtyStates.indices && (!g_deko3d || g_indexBufferView.buffer.ref != nullptr))
        commandList->setIndexBuffer(&g_indexBufferView);

#if defined(__SWITCH__)
    PrepassNoteStreams();
    if (g_scene.shadowCensus && depthStencil != nullptr &&
        scene_rules::ShadowMap(renderTarget != nullptr, true, depthStencil->width, depthStencil->height))
    {
        SceneShadowCensusDraw(depthStencil, g_boundScenePipeline);
    }
#endif
    g_dirtyStates = DirtyStates(false);

#if defined(__SWITCH__)
    if (skippedPixelConstants && !uploadPixelShaderConstants)
        g_dirtyStates.pixelShaderConstants = true;
    DrawStateAfterFlush();

    // SwitchSubmitTimeCopies: what this draw can sample.
    if (!g_conditionalCopies.empty())
        NoteConditionalCopyReads();
#endif
}

static RenderPrimitiveTopology ConvertPrimitiveType(uint32_t primitiveType)
{
    switch (primitiveType)
    {
    case D3DPT_POINTLIST:
        return RenderPrimitiveTopology::POINT_LIST;
    case D3DPT_LINELIST:
        return RenderPrimitiveTopology::LINE_LIST;
    case D3DPT_LINESTRIP:
        return RenderPrimitiveTopology::LINE_STRIP;
    case D3DPT_TRIANGLELIST:
    case D3DPT_QUADLIST:
        return RenderPrimitiveTopology::TRIANGLE_LIST;
    case D3DPT_TRIANGLESTRIP:
        return RenderPrimitiveTopology::TRIANGLE_STRIP;
    case D3DPT_TRIANGLEFAN:
        return g_capabilities.triangleFan ? RenderPrimitiveTopology::TRIANGLE_FAN : RenderPrimitiveTopology::TRIANGLE_LIST;
    default:
        assert(false && "Unknown primitive type");
        return RenderPrimitiveTopology::UNKNOWN;
    }
}

static void SetPrimitiveType(uint32_t primitiveType)
{
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.primitiveTopology, ConvertPrimitiveType(primitiveType));
}

static uint32_t CheckInstancing()
{
    uint32_t indexCount = 0;

    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.instancing, g_pipelineState.vertexDeclaration->indexVertexStream != 0);
    if (g_pipelineState.instancing)
    {
        // Index buffer is passed as a vertex stream
        indexCount = g_vertexBufferViews[g_pipelineState.vertexDeclaration->indexVertexStream].size / 4;
    }

    return indexCount;
}

static void UnsetInstancingStream()
{
    bool dirty = false;
    uint32_t index = g_pipelineState.vertexDeclaration->indexVertexStream;

#if defined(__SWITCH__)
    g_vertexStreamBuffers[index] = nullptr;
#endif
    SetDirtyValue(dirty, g_vertexBufferViews[index].buffer, RenderBufferReference{});
    SetDirtyValue(dirty, g_vertexBufferViews[index].size, 0u);
    SetDirtyValue(dirty, g_inputSlots[index].stride, 0u);

    if (dirty)
    {
        g_dirtyStates.vertexStreamFirst = std::min<uint8_t>(g_dirtyStates.vertexStreamFirst, index);
        g_dirtyStates.vertexStreamLast = std::max<uint8_t>(g_dirtyStates.vertexStreamLast, index);
    }
}

static void DrawPrimitive(GuestDevice* device, uint32_t primitiveType, uint32_t startVertex, uint32_t primitiveCount) 
{
#if defined(__SWITCH__)
    const UnseenDrawWatch watch(device, false);
#endif
    LocalRenderCommandQueue queue;
    FlushRenderStateForMainThread(device, queue);

    auto& cmd = queue.enqueue();
    cmd.type = RenderCommandType::DrawPrimitive;
    cmd.drawPrimitive.primitiveType = primitiveType;
    cmd.drawPrimitive.startVertex = startVertex;
    cmd.drawPrimitive.primitiveCount = primitiveCount;

    queue.submit();
}

static void ProcDrawPrimitive(const RenderCommand& cmd)
{
    const auto& args = cmd.drawPrimitive;

    SetPrimitiveType(args.primitiveType);

    uint32_t indexCount = CheckInstancing();
    if (indexCount > 0)
    {
        auto& vertexBufferView = g_vertexBufferViews[g_pipelineState.vertexDeclaration->indexVertexStream];

        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.buffer, vertexBufferView.buffer);
        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.size, vertexBufferView.size);
        SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.format, RenderFormat::R32_UINT);

        UnsetInstancingStream();
    }

#if defined(__SWITCH__)
    if (g_skipNoOpDraws && IsNoOpDraw())
    {
        g_profilerNoOpDraws++;
        FrameLogDraw("prim", args.primitiveCount, "no-op");
        return;
    }
    if (SceneSkipsDraw(args.primitiveCount))
        return;
    BoundsNoteOther(args.primitiveCount);

    if (g_skipRestoreDraws)
        IsIdentityRestore(nullptr, 0, 0);
    FrameLogDraw("prim", args.primitiveCount, nullptr);
#endif

    FlushRenderStateForRenderThread();

    auto& commandList = g_commandLists[g_frame];

#if defined(__SWITCH__)
    PassProfilerCountDraw();
#endif

    if (indexCount > 0)
        commandList->drawIndexedInstanced(indexCount, args.primitiveCount / indexCount, 0, 0, 0);
    else
        commandList->drawInstanced(args.primitiveCount, 1, args.startVertex, 0);

#if defined(__SWITCH__)
    if (indexCount > 0)
        PrepassDraw(true, indexCount, args.primitiveCount / indexCount, 0, 0);
    else
        PrepassDraw(false, args.primitiveCount, 1, args.startVertex, 0);
    DrawProfilerAfterDraw(args.primitiveCount, indexCount > 0);
    FinishCoverageFixup();
#endif
}

static void DrawIndexedPrimitive(GuestDevice* device, uint32_t primitiveType, int32_t baseVertexIndex, uint32_t startIndex, uint32_t primCount)
{
#if defined(__SWITCH__)
    const UnseenDrawWatch watch(device, true);
#endif
    LocalRenderCommandQueue queue;
    FlushRenderStateForMainThread(device, queue);

    auto& cmd = queue.enqueue();
    cmd.type = RenderCommandType::DrawIndexedPrimitive;
    cmd.drawIndexedPrimitive.primitiveType = primitiveType;
    cmd.drawIndexedPrimitive.baseVertexIndex = baseVertexIndex;
    cmd.drawIndexedPrimitive.startIndex = startIndex;
    cmd.drawIndexedPrimitive.primCount = primCount;
#if defined(__SWITCH__)
    cmd.drawIndexedPrimitive.walk = unseen_walk::g_drawn;
    UnseenBeforeDraw(device);
#endif

    queue.submit();
}

static void ProcDrawIndexedPrimitive(const RenderCommand& cmd)
{
    const auto& args = cmd.drawIndexedPrimitive;

    uint32_t indexCount = CheckInstancing();
    if (indexCount > 0)
        UnsetInstancingStream();

    SetPrimitiveType(args.primitiveType);

#if defined(__SWITCH__)
    if (g_skipNoOpDraws && IsNoOpDraw())
    {
        g_profilerNoOpDraws++;
        FrameLogDraw("indexed", args.primCount, "no-op");
        return;
    }
    if (SceneSkipsDraw(args.primCount))
        return;
    const BoundsVerdict bounds = BoundsBeforeDraw(args.primCount, args.startIndex, args.baseVertexIndex, args.walk);
    if (bounds == BoundsVerdict::Leave)
    {
        if (g_temporal.live) // (Drawn or not, it says which camera the scene has.)
            NoteTemporalDraw();
        DrawStateLeft();
        FrameLogDraw("indexed", args.primCount, "outside the view");
        return;
    }

    if (g_skipRestoreDraws)
        IsIdentityRestore(nullptr, 0, 0);
    FrameLogDraw("indexed", args.primCount, nullptr);
    LeanBeforeDraw(args.primCount, args.startIndex, args.baseVertexIndex);
#endif

    FlushRenderStateForRenderThread();

#if defined(__SWITCH__)
    PassProfilerCountDraw();
    BoundsMark(bounds, false);
    if (g_leanDraw != nullptr) // The stream begins with the draw's first index, and has its base in it.
        g_commandLists[g_frame]->drawIndexedInstanced(args.primCount, 1, 0, 0, 0);
    else
#endif
    g_commandLists[g_frame]->drawIndexedInstanced(args.primCount, 1, args.startIndex, args.baseVertexIndex, 0);
#if defined(__SWITCH__)
    BoundsMark(bounds, true);
    PrepassDraw(true, args.primCount, 1, args.startIndex, args.baseVertexIndex);
    g_leanDraw = nullptr;
    DrawProfilerAfterDraw(args.primCount, false);
    FinishCoverageFixup();
#endif
}

static void DrawPrimitiveUP(GuestDevice* device, uint32_t primitiveType, uint32_t primitiveCount, void* vertexStreamZeroData, uint32_t vertexStreamZeroStride)
{
#if defined(__SWITCH__)
    const UnseenDrawWatch watch(device, false, true);
#endif
    LocalRenderCommandQueue queue;
    FlushRenderStateForMainThread(device, queue);

    auto& cmd = queue.enqueue();
    cmd.type = RenderCommandType::DrawPrimitiveUP;
    cmd.drawPrimitiveUP.primitiveType = primitiveType;
    cmd.drawPrimitiveUP.primitiveCount = primitiveCount;
    cmd.drawPrimitiveUP.vertexStreamZeroData = CurrentIntermediaryUploadAllocator().allocate(vertexStreamZeroData, primitiveCount * vertexStreamZeroStride);
    cmd.drawPrimitiveUP.vertexStreamZeroSize = primitiveCount * vertexStreamZeroStride;
    cmd.drawPrimitiveUP.vertexStreamZeroStride = vertexStreamZeroStride;
    cmd.drawPrimitiveUP.csdFilterState = g_csdFilterState;
    
    queue.submit();
}

#if defined(__SWITCH__)
// The game composes its frame at the Resolution Scale's size and copies it, stretched, into the back buffer: the frame's
// first draw there, before the interface's. Whether the draw is that one, as it is known: a pixel shader that returns its one
// texture as it is (below), over the whole target, unblended. SwitchPostAntiAliasing smooths the scene there, SwitchUpscaler
// enlarges it, and SwitchFsr3 does both; with any other draw none does anything, nor where nothing of it is asked for.
static constexpr uint64_t SCENE_COPY_SHADER = 0x6C50210CBDA8A23A;

static bool TakesSceneCopy()
{
    if (!g_sceneCopyDue || g_renderTarget != g_backBuffer)
        return false;
    g_sceneCopyDue = false;

    const auto& state = g_pipelineState;
    const GuestTexture* scene = g_textures[0];
    if (scene == nullptr)
        return false;
    if (!g_sceneCopyIsFiltered && !deko3d_port::scene_scale::Enlarges(scene->width, scene->height, g_backBuffer->width, g_backBuffer->height))
        return false; // (An upscaler alone, and nothing to enlarge.)

    const uint64_t hash = DrawProfilerShaderId(state.pixelShader);
    EdgePixels edges;
    edges.count = 0;
    const char* reason = nullptr;
    if (hash != SCENE_COPY_SHADER)
        reason = "another shader";
    else if (state.alphaBlendEnable || state.colorWriteEnable != 0xF || (state.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0)
        reason = "blended or masked";
    else if (!GetFullScreenCoverage(g_backBuffer, edges))
        reason = "not the whole screen";

    static uint64_t s_said;
    static uint32_t s_lines;
    if (reason != nullptr && s_said != hash && s_lines < 16)
    {
        s_lines++;
        s_said = hash;
        fprintf(stderr, "[deko3d] a frame's first draw into the back buffer is not the scene's copy (%s): pixel shader %016llX, %ux%u to %ux%u\n", reason,
            (unsigned long long)hash, scene->width, scene->height, g_backBuffer->width, g_backBuffer->height);
    }
    return reason == nullptr;
}

// Before the draw's state is flushed: whether it copies the finished scene into the back buffer (TakesSceneCopy's test, which asks only where a pass of
// the port's own takes the copy's place).
static bool SceneOnlyTakesCopy()
{
    const auto& state = g_pipelineState;
    EdgePixels edges;
    edges.count = 0;
    return g_renderTarget == g_backBuffer && g_textures[0] != nullptr && DrawProfilerShaderId(state.pixelShader) == SCENE_COPY_SHADER &&
        !state.alphaBlendEnable && state.colorWriteEnable == 0xF && (state.specConstants & SPEC_CONSTANT_ALPHA_TEST) == 0 &&
        GetFullScreenCoverage(g_backBuffer, edges);
}

// CMAA2, in place. Before the draw's state is flushed: its texture still reads the surface that the scene was drawn into.
static void SmoothScene()
{
    GuestTexture* const scene = g_textures[0];
    GuestSurface* const surface = scene->sourceSurface;
    if (surface == nullptr || surface->sampleCount != RenderSampleCount::COUNT_1 || surface->format != BACKBUFFER_FORMAT)
    {
        static bool s_said;
        if (!s_said)
        {
            s_said = true;
            fprintf(stderr, "[cmaa2] does not run: the scene is %s\n", surface == nullptr ? "copied already" :
                surface->sampleCount != RenderSampleCount::COUNT_1 ? "multisampled" : "of another format");
        }
        return;
    }

    RunCmaa2(surface, surface->descriptorIndex);
    AddBarrier(surface, RenderTextureLayout::SHADER_READ);
}

// SwitchFsr3, in place of the copy. After the draw's state was flushed: its texture is ready to be sampled, its target bound.
static bool DrawFsr3()
{
    namespace fsr3 = deko3d_port::fsr3;
    auto& t = g_temporal;
    const GuestTexture* const scene = g_textures[0];
    const GuestBaseTexture* const image = scene->sourceSurface != nullptr ? static_cast<const GuestBaseTexture*>(scene->sourceSurface) : scene;
    const fsr3::SceneCamera::One* const camera = t.camera.Most();
    GuestSurface* const depth = camera != nullptr ? static_cast<GuestSurface*>(const_cast<void*>(camera->depth)) : nullptr;

    const char* reason = nullptr;
    if (depth == nullptr || camera->draws < 8)
        reason = "no scene drawn with a camera, at its size and with one sample a pixel";
    else if (!g_liveSurfaces.contains(depth) || (g_deferredDepthClear.pending && g_deferredDepthClear.surface == depth))
        reason = "the scene's depth is gone";
    else if (depth->width != scene->width || depth->height != scene->height)
        reason = "the picture is of another size than its depth";
    else if (image->format != BACKBUFFER_FORMAT)
        reason = "the picture is not in 8 bits a channel";
    else if (!fsr3::Suits(scene->width, scene->height, g_backBuffer->width, g_backBuffer->height))
        reason = "the picture is made smaller, or more than three times as large, or its passes could not be made";

    bool drawn = false;
    if (reason == nullptr)
    {
        // The velocity map as the motion blur read it: a pending resolve is still in the surface.
        GuestBaseTexture* velocity = t.velocity;
        if (t.velocity != nullptr && t.velocity->sourceSurface != nullptr)
            velocity = t.velocity->sourceSurface->sampleCount == RenderSampleCount::COUNT_1 ? t.velocity->sourceSurface : nullptr;

        AddBarrier(depth, RenderTextureLayout::SHADER_READ);
        AddBarrier(velocity, RenderTextureLayout::SHADER_READ);
        FlushBarriers();

        const double now = std::chrono::duration<double>(std::chrono::steady_clock::now().time_since_epoch()).count();
        const fsr3::Scene what = fsr3::SceneOf(*camera, t.history, scene->width, scene->height, g_backBuffer->width, t.jitter, now);

        static fsr3::Tables tables;
        if (tables.device == nullptr)
        {
            tables = { g_device.get(), g_imPipelineLayout.get(), g_textureDescriptorSet.get(), g_samplerDescriptorSet.get(), g_copyShader.get(), {},
                { SAMPLER_DESCRIPTOR_SIZE - 4, SAMPLER_DESCRIPTOR_SIZE - 5, SAMPLER_DESCRIPTOR_SIZE - 6 } };
            for (uint32_t& slot : tables.slots)
                slot = g_textureDescriptorAllocator.allocate();
        }

        if (fsr3::NeedsTextures(scene->width, scene->height, g_backBuffer->width, g_backBuffer->height))
            WaitForEarlierFrames();
        t.hasTextures = true;
        const fsr3::Frame frame = { g_sharedConstants.texture2DIndices[0], depth->descriptorIndex, velocity != nullptr ? velocity->descriptorIndex : fsr3::NONE,
            scene->width, scene->height, g_backBuffer->width, g_backBuffer->height, g_framebuffer, BACKBUFFER_FORMAT, Config::SwitchFsr3Sharpness };
        drawn = fsr3::Run(g_commandLists[g_frame].get(), tables, frame, what);
        if (!drawn)
            reason = "a frame could not be drawn";
    }

    static const char* s_said = "";
    static uint32_t s_lines;
    if (s_said != reason && s_lines < 32)
    {
        s_lines++;
        if (reason != nullptr)
            fprintf(stderr, "[fsr3] does not run: %s\n", reason);
        else
            fprintf(stderr, "[fsr3] runs, %s velocity map\n", t.velocity != nullptr ? "with the game's" : "without a");
    }
    s_said = reason;

    t.ran = drawn;
    if (drawn)
        RestoreStateAfterOwnPass();
    else
        t.history.ok = false;
    return drawn;
}

// The scene's copy with the options' anti-aliasing (FXAA, SMAA) and upscaler. After the draw's state was flushed: its texture is
// ready to be sampled, its target bound. False: nothing was recorded, and the game's own copy is drawn, which is also the bilinear
// upscaler, and what makes a scene that is larger than the screen smaller.
static bool DrawSceneCopy()
{
    namespace smooth = deko3d_port::smooth;
    namespace upscale = deko3d_port::upscale;

    const GuestTexture* const scene = g_textures[0];
    const upscale::Picture target = { 0, g_backBuffer->width, g_backBuffer->height };
    if (scene->width == 0 || scene->height == 0 || target.width == 0 || target.height == 0 || g_framebuffer == nullptr)
        return false;

    const bool sameSize = scene->width == target.width && scene->height == target.height;
    const EUpscaler upscaler = deko3d_port::scene_scale::Enlarges(scene->width, scene->height, target.width, target.height) ? g_post.upscaler :
        EUpscaler::Bilinear;
    const bool smooths = (g_post.antiAliasing == EPostAntiAliasing::FXAA || g_post.antiAliasing == EPostAntiAliasing::SMAA) &&
        !g_temporal.jittered; // (FSR 3.1 is the anti-aliasing too.)
    if (!smooths && upscaler == EUpscaler::Bilinear)
        return false;

    const GuestBaseTexture* const image = scene->sourceSurface != nullptr ? static_cast<const GuestBaseTexture*>(scene->sourceSurface) : scene;
    auto& commandList = g_commandLists[g_frame];

    // tools/deko3d/mako_check.py, cmaa2_check.py and scene_copy_check.py hold the one against the other.
    const bool dump = FrameDumpDue() && image->format == BACKBUFFER_FORMAT;
    const auto save = [&](uint32_t which, RenderTexture* texture, uint32_t width, uint32_t height, RenderTextureLayout layout)
        {
            if (!dump)
                return;
            RecordFrameDump(which, texture, width, height);
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(texture, layout));
        };

    // The game's samplers are numbered from 1 up, a few dozen in all: the table's last slots are free (RunCmaa2, DrawFsr3).
    static uint32_t s_slots[6];
    if (s_slots[0] == 0)
    {
        for (uint32_t& slot : s_slots)
            slot = g_textureDescriptorAllocator.allocate();
    }
    const upscale::Tables tables = { g_device.get(), g_imPipelineLayout.get(), g_textureDescriptorSet.get(), g_samplerDescriptorSet.get(),
        g_copyShader.get(), SAMPLER_DESCRIPTOR_SIZE - 3, SAMPLER_DESCRIPTOR_SIZE - 7, s_slots[5] };

    upscale::Picture source = { g_sharedConstants.texture2DIndices[0], scene->width, scene->height };
    RenderTexture* sourceTexture = image->texture;
    bool smoothed = false;
    if (smooths)
    {
        const smooth::Method method = g_post.antiAliasing == EPostAntiAliasing::FXAA ? smooth::Method::Fxaa : smooth::Method::Smaa;
        const smooth::Tables smoothTables = { tables.device, tables.layout, tables.textures, tables.samplers, tables.triangle,
            { s_slots[0], s_slots[1], s_slots[2], s_slots[3], s_slots[4] }, { SAMPLER_DESCRIPTOR_SIZE - 8, SAMPLER_DESCRIPTOR_SIZE - 9 },
            g_post.steps ? PassProfilerStep : nullptr };
        const smooth::Forms forms = { g_post.fxaaOrdered, g_post.smaaCopyWithEdges, g_post.smaaShortEdges,
            g_post.smaaBothEnds ? 2u : 1u };
        const smooth::Picture picture = { source.slot, source.width, source.height };
        const RenderTexture* const direct = sameSize ? g_backBuffer->texture : nullptr;

        // Everything that may be missing is made before anything is recorded: a smoothed scene has a way into the back buffer.
        if (smooth::NeedsTextures(method, picture, BACKBUFFER_FORMAT, direct))
            WaitForEarlierFrames();
        if (smooth::Prepare(smoothTables, method, picture, BACKBUFFER_FORMAT, direct, forms) &&
            (sameSize || upscale::PrepareSimple(tables, BACKBUFFER_FORMAT)))
        {
            save(4, sourceTexture, scene->width, scene->height, RenderTextureLayout::SHADER_READ);
            smooth::Run(commandList.get(), smoothTables, method, picture, direct, forms);
            if (g_post.steps && method == smooth::Method::Smaa)
                PassProfilerStep(nullptr);
            smoothed = true;
            if (sameSize)
            {
                save(5, g_backBuffer->texture, target.width, target.height, RenderTextureLayout::COLOR_WRITE);
                commandList->setFramebuffer(g_framebuffer); // (SMAA's has its mask as depth: the interface would be tested against it.)
                RestoreStateAfterOwnPass();
                return true;
            }
            source.slot = smoothTables.slots[0];
            sourceTexture = smooth::Own();
            save(5, sourceTexture, scene->width, scene->height, RenderTextureLayout::SHADER_READ);
        }
    }
    if (!smoothed && upscaler == EUpscaler::Bilinear)
        return false;

    save(2, sourceTexture, scene->width, scene->height, RenderTextureLayout::SHADER_READ);
    const float sharpness = Config::SwitchMakoSharpness;
    bool drawn = false;
    if (upscaler == EUpscaler::MAKO)
    {
        drawn = upscale::Run(commandList.get(), tables, source, target, g_framebuffer, BACKBUFFER_FORMAT, sharpness,
            !g_post.makoGather ? upscale::Form::Fetch : g_post.registers ? upscale::Form::GatherRegisters : upscale::Form::Gather);
    }
    else if (upscaler == EUpscaler::FSR1)
    {
        if (upscale::Fsr1NeedsTexture(target, BACKBUFFER_FORMAT, sharpness))
            WaitForEarlierFrames();
        drawn = upscale::RunFsr1(commandList.get(), tables, source, target, g_framebuffer, BACKBUFFER_FORMAT, sharpness);
    }
    else if (upscaler == EUpscaler::Nearest)
        drawn = upscale::RunSimple(commandList.get(), tables, source, target, g_framebuffer, BACKBUFFER_FORMAT, upscale::Simple::Nearest);
    if (!drawn && smoothed) // (Bilinear, a larger scene, or an upscaler that does not run.)
        drawn = upscale::RunSimple(commandList.get(), tables, source, target, g_framebuffer, BACKBUFFER_FORMAT, upscale::Simple::Bilinear);

    if (drawn)
        save(3, g_backBuffer->texture, target.width, target.height, RenderTextureLayout::COLOR_WRITE);
    if (drawn || smoothed)
        RestoreStateAfterOwnPass();
    return drawn;
}
#endif

#if defined(__SWITCH__)
// The phase "downtwice": whether the frame's first downsampling (the scene's bright parts, 320x180) takes its time by itself or waits
// for what the scene left to be written out. Drawn over itself, which changes nothing.
static bool DrawsDownsamplingTwice()
{
    const auto& state = g_pipelineState;
    return g_post.downsampleTwice && !state.alphaBlendEnable && g_renderTarget != nullptr && g_renderTarget->format == RenderFormat::R16G16B16A16_FLOAT &&
        g_renderTarget->width == g_backBuffer->width / 4 && !(state.zEnable && g_depthStencil != nullptr) && !g_coverageFixup.pending &&
        GameShaderHash(state.pixelShader) == 0x3016DA5F348C87A7;
}

// Phase [movebox], a measurement with a wrong picture outside the box: the motion blur's five full-screen draws (the halving and the two blurs
// after the depth of field's mix, the blur itself, the laying over) in the middle eighth of their targets alone. What a limit to
// the pixels that move could save at most, before what finding them costs.
static bool g_motionBlurChain = false; // Between the mix and the laying over.

static void LimitMotionBlurToBox()
{
    if (!g_post.motionBlurInBox || g_renderTarget == nullptr)
        return;

    const XXH64_hash_t shader = GameShaderHash(g_pipelineState.pixelShader);
    if (shader == 0x65325B9C7DA3DB04 || shader == 0xFB79F59782376846)
    {
        g_motionBlurChain = true;
        return;
    }
    const bool over = shader == 0x6C50210CBDA8A23A && g_pipelineState.alphaBlendEnable && g_pipelineState.destBlend == RenderBlend::INV_SRC_ALPHA;
    if (!g_motionBlurChain || (!over && shader != 0x891B8684FB17752B && shader != 0xC47F2F91BA2A5D86 && shader != 0x7D9F06B0E048B75D &&
        shader != 0x6B9732B4CD7E7740 && g_pipelineState.pixelShader != g_enhancedMotionBlurShader.get()))
    {
        return;
    }
    if (over)
        g_motionBlurChain = false;

    const int32_t width = g_renderTarget->width, height = g_renderTarget->height;
    g_commandLists[g_frame]->setScissors(RenderRect(width * 3 / 8, height / 4, width * 5 / 8, height * 3 / 4));
    g_dirtyStates.scissorRect = true; // The next draw sets its own again.
}

// SwitchPostMergeGlow. The game adds its glow to the picture and then, over the same pixels of the same target, writes how
// blurred the depth of field makes each one into the alpha. The glow's draw is left out when the next draw is found to be that
// one, which then writes both: the glow blended into the colour as before, its own value in the alpha. No bit is different:
// the alpha that the glow leaves is overwritten, and nothing reads the target in between.
struct WaitingGlow
{
    bool waits = false;
    uint32_t texture = 0; // the words of slot 0 at the glow's draw
    uint32_t sampler = 0;
};
static WaitingGlow g_waitingGlow;

static constexpr XXH64_hash_t GLOW_PIXEL_SHADER = 0x6C50210CBDA8A23A;
static constexpr XXH64_hash_t GLOW_VERTEX_SHADER = 0x0965929BAA69F0AE;
static constexpr XXH64_hash_t DOF_VERTEX_SHADER = 0x135289E4F64C6EEA;
static constexpr uint32_t GLOW_SLOT = 10; // Neither shader uses it.

static XXH64_hash_t CachedShaderHash(const GuestShader* shader)
{
    return shader != nullptr && shader->shaderCacheEntry != nullptr ? shader->shaderCacheEntry->hash : 0;
}

// Why the glow is drawn on its own, once a reason.
static bool GlowIsDrawnAlone(const char* reason)
{
    static const char* s_said[16];
    for (const char*& said : s_said)
    {
        if (said == reason)
            break;
        if (said == nullptr)
        {
            said = reason;
            fprintf(stderr, "[post] the glow is drawn on its own: %s\n", reason);
            break;
        }
    }
    return false;
}

static bool GlowWaitsForNextDraw(const RenderCommand& glowDraw)
{
    const auto& state = g_pipelineState;
    if (!g_post.mergeGlow || CachedShaderHash(state.pixelShader) != GLOW_PIXEL_SHADER || !state.alphaBlendEnable)
        return false;

    constexpr uint32_t ALPHA_TESTS = SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE;
    const auto& glow = glowDraw.drawPrimitiveUP;
    const GuestSurface* target = g_renderTarget;
    const GuestTexture* texture = g_textures[0];
    if (target == nullptr || texture == nullptr || glow.vertexStreamZeroData == nullptr || state.vertexDeclaration == nullptr ||
        CachedShaderHash(state.vertexShader) != GLOW_VERTEX_SHADER || state.srcBlend != RenderBlend::ONE ||
        state.destBlend != RenderBlend::ONE || state.blendOp != RenderBlendOperation::ADD)
    {
        return false; // The motion blur's mix, or another copy.
    }
    if (state.colorWriteEnable != uint32_t(RenderColorWriteEnable::ALL))
        return GlowIsDrawnAlone("it does not write all channels");
    if ((state.specConstants & ALPHA_TESTS) != 0)
        return GlowIsDrawnAlone("it has an alpha test");
    if (target->sampleCount != RenderSampleCount::COUNT_1)
        return GlowIsDrawnAlone("its target has several samples");
    if (texture->sourceSurface == target)
        return GlowIsDrawnAlone("it reads its target");
    // (The flush writes a slot's words anew when its texture's resolve is made.)
    if (g_textures[GLOW_SLOT] != nullptr && g_textures[GLOW_SLOT]->sourceSurface != nullptr)
        return GlowIsDrawnAlone("its slot holds a texture to be resolved");

    // What the next draw will have, as far as it matters here.
    bool blend = true;
    uint32_t mask = state.colorWriteEnable;
    bool zEnable = state.zEnable;
    const GuestSurface* depthStencil = g_depthStencil;
    const GuestShader* vertexShader = state.vertexShader;
    const GuestShader* pixelShader = state.pixelShader;
    const GuestVertexDeclaration* declaration = state.vertexDeclaration;
    const char* reason = "the next draw has not come in time";
    if (zEnable && depthStencil != nullptr)
        return GlowIsDrawnAlone("it has a depth buffer");

    bool found = false;
    bool mayWait = true;
    uint32_t visited = 0;
    uint32_t waitUs = std::min(g_deadCopyWaitBudgetUs, DEAD_COPY_WAIT_MAX_US);
    const uint32_t budget = waitUs;
    auto stop = [&](const char* why) { reason = why; return true; };
    const bool decided = WalkQueuedCommands([&](const RenderCommand& cmd)
        {
            if (++visited > DEAD_COPY_SCAN_MAX_COMMANDS)
                return stop("the next draw is too far away");

            switch (cmd.type)
            {
            case RenderCommandType::SetTexture:
                return cmd.setTexture.index == GLOW_SLOT && stop("its slot is used");

            // What a draw reads, which is taken as it is when it comes.
            case RenderCommandType::SetSamplerState:
            case RenderCommandType::SetBooleans:
            case RenderCommandType::SetVertexShaderConstants:
            case RenderCommandType::SetPixelShaderConstants:
            case RenderCommandType::AddPipeline:
            case RenderCommandType::SetStreamSource:
            case RenderCommandType::SetIndices:
                return false;

            case RenderCommandType::SetRenderState:
            {
                const uint32_t value = cmd.setRenderState.value;
                switch (cmd.setRenderState.type)
                {
                case D3DRS_ALPHABLENDENABLE:
                    blend = value != 0;
                    break;
                case D3DRS_COLORWRITEENABLE:
                    mask = value;
                    break;
                case D3DRS_ZENABLE:
                    zEnable = value != 0;
                    break;
                case D3DRS_ALPHATESTENABLE:
                    if (value != 0)
                        return stop("an alpha test");
                    break;
                case D3DRS_CULLMODE:
                    // As ProcSetRenderState has it. The same vertices face the same way.
                    if ((value == D3DCULL_CW ? RenderCullMode::FRONT : value == D3DCULL_CCW ? RenderCullMode::BACK :
                        RenderCullMode::NONE) != state.cullMode)
                    {
                        return stop("other culling");
                    }
                    break;
                case D3DRS_SCISSORTESTENABLE:
                    if ((value != 0) != g_scissorTestEnable)
                        return stop("another scissor test");
                    break;
                default:
                    break;
                }
                return false;
            }

            case RenderCommandType::SetViewport:
            {
                const auto& viewport = cmd.setViewport;
                if (viewport.x != g_viewport.x || viewport.y != g_viewport.y || viewport.width != g_viewport.width ||
                    viewport.height != g_viewport.height || viewport.minDepth != g_viewport.minDepth || viewport.maxDepth != g_viewport.maxDepth)
                {
                    return stop("another viewport");
                }
                return false;
            }

            case RenderCommandType::SetScissorRect:
            {
                const auto& scissor = cmd.setScissorRect;
                if (scissor.left != g_scissorRect.left || scissor.top != g_scissorRect.top || scissor.right != g_scissorRect.right ||
                    scissor.bottom != g_scissorRect.bottom)
                {
                    return stop("another scissor rectangle");
                }
                return false;
            }

            case RenderCommandType::SetRenderTarget:
                return cmd.setRenderTarget.renderTarget != target && stop("another target");
            case RenderCommandType::SetDepthStencilSurface:
                depthStencil = cmd.setDepthStencilSurface.depthStencil;
                return false;
            case RenderCommandType::SetVertexDeclaration:
                declaration = cmd.setVertexDeclaration.vertexDeclaration;
                return false;
            case RenderCommandType::SetVertexShader:
                vertexShader = cmd.setVertexShader.shader;
                return false;
            case RenderCommandType::SetPixelShader:
                pixelShader = cmd.setPixelShader.shader;
                return false;

            case RenderCommandType::DrawPrimitiveUP:
            {
                const auto& next = cmd.drawPrimitiveUP;
                if (GlowShaderFor(CachedShaderHash(pixelShader)) == nullptr || CachedShaderHash(vertexShader) != DOF_VERTEX_SHADER)
                    return stop("the next draw is not the depth of field's");
                if (blend || mask != uint32_t(RenderColorWriteEnable::ALPHA) || (zEnable && depthStencil != nullptr))
                    return stop("the next draw writes more than the alpha");
                // The same four corners with the same texture coordinates: the same pixels, and the glow read at the same places.
                if (declaration != state.vertexDeclaration || next.primitiveType != glow.primitiveType ||
                    next.primitiveCount != glow.primitiveCount || next.vertexStreamZeroStride != glow.vertexStreamZeroStride ||
                    next.vertexStreamZeroSize != glow.vertexStreamZeroSize || next.vertexStreamZeroData == nullptr ||
                    memcmp(next.vertexStreamZeroData, glow.vertexStreamZeroData, glow.vertexStreamZeroSize) != 0)
                {
                    return stop("the next draw has other vertices");
                }
                found = true;
                return true;
            }

            default:
                // Another draw, a clear, a resolve, an update or the end of something.
                return stop("something comes before the next draw");
            }
        }, mayWait, waitUs);
    g_deadCopyWaitBudgetUs -= std::min(g_deadCopyWaitBudgetUs, budget - waitUs);
    if (!decided || !found)
        return GlowIsDrawnAlone(reason);

    g_waitingGlow.waits = true;
    g_waitingGlow.texture = g_sharedConstants.texture2DIndices[0];
    g_waitingGlow.sampler = g_sharedConstants.samplerIndices[0];
    return true;
}

// Around the depth of field's draw that the glow waited for: its state with the glow in it, and its own again.
struct GlowInDraw
{
    PipelineState state;
    uint32_t texture;
    uint32_t sampler;
};

static void PutGlowInDraw(GlowInDraw& before)
{
    auto& state = g_pipelineState;
    before.state = state;
    before.texture = g_sharedConstants.texture2DIndices[GLOW_SLOT];
    before.sampler = g_sharedConstants.samplerIndices[GLOW_SLOT];

    state.pixelShader = GlowShaderFor(GameShaderHash(state.pixelShader));
    state.alphaBlendEnable = true;
    state.srcBlend = RenderBlend::ONE;
    state.destBlend = RenderBlend::ONE;
    state.blendOp = RenderBlendOperation::ADD;
    state.srcBlendAlpha = RenderBlend::ONE;
    state.destBlendAlpha = RenderBlend::ZERO;
    state.blendOpAlpha = RenderBlendOperation::ADD;
    state.colorWriteEnable = uint32_t(RenderColorWriteEnable::ALL);
    g_sharedConstants.texture2DIndices[GLOW_SLOT] = g_waitingGlow.texture;
    g_sharedConstants.samplerIndices[GLOW_SLOT] = g_waitingGlow.sampler;
    g_dirtyStates.pipelineState = true;
    g_dirtyStates.renderTargetAndDepthStencil = true;
    g_dirtyStates.sharedConstants = true;
}

static void TakeGlowOutOfDraw(const GlowInDraw& before)
{
    g_pipelineState = before.state;
    g_sharedConstants.texture2DIndices[GLOW_SLOT] = before.texture;
    g_sharedConstants.samplerIndices[GLOW_SLOT] = before.sampler;
    g_dirtyStates.pipelineState = true;
    g_dirtyStates.renderTargetAndDepthStencil = true;
    g_dirtyStates.sharedConstants = true;
    g_waitingGlow.waits = false;
}

static ShaderCacheEntry* FindShaderCacheEntry(XXH64_hash_t hash);
#include <gpu/post_held_draws.inl>
#endif

static void ProcDrawPrimitiveUP(const RenderCommand& cmd)
{
    const auto& args = cmd.drawPrimitiveUP;

    uint32_t indexCount = CheckInstancing();
    if (indexCount > 0)
        UnsetInstancingStream();

    SetPrimitiveType(args.primitiveType);
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.vertexStrides[0], uint8_t(args.vertexStreamZeroStride));

    auto allocation = g_uploadAllocators[g_frame].allocate<true>(reinterpret_cast<const uint32_t*>(args.vertexStreamZeroData), args.vertexStreamZeroSize, 0x4);

#if defined(__SWITCH__)
    g_vertexStreamBuffers[0] = nullptr;
#endif
    auto& vertexBufferView = g_vertexBufferViews[0];
    vertexBufferView.size = args.primitiveCount * args.vertexStreamZeroStride;
    vertexBufferView.buffer = allocation.buffer->at(allocation.offset);
    g_inputSlots[0].stride = args.vertexStreamZeroStride;
    g_dirtyStates.vertexStreamFirst = 0;

    indexCount = 0;

    if (args.primitiveType == D3DPT_QUADLIST)
        indexCount = g_quadIndexData.prepare(args.primitiveCount);
    else if (!g_capabilities.triangleFan && args.primitiveType == D3DPT_TRIANGLEFAN)
        indexCount = g_triangleFanIndexData.prepare(args.primitiveCount);

    if (args.csdFilterState != CsdFilterState::Unknown &&
        (g_pipelineState.pixelShader == g_csdShader || g_pipelineState.pixelShader == g_csdFilterShader.get()))
    {
        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.pixelShader,
            args.csdFilterState == CsdFilterState::On ? g_csdFilterShader.get() : g_csdShader);
    }

#if defined(__SWITCH__)
    const bool withGlow = g_waitingGlow.waits;
    if (!withGlow && GlowWaitsForNextDraw(cmd))
    {
        FrameLogDraw("up", args.primitiveCount, "glow, with the next draw");
        return;
    }
    if (!withGlow && g_skipNoOpDraws && IsNoOpDraw())
    {
        g_profilerNoOpDraws++;
        FrameLogDraw("up", args.primitiveCount, "no-op");
        return;
    }
    if (!withGlow && SceneSkipsDraw(args.primitiveCount))
        return;
    BoundsNoteOther(args.primitiveCount);

    if (!withGlow && g_skipRestoreDraws && IsIdentityRestore(reinterpret_cast<const uint8_t*>(args.vertexStreamZeroData), args.primitiveCount,
        args.vertexStreamZeroStride))
    {
        FrameLogDraw("up", args.primitiveCount, "restore");
        return;
    }

    g_currentDrawVertices.data = args.vertexStreamZeroData;
    g_currentDrawVertices.count = args.primitiveCount;
    g_currentDrawVertices.stride = args.vertexStreamZeroStride;
    g_currentDrawVertices.primitiveType = args.primitiveType;

    if (!withGlow && HoldsToneMap())
    {
        g_currentDrawVertices.data = nullptr;
        FrameLogDraw("up", args.primitiveCount, "tone map, held");
        return;
    }
    if (!withGlow && LastCopyIsLeftOut())
    {
        g_sceneCopyDue = false;
        g_currentDrawVertices.data = nullptr;
        FrameLogDraw("up", args.primitiveCount, "last copy");
        return;
    }

    // SwitchDepthRestoreAlias: a depth restore from another depth buffer is not drawn (TryDepthRestoreAlias).
    if (!withGlow && g_depthRestoreAlias && TryDepthRestoreAlias(reinterpret_cast<const uint8_t*>(args.vertexStreamZeroData), args.primitiveCount,
        args.vertexStreamZeroStride))
    {
        g_currentDrawVertices.data = nullptr;
        FrameLogDraw("up", args.primitiveCount, "depth restore aliased");
        return;
    }
    GlowInDraw beforeGlow;
    if (withGlow)
        PutGlowInDraw(beforeGlow);
    FrameLogDraw("up", args.primitiveCount, nullptr);
#endif
#if defined(__SWITCH__)
    const bool sceneCopy = TakesSceneCopy();
    if (sceneCopy)
        RecordToneMap(); // (What follows takes the target as it is.)
    if (sceneCopy && g_post.antiAliasing == EPostAntiAliasing::CMAA2 && !g_temporal.jittered) // (FSR 3.1 is the anti-aliasing too.)
        SmoothScene();
    if (g_temporal.live && (g_pipelineState.pixelShader == g_enhancedMotionBlurShader.get() ||
        GameShaderHash(g_pipelineState.pixelShader) == 0x6B9732B4CD7E7740))
    {
        g_temporal.velocity = g_textures[1];
    }
    if (g_sceneOnly.watch && g_moviePixelShader != nullptr && g_pipelineState.pixelShader == g_moviePixelShader)
        SceneOnlyMovieDraw();
    const GuestTexture* const sceneApart = g_sceneOnly.armed && SceneOnlyTakesCopy() ? g_textures[0] : nullptr;
#endif

    FlushRenderStateForRenderThread();

#if defined(__SWITCH__)
    LastCopyKeepDraw();
    g_currentDrawVertices.data = nullptr;
    PassProfilerCountDraw();
    LimitMotionBlurToBox();
#endif
#if defined(__SWITCH__)
    if (sceneCopy && !g_coverageFixup.pending && ((g_post.fsr3 && DrawFsr3()) || DrawSceneCopy()))
    {
        if (sceneApart != nullptr)
            SceneOnlySceneDrawn(sceneApart);
        return;
    }
#endif

    if (indexCount != 0)
        g_commandLists[g_frame]->drawIndexedInstanced(indexCount, 1, 0, 0, 0);
    else
        g_commandLists[g_frame]->drawInstanced(args.primitiveCount, 1, 0, 0);

#if defined(__SWITCH__)
    if (DrawsDownsamplingTwice())
    {
        PassProfilerCountDraw();
        if (indexCount != 0)
            g_commandLists[g_frame]->drawIndexedInstanced(indexCount, 1, 0, 0, 0);
        else
            g_commandLists[g_frame]->drawInstanced(args.primitiveCount, 1, 0, 0);
    }
    DrawProfilerAfterDraw(indexCount != 0 ? indexCount : args.primitiveCount, false);
    FinishCoverageFixup();
    if (withGlow)
        TakeGlowOutOfDraw(beforeGlow);
    if (sceneApart != nullptr)
        SceneOnlySceneDrawn(sceneApart);
    else if (g_sceneOnly.apart && scene_only::g_check.on && g_renderTarget == g_backBuffer) [[unlikely]]
        scene_only::CheckDraw(indexCount, args.primitiveCount);
#endif
}

static const char* ConvertDeclUsage(uint32_t usage)
{
    switch (usage)
    {
    case D3DDECLUSAGE_POSITION:
        return "POSITION";
    case D3DDECLUSAGE_BLENDWEIGHT:
        return "BLENDWEIGHT";
    case D3DDECLUSAGE_BLENDINDICES:
        return "BLENDINDICES";
    case D3DDECLUSAGE_NORMAL:
        return "NORMAL";
    case D3DDECLUSAGE_PSIZE:
        return "PSIZE";
    case D3DDECLUSAGE_TEXCOORD:
        return "TEXCOORD";
    case D3DDECLUSAGE_TANGENT:
        return "TANGENT";
    case D3DDECLUSAGE_BINORMAL:
        return "BINORMAL";
    case D3DDECLUSAGE_TESSFACTOR:
        return "TESSFACTOR";
    case D3DDECLUSAGE_POSITIONT:
        return "POSITIONT";
    case D3DDECLUSAGE_COLOR:
        return "COLOR";
    case D3DDECLUSAGE_FOG:
        return "FOG";
    case D3DDECLUSAGE_DEPTH:
        return "DEPTH";
    case D3DDECLUSAGE_SAMPLE:
        return "SAMPLE";
    default:
        assert(false && "Unknown usage");
        return "UNKNOWN";
    }
}

static RenderFormat ConvertDeclType(uint32_t type)
{
    switch (type)
    {
    case D3DDECLTYPE_FLOAT1:
        return RenderFormat::R32_FLOAT;
    case D3DDECLTYPE_FLOAT2:
        return RenderFormat::R32G32_FLOAT;
    case D3DDECLTYPE_FLOAT3:
        return RenderFormat::R32G32B32_FLOAT;
    case D3DDECLTYPE_FLOAT4:
        return RenderFormat::R32G32B32A32_FLOAT;
    case D3DDECLTYPE_D3DCOLOR:
        return RenderFormat::B8G8R8A8_UNORM;
    case D3DDECLTYPE_UBYTE4:
    case D3DDECLTYPE_UBYTE4_2:
        return RenderFormat::R8G8B8A8_UINT;
    case D3DDECLTYPE_SHORT2:
        return RenderFormat::R16G16_SINT;
    case D3DDECLTYPE_SHORT4:
        return RenderFormat::R16G16B16A16_SINT;
    case D3DDECLTYPE_UBYTE4N:
    case D3DDECLTYPE_UBYTE4N_2:
        return RenderFormat::R8G8B8A8_UNORM;
    case D3DDECLTYPE_SHORT2N:
        return RenderFormat::R16G16_SNORM;
    case D3DDECLTYPE_SHORT4N:
        return RenderFormat::R16G16B16A16_SNORM;
    case D3DDECLTYPE_USHORT2N:
        return RenderFormat::R16G16_UNORM;
    case D3DDECLTYPE_USHORT4N:
        return RenderFormat::R16G16B16A16_UNORM;
    case D3DDECLTYPE_UINT1:
        return RenderFormat::R32_UINT;
    case D3DDECLTYPE_DEC3N_2:
    case D3DDECLTYPE_DEC3N_3:
        return RenderFormat::R32_UINT;
    case D3DDECLTYPE_FLOAT16_2:
        return RenderFormat::R16G16_FLOAT;
    case D3DDECLTYPE_FLOAT16_4:
        return RenderFormat::R16G16B16A16_FLOAT;
    default:
        assert(false && "Unknown type");
        return RenderFormat::UNKNOWN;
    }
}

static GuestVertexDeclaration* CreateVertexDeclarationWithoutAddRef(GuestVertexElement* vertexElements) 
{
    size_t vertexElementCount = 0;
    auto vertexElement = vertexElements;

    while (vertexElement->stream != 0xFF && vertexElement->type != D3DDECLTYPE_UNUSED)
    {
        vertexElement->padding = 0;
        ++vertexElement;
        ++vertexElementCount;
    }

    vertexElement->padding = 0; // Clear the padding in D3DDECL_END() 

    std::lock_guard lock(g_vertexDeclarationMutex);

    XXH64_hash_t hash = XXH3_64bits(vertexElements, vertexElementCount * sizeof(GuestVertexElement));
    auto& vertexDeclaration = g_vertexDeclarations[hash];

    if (vertexDeclaration == nullptr)
    {
        vertexDeclaration = g_userHeap.AllocPhysical<GuestVertexDeclaration>(ResourceType::VertexDeclaration);
        vertexDeclaration->hash = hash;

        static std::vector<RenderInputElement> inputElements;
        inputElements.clear();

        struct Location
        {
            uint32_t usage;
            uint32_t usageIndex;
            uint32_t location;
        };

        constexpr Location locations[] =
        {
            { D3DDECLUSAGE_POSITION, 0, 0 },
            { D3DDECLUSAGE_NORMAL, 0, 1 },
            { D3DDECLUSAGE_TANGENT, 0, 2 },
            { D3DDECLUSAGE_BINORMAL, 0, 3 },
            { D3DDECLUSAGE_TEXCOORD, 0, 4 },
            { D3DDECLUSAGE_TEXCOORD, 1, 5 },
            { D3DDECLUSAGE_TEXCOORD, 2, 6 },
            { D3DDECLUSAGE_TEXCOORD, 3, 7 },
            { D3DDECLUSAGE_COLOR, 0, 8 },
            { D3DDECLUSAGE_BLENDINDICES, 0, 9 },
            { D3DDECLUSAGE_BLENDWEIGHT, 0, 10 },
            { D3DDECLUSAGE_COLOR, 1, 11 },
            { D3DDECLUSAGE_TEXCOORD, 4, 12 },
            { D3DDECLUSAGE_TEXCOORD, 5, 13 },
            { D3DDECLUSAGE_TEXCOORD, 6, 14 },
            { D3DDECLUSAGE_TEXCOORD, 7, 15 },
            { D3DDECLUSAGE_POSITION, 1, 15 }
        };

        vertexElement = vertexElements;
        while (vertexElement->stream != 0xFF && vertexElement->type != D3DDECLTYPE_UNUSED)
        {
            if (vertexElement->usage == D3DDECLUSAGE_POSITION && vertexElement->usageIndex == 2)
            {
                ++vertexElement;
                continue;
            }

            auto& inputElement = inputElements.emplace_back();
            
            inputElement.semanticName = ConvertDeclUsage(vertexElement->usage);
            inputElement.semanticIndex = vertexElement->usageIndex;
            inputElement.location = ~0;

            for (auto& location : locations)
            {
                if (location.usage == vertexElement->usage && location.usageIndex == vertexElement->usageIndex)
                {
                    inputElement.location = location.location;
                    break;
                }
            }

            assert(inputElement.location != ~0);

            inputElement.format = ConvertDeclType(vertexElement->type);
            inputElement.slotIndex = vertexElement->stream;
            inputElement.alignedByteOffset = vertexElement->offset;

            switch (vertexElement->usage)
            {
            case D3DDECLUSAGE_POSITION:
                if (vertexElement->usageIndex == 1)
                    vertexDeclaration->indexVertexStream = vertexElement->stream;
                break;

            case D3DDECLUSAGE_NORMAL:
            case D3DDECLUSAGE_TANGENT:
            case D3DDECLUSAGE_BINORMAL:
                if (vertexElement->type == D3DDECLTYPE_FLOAT3)
                    inputElement.format = RenderFormat::R32G32B32_UINT;
                else
                    vertexDeclaration->hasR11G11B10Normal = true;
                break;

            case D3DDECLUSAGE_TEXCOORD:
                switch (vertexElement->type)
                {
                case D3DDECLTYPE_SHORT2:
                case D3DDECLTYPE_SHORT4:
                case D3DDECLTYPE_SHORT2N:
                case D3DDECLTYPE_SHORT4N:
                case D3DDECLTYPE_USHORT2N:
                case D3DDECLTYPE_USHORT4N:
                case D3DDECLTYPE_FLOAT16_2:
                case D3DDECLTYPE_FLOAT16_4:
                    vertexDeclaration->swappedTexcoords |= 1 << vertexElement->usageIndex;
                    break;
                }

                break;
            }

            vertexDeclaration->vertexStreams[vertexElement->stream] = true;

            ++vertexElement;
        }

        auto addInputElement = [&](uint32_t usage, uint32_t usageIndex)
            {
                uint32_t location = ~0;

                for (auto& alsoLocation : locations)
                {
                    if (alsoLocation.usage == usage && alsoLocation.usageIndex == usageIndex)
                    {
                        location = alsoLocation.location;
                        break;
                    }
                }

                assert(location != ~0);

                for (auto& inputElement : inputElements)
                {
                    if (inputElement.location == location)
                        return;
                }

                auto format = RenderFormat::R32_FLOAT;
                switch (usage)
                {
                case D3DDECLUSAGE_NORMAL:
                case D3DDECLUSAGE_TANGENT:
                case D3DDECLUSAGE_BINORMAL:
                case D3DDECLUSAGE_BLENDINDICES:
                    format = RenderFormat::R32_UINT;
                    break;
                }

                inputElements.emplace_back(ConvertDeclUsage(usage), usageIndex, location, format, 15, 0);
            };

        addInputElement(D3DDECLUSAGE_POSITION, 0);
        addInputElement(D3DDECLUSAGE_NORMAL, 0);
        addInputElement(D3DDECLUSAGE_TANGENT, 0);
        addInputElement(D3DDECLUSAGE_BINORMAL, 0);
        addInputElement(D3DDECLUSAGE_TEXCOORD, 0);
        addInputElement(D3DDECLUSAGE_TEXCOORD, 1);
        addInputElement(D3DDECLUSAGE_TEXCOORD, 2);
        addInputElement(D3DDECLUSAGE_TEXCOORD, 3);
        addInputElement(D3DDECLUSAGE_COLOR, 0);
        addInputElement(D3DDECLUSAGE_BLENDWEIGHT, 0);
        addInputElement(D3DDECLUSAGE_BLENDINDICES, 0);

        vertexDeclaration->inputElements = std::make_unique<RenderInputElement[]>(inputElements.size());
        std::copy(inputElements.begin(), inputElements.end(), vertexDeclaration->inputElements.get());

        vertexDeclaration->vertexElements = std::make_unique<GuestVertexElement[]>(vertexElementCount + 1);
        std::copy(vertexElements, vertexElements + vertexElementCount + 1, vertexDeclaration->vertexElements.get());

        vertexDeclaration->inputElementCount = uint32_t(inputElements.size());
        vertexDeclaration->vertexElementCount = vertexElementCount + 1;
    }

    vertexDeclaration->AddRef();
    return vertexDeclaration;
}

static GuestVertexDeclaration* CreateVertexDeclaration(GuestVertexElement* vertexElements)
{
    auto vertexDeclaration = CreateVertexDeclarationWithoutAddRef(vertexElements);
    vertexDeclaration->AddRef();
    return vertexDeclaration;
}

static void SetVertexDeclaration(GuestDevice* device, GuestVertexDeclaration* vertexDeclaration) 
{
#if defined(__SWITCH__)
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::declaration, uint64_t(uintptr_t(vertexDeclaration)));
#endif
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetVertexDeclaration;
        cmd.setVertexDeclaration.vertexDeclaration = vertexDeclaration;
    });

    device->vertexDeclaration = g_memory.MapVirtual(vertexDeclaration);
}

static void ProcSetVertexDeclaration(const RenderCommand& cmd)
{
    auto& args = cmd.setVertexDeclaration;

    if (args.vertexDeclaration != nullptr)
    {
        SetDirtyValue(g_dirtyStates.sharedConstants, g_sharedConstants.swappedTexcoords, args.vertexDeclaration->swappedTexcoords);

        uint32_t specConstants = g_pipelineState.specConstants;
        if (args.vertexDeclaration->hasR11G11B10Normal)
            specConstants |= SPEC_CONSTANT_R11G11B10_NORMAL;
        else
            specConstants &= ~SPEC_CONSTANT_R11G11B10_NORMAL;

        SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.specConstants, specConstants);
    }
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.vertexDeclaration, args.vertexDeclaration);
}

static ShaderCacheEntry* FindShaderCacheEntry(XXH64_hash_t hash)
{
    auto end = g_shaderCacheEntries + g_shaderCacheEntryCount;
    auto findResult = std::lower_bound(g_shaderCacheEntries, end, hash, [](ShaderCacheEntry& lhs, XXH64_hash_t rhs)
        {
            return lhs.hash < rhs;
        });

    return findResult != end && findResult->hash == hash ? findResult : nullptr;
}

static GuestShader* CreateShader(const be<uint32_t>* function, ResourceType resourceType)
{
    XXH64_hash_t hash = XXH3_64bits(function, function[1] + function[2]);

    auto findResult = FindShaderCacheEntry(hash);
    GuestShader* shader = nullptr;

    if (findResult != nullptr)
    {
        if (findResult->guestShader == nullptr)
        {
            shader = g_userHeap.AllocPhysical<GuestShader>(resourceType);

            if (hash == 0x85ED723035ECF535)
            {
                shader->shader = CREATE_SHADER(blend_color_alpha_ps);
            }
            else if (hash == 0xB1086A4947A797DE)
            {
                shader->shader = CREATE_SHADER(csd_no_tex_vs);
#if defined(__SWITCH__)
                g_sceneOnly.csdVertexShaders[0] = shader;
#endif
            }
            else if (hash == 0xB4CAFC034A37C8A8)
            {
                shader->shader = CREATE_SHADER(csd_vs);
#if defined(__SWITCH__)
                g_sceneOnly.csdVertexShaders[1] = shader;
#endif
            }
            else
            {
                shader->shaderCacheEntry = findResult;
            }

            findResult->guestShader = shader;
        }
        else
        {
            shader = findResult->guestShader;
        }
    }

    if (shader == nullptr)
        shader = g_userHeap.AllocPhysical<GuestShader>(resourceType);
    else
        shader->AddRef();

    if (hash == 0x31173204A896098A)
        g_csdShader = shader;

    return shader;
}

static GuestShader* CreateVertexShader(const be<uint32_t>* function) 
{
    return CreateShader(function, ResourceType::VertexShader);
}

static void SetVertexShader(GuestDevice* device, GuestShader* shader)
{
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetVertexShader;
        cmd.setVertexShader.shader = shader;
    });
#if defined(__SWITCH__)
    if (IsPresentThread())
        g_unseenShader = shader;
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::shaders, 0, static_cast<const GuestShader*>(shader));
#endif
}

static void ProcSetVertexShader(const RenderCommand& cmd)
{
    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.vertexShader, cmd.setVertexShader.shader);
}

static void SetStreamSource(GuestDevice* device, uint32_t index, GuestBuffer* buffer, uint32_t offset, uint32_t stride) 
{
#if defined(__SWITCH__)
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::streams, index, uint64_t(uint64_t(uintptr_t(buffer)) * 0x100000001B3ull ^ uint64_t(offset) << 32 ^ stride));
#endif
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetStreamSource;
        cmd.setStreamSource.index = index;
        cmd.setStreamSource.buffer = buffer;
        cmd.setStreamSource.offset = offset;
        cmd.setStreamSource.stride = stride;
    });
}

static void ProcSetStreamSource(const RenderCommand& cmd)
{
    const auto& args = cmd.setStreamSource;

    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.vertexStrides[args.index], uint8_t(args.buffer != nullptr ? args.stride : 0));

    bool dirty = false;

#if defined(__SWITCH__)
    g_vertexStreamBuffers[args.index] = args.buffer;
    g_vertexStreamOffsets[args.index] = args.offset;
    SetDirtyValue(dirty, g_vertexBufferViews[args.index].buffer, args.buffer != nullptr ? GetBufferReference(args.buffer, args.offset) : RenderBufferReference{});
#else
    SetDirtyValue(dirty, g_vertexBufferViews[args.index].buffer, args.buffer != nullptr ? args.buffer->buffer->at(args.offset) : RenderBufferReference{});
#endif
    SetDirtyValue(dirty, g_vertexBufferViews[args.index].size, args.buffer != nullptr ? (args.buffer->dataSize - args.offset) : 0u);
    SetDirtyValue(dirty, g_inputSlots[args.index].stride, args.buffer != nullptr ? args.stride : 0u);

    if (dirty)
    {
        g_dirtyStates.vertexStreamFirst = std::min<uint8_t>(g_dirtyStates.vertexStreamFirst, args.index);
        g_dirtyStates.vertexStreamLast = std::max<uint8_t>(g_dirtyStates.vertexStreamLast, args.index);
    }
}

static void SetIndices(GuestDevice* device, GuestBuffer* buffer) 
{
#if defined(__SWITCH__)
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::indices, uint64_t(uintptr_t(buffer)));
#endif
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetIndices;
        cmd.setIndices.buffer = buffer;
    });
}

static void ProcSetIndices(const RenderCommand& cmd)
{
    const auto& args = cmd.setIndices;

#if defined(__SWITCH__)
    g_indexStreamBuffer = args.buffer;
    SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.buffer, args.buffer != nullptr ? GetBufferReference(args.buffer, 0) : RenderBufferReference{});
#else
    SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.buffer, args.buffer != nullptr ? args.buffer->buffer->at(0) : RenderBufferReference{});
#endif
    SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.format, args.buffer != nullptr ? args.buffer->format : RenderFormat::R16_UINT);
    SetDirtyValue(g_dirtyStates.indices, g_indexBufferView.size, args.buffer != nullptr ? args.buffer->dataSize : 0u);
}

static GuestShader* CreatePixelShader(const be<uint32_t>* function)
{
    return CreateShader(function, ResourceType::PixelShader);
}

static void SetPixelShader(GuestDevice* device, GuestShader* shader)
{
#if defined(__SWITCH__)
    if (IsPresentThread())
        g_unseenPixelShader = shader;
    if (unseen_walk::g_watch) [[unlikely]]
        UnseenWatch(&UnseenState::Device::shaders, 1, static_cast<const GuestShader*>(shader));
#endif
    SendRenderCommand([&](RenderCommand& cmd)
    {
        cmd.type = RenderCommandType::SetPixelShader;
        cmd.setPixelShader.shader = shader;
    });
}

static void ProcSetPixelShader(const RenderCommand& cmd)
{
    GuestShader* shader = cmd.setPixelShader.shader;
    if (shader != nullptr && 
        shader->shaderCacheEntry != nullptr)
    {
        if (shader->shaderCacheEntry->hash == 0x4294510C775F4EE8)
        {
            size_t shaderIndex = GAUSSIAN_BLUR_3X3;

            switch (Config::DepthOfFieldQuality)
            {
            case EDepthOfFieldQuality::Low:
                shaderIndex = GAUSSIAN_BLUR_3X3;
                break;

            case EDepthOfFieldQuality::Medium:
                shaderIndex = GAUSSIAN_BLUR_5X5;
                break;

            case EDepthOfFieldQuality::High:
                shaderIndex = GAUSSIAN_BLUR_7X7;
                break;

            case EDepthOfFieldQuality::Ultra:
                shaderIndex = GAUSSIAN_BLUR_9X9;
                break;

            default:
            {
                if (g_aspectRatio >= WIDE_ASPECT_RATIO)
                {
                    size_t height = Video::SceneHeight();

                    if (height > 1440)
                        shaderIndex = GAUSSIAN_BLUR_9X9;
                    else if (height > 1080)
                        shaderIndex = GAUSSIAN_BLUR_7X7;
                    else if (height > 720)
                        shaderIndex = GAUSSIAN_BLUR_5X5;
                    else
                        shaderIndex = GAUSSIAN_BLUR_3X3;
                }
                else
                {
                    // Narrow aspect ratios should check for width to account for VERT+.
                    size_t width = Video::SceneWidth();

                    if (width > 2560)
                        shaderIndex = GAUSSIAN_BLUR_9X9;
                    else if (width > 1920)
                        shaderIndex = GAUSSIAN_BLUR_7X7;
                    else if (width > 1280)
                        shaderIndex = GAUSSIAN_BLUR_5X5;
                    else
                        shaderIndex = GAUSSIAN_BLUR_3X3;
                }

                break;
            }
            }

            shader = g_gaussianBlurShaders[shaderIndex].get();
        }
        else if (shader->shaderCacheEntry->hash == 0x6B9732B4CD7E7740 && Config::MotionBlur == EMotionBlur::Enhanced)
        {
            shader = g_enhancedMotionBlurShader.get();
        }
#if defined(__SWITCH__)
        else if (GuestShader* const own = PostShaderFor(shader->shaderCacheEntry->hash); own != nullptr)
        {
            shader = own;
        }
#endif
    }

    SetDirtyValue(g_dirtyStates.pipelineState, g_pipelineState.pixelShader, shader);
}

static void ProcessRenderCommand(const RenderCommand& cmd);

static std::thread g_renderThread([]
    {
#ifdef _WIN32
        SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_ABOVE_NORMAL);
        GuestThread::SetThreadName(GetCurrentThreadId(), "Render Thread");
#elif defined(__SWITCH__)
        // libnx starts every pthread at 0x3B, the only time-sliced band, where this thread
        // shares 10 ms slices with the guest's worker threads. Put it just below the main
        // (present) thread at 0x2C, like the render thread of nfsmw-nx (docs/platform-notes.md).
        // It blocks on its queue when idle, so it cannot hog a core.
        svcSetThreadPriority(threadGetCurHandle(), 0x2D);
        os::switch_cpu_profiler::RegisterCurrentThread("render");
#endif

#if defined(__SWITCH__)
        bool coreApplied = false;

        // Commands are processed from the look-ahead window (RenderLookahead), which a draw may fill further
        // (SwitchSkipDeadCopies) before the render loop gets to them; in the same order either way.
        auto& lookahead = g_lookahead;
        while (true)
        {
            if (lookahead.head == lookahead.tail)
            {
                lookahead.head = 0;
                // SwitchIdleRenderThreadBatches: the D3D thread holds its batches longer while this thread waits.
                g_renderThreadWaiting.store(true, std::memory_order_relaxed);
                lookahead.tail = g_renderQueue.wait_dequeue_bulk(lookahead.window, 64);
                g_renderThreadWaiting.store(false, std::memory_order_relaxed);
                os::switch_cpu_profiler::CountCore();
                g_renderCommandsTaken.store(g_renderCommandsTaken.load(std::memory_order_relaxed) + lookahead.tail, std::memory_order_relaxed);

                // The configuration is loaded after this thread starts (static initialisation).
                if (!coreApplied && g_hostThreadCoresReady.load(std::memory_order_acquire))
                {
                    coreApplied = true;
                    SetHostThreadCore(1);
                    g_phaseThreads[1].store(threadGetCurHandle(), std::memory_order_relaxed);

                    // Round 9, SwitchRenderThreadPriority: 0x2D (below the game's threads at 0x2C) unless set;
                    // 0x2B puts it above them, so a guest worker on its core no longer delays it.
                    const int32_t priority = Config::SwitchRenderThreadPriority;
                    if (priority != 0x2D && priority >= 0x1C && priority <= 0x3B)
                        svcSetThreadPriority(threadGetCurHandle(), uint32_t(priority));
                }
            }

            // A copy: a look-ahead may move the window.
            const RenderCommand command = lookahead.window[lookahead.head++];
            if (command.type == RenderCommandType::ExecuteCommandBatch)
            {
                const auto& args = command.executeCommandBatch;
                g_renderCommandsTaken.store(g_renderCommandsTaken.load(std::memory_order_relaxed) + args.count, std::memory_order_relaxed);
                lookahead.batch = args.commands;
                lookahead.batchCount = args.count;
                for (uint32_t k = 0; k < args.count; k++)
                {
                    lookahead.batchNext = k + 1;
                    ProcessRenderCommand(args.commands[k]);
                }
                lookahead.batch = nullptr;
                lookahead.batchNext = 0;
                lookahead.batchCount = 0;
                if (args.batch != nullptr)
                    g_renderCommandBatchPool.GiveBack(args.batch);
                else
                    g_renderCommandRing.done.store(args.end, std::memory_order_release);
                continue;
            }

            ProcessRenderCommand(command);
        }
#else
        RenderCommand commands[64];

        while (true)
        {
            size_t count = g_renderQueue.wait_dequeue_bulk(commands, std::size(commands));

            for (size_t i = 0; i < count; i++)
                ProcessRenderCommand(commands[i]);
        }
#endif
    });

static void ProcessRenderCommand(const RenderCommand& cmd)
{
            {
#if defined(__SWITCH__)
                if (g_deferredClear.pending && !KeepsDeferredClear(cmd))
                    IssueDeferredClear();
                if (g_deferredDepthClear.pending && !KeepsDeferredDepthClear(cmd))
                    IssueDeferredDepthClear();
#endif
                switch (cmd.type)
                {
                case RenderCommandType::SetRenderState:                    ProcSetRenderState(cmd); break;
                case RenderCommandType::DestructResource:                  ProcDestructResource(cmd); break;
                case RenderCommandType::UnlockTextureRect:                 ProcUnlockTextureRect(cmd); break;
                case RenderCommandType::UnlockBuffer16:                    ProcUnlockBuffer16(cmd); break;
                case RenderCommandType::UnlockBuffer32:                    ProcUnlockBuffer32(cmd); break;
                case RenderCommandType::DrawImGui:                         ProcDrawImGui(cmd); break;
                case RenderCommandType::ExecuteCommandList:                ProcExecuteCommandList(cmd); break;
                case RenderCommandType::BeginCommandList:                  ProcBeginCommandList(cmd); break;
                case RenderCommandType::StretchRect:                       ProcStretchRect(cmd); break;
                case RenderCommandType::SetRenderTarget:                   ProcSetRenderTarget(cmd); break;
                case RenderCommandType::SetDepthStencilSurface:            ProcSetDepthStencilSurface(cmd); break;
                case RenderCommandType::ExecutePendingStretchRectCommands: ProcExecutePendingStretchRectCommands(cmd); break;
                case RenderCommandType::Clear:                             ProcClear(cmd); break;
                case RenderCommandType::SetViewport:                       ProcSetViewport(cmd); break;
                case RenderCommandType::SetTexture:                        ProcSetTexture(cmd); break;
                case RenderCommandType::SetScissorRect:                    ProcSetScissorRect(cmd); break;
                case RenderCommandType::SetSamplerState:                   ProcSetSamplerState(cmd); break;
                case RenderCommandType::SetBooleans:                       ProcSetBooleans(cmd); break;
                case RenderCommandType::SetVertexShaderConstants:          ProcSetVertexShaderConstants(cmd); break;
                case RenderCommandType::SetPixelShaderConstants:           ProcSetPixelShaderConstants(cmd); break;
                case RenderCommandType::AddPipeline:                       ProcAddPipeline(cmd); break;
                case RenderCommandType::DrawPrimitive:                     ProcDrawPrimitive(cmd); break;
                case RenderCommandType::DrawIndexedPrimitive:              ProcDrawIndexedPrimitive(cmd); break;
                case RenderCommandType::DrawPrimitiveUP:                   ProcDrawPrimitiveUP(cmd); break;
                case RenderCommandType::SetVertexDeclaration:              ProcSetVertexDeclaration(cmd); break;
                case RenderCommandType::SetVertexShader:                   ProcSetVertexShader(cmd); break;
                case RenderCommandType::SetStreamSource:                   ProcSetStreamSource(cmd); break;
                case RenderCommandType::SetIndices:                        ProcSetIndices(cmd); break;
                case RenderCommandType::SetPixelShader:                    ProcSetPixelShader(cmd); break;
                default:                                                   assert(false && "Unrecognized render command type."); break;
                }
            }
}

static void D3DXFillTexture(GuestTexture* texture, uint32_t function, void* data)
{
    if (texture->width == 1 && texture->height == 1 && texture->format == RenderFormat::R8_UNORM && function == 0x82BA2150)
    {
        auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(PLACEMENT_ALIGNMENT));

        uint8_t* mappedData = reinterpret_cast<uint8_t*>(uploadBuffer->map());
        *mappedData = 0xFF;
        uploadBuffer->unmap();

        ExecuteCopyCommandList([&]
            {
                g_copyCommandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture->texture, RenderTextureLayout::COPY_DEST));

                g_copyCommandList->copyTextureRegion(
                    RenderTextureCopyLocation::Subresource(texture->texture, 0),
                    RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), texture->format, 1, 1, 1, PLACEMENT_ALIGNMENT, 0));
            });

        texture->layout = RenderTextureLayout::COPY_DEST;
    }
}

static void D3DXFillVolumeTexture(GuestTexture* texture, uint32_t function, void* data)
{
    uint32_t rowPitch0 = (texture->width * 4 + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
    uint32_t slicePitch0 = (rowPitch0 * texture->height * texture->depth + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);

    uint32_t rowPitch1 = ((texture->width / 2) * 4 + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
    uint32_t slicePitch1 = (rowPitch1 * (texture->height / 2) * (texture->depth / 2) + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);

    auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(slicePitch0 + slicePitch1));
    uint8_t* mappedData = reinterpret_cast<uint8_t*>(uploadBuffer->map());

    thread_local std::vector<float> mipData;
    mipData.resize((texture->width / 2) * (texture->height / 2) * (texture->depth / 2) * 4);
    memset(mipData.data(), 0, mipData.size() * sizeof(float));

    for (size_t z = 0; z < texture->depth; z++)
    {
        for (size_t y = 0; y < texture->height; y++)
        {
            for (size_t x = 0; x < texture->width; x++)
            {
                auto dest = mappedData + z * rowPitch0 * texture->height + y * rowPitch0 + x * sizeof(uint32_t);
                size_t index = z * texture->width * texture->height + y * texture->width + x;
                size_t mipIndex = ((z / 2) * (texture->width / 2) * (texture->height / 2) + (y / 2) * (texture->width / 2) + x / 2) * 4;

                if (function == 0x82BC7820)
                {
                    auto src = reinterpret_cast<be<float>*>(data) + index * 4;

                    float r = static_cast<uint8_t>(src[0] * 255.0f);
                    float g = static_cast<uint8_t>(src[1] * 255.0f);
                    float b = static_cast<uint8_t>(src[2] * 255.0f);
                    float a = static_cast<uint8_t>(src[3] * 255.0f);

                    dest[0] = r;
                    dest[1] = g;
                    dest[2] = b;
                    dest[3] = a;

                    mipData[mipIndex + 0] += r;
                    mipData[mipIndex + 1] += g;
                    mipData[mipIndex + 2] += b;
                    mipData[mipIndex + 3] += a;
                }
                else if (function == 0x82BC78A8)
                {
                    auto src = reinterpret_cast<uint8_t*>(data) + index * 4;

                    dest[0] = src[3];
                    dest[1] = src[2];
                    dest[2] = src[1];
                    dest[3] = src[0];

                    mipData[mipIndex + 0] += src[3];
                    mipData[mipIndex + 1] += src[2];
                    mipData[mipIndex + 2] += src[1];
                    mipData[mipIndex + 3] += src[0];
                }
            }
        }
    }

    for (size_t z = 0; z < texture->depth / 2; z++)
    {
        for (size_t y = 0; y < texture->height / 2; y++)
        {
            for (size_t x = 0; x < texture->width / 2; x++)
            {
                auto dest = mappedData + slicePitch0 + z * rowPitch1 * (texture->height / 2) + y * rowPitch1 + x * sizeof(uint32_t);
                size_t index = (z * (texture->width / 2) * (texture->height / 2) + y * (texture->width / 2) + x) * 4;

                dest[0] = static_cast<uint8_t>(mipData[index + 0] / 8.0f);
                dest[1] = static_cast<uint8_t>(mipData[index + 1] / 8.0f);
                dest[2] = static_cast<uint8_t>(mipData[index + 2] / 8.0f);
                dest[3] = static_cast<uint8_t>(mipData[index + 3] / 8.0f);
            }
        }
    }

    uploadBuffer->unmap();

    ExecuteCopyCommandList([&]
        {
            g_copyCommandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture->texture, RenderTextureLayout::COPY_DEST));

            g_copyCommandList->copyTextureRegion(
                RenderTextureCopyLocation::Subresource(texture->texture, 0),
                RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), texture->format, texture->width, texture->height, texture->depth, rowPitch0 / RenderFormatSize(texture->format), 0));

            g_copyCommandList->copyTextureRegion(
                RenderTextureCopyLocation::Subresource(texture->texture, 1),
                RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), texture->format, texture->width / 2, texture->height / 2, texture->depth / 2, rowPitch1 / RenderFormatSize(texture->format), slicePitch0));
        });

    texture->layout = RenderTextureLayout::COPY_DEST;
}

struct GuestPictureData
{
    be<uint32_t> vtable;
    uint8_t flags;
    be<uint32_t> name;
    be<uint32_t> texture;
    be<uint32_t> type;
};

static RenderTextureDimension ConvertTextureDimension(ddspp::TextureType type)
{
    switch (type) 
    {
    case ddspp::Texture1D:
        return RenderTextureDimension::TEXTURE_1D;
    case ddspp::Texture2D:
    case ddspp::Cubemap:
        return RenderTextureDimension::TEXTURE_2D;
    case ddspp::Texture3D:
        return RenderTextureDimension::TEXTURE_3D;
    default:
        assert(false && "Unknown texture type from DDS.");
        return RenderTextureDimension::UNKNOWN;
    }
}

static RenderTextureViewDimension ConvertTextureViewDimension(ddspp::TextureType type)
{
    switch (type)
    {
    case ddspp::Texture1D:
        return RenderTextureViewDimension::TEXTURE_1D;
    case ddspp::Texture2D:
        return RenderTextureViewDimension::TEXTURE_2D;
    case ddspp::Texture3D:
        return RenderTextureViewDimension::TEXTURE_3D;
    case ddspp::Cubemap:
        return RenderTextureViewDimension::TEXTURE_CUBE;
    default:
        assert(false && "Unknown texture type from DDS.");
        return RenderTextureViewDimension::UNKNOWN;
    }
}

static RenderFormat ConvertDXGIFormat(ddspp::DXGIFormat format) 
{
    switch (format)
    {
    case ddspp::R32G32B32A32_TYPELESS:
        return RenderFormat::R32G32B32A32_TYPELESS;
    case ddspp::R32G32B32A32_FLOAT:
        return RenderFormat::R32G32B32A32_FLOAT;
    case ddspp::R32G32B32A32_UINT:
        return RenderFormat::R32G32B32A32_UINT;
    case ddspp::R32G32B32A32_SINT:
        return RenderFormat::R32G32B32A32_SINT;
    case ddspp::R32G32B32_TYPELESS:
        return RenderFormat::R32G32B32_TYPELESS;
    case ddspp::R32G32B32_FLOAT:
        return RenderFormat::R32G32B32_FLOAT;
    case ddspp::R32G32B32_UINT:
        return RenderFormat::R32G32B32_UINT;
    case ddspp::R32G32B32_SINT:
        return RenderFormat::R32G32B32_SINT;
    case ddspp::R16G16B16A16_TYPELESS:
        return RenderFormat::R16G16B16A16_TYPELESS;
    case ddspp::R16G16B16A16_FLOAT:
        return RenderFormat::R16G16B16A16_FLOAT;
    case ddspp::R16G16B16A16_UNORM:
        return RenderFormat::R16G16B16A16_UNORM;
    case ddspp::R16G16B16A16_UINT:
        return RenderFormat::R16G16B16A16_UINT;
    case ddspp::R16G16B16A16_SNORM:
        return RenderFormat::R16G16B16A16_SNORM;
    case ddspp::R16G16B16A16_SINT:
        return RenderFormat::R16G16B16A16_SINT;
    case ddspp::R32G32_TYPELESS:
        return RenderFormat::R32G32_TYPELESS;
    case ddspp::R32G32_FLOAT:
        return RenderFormat::R32G32_FLOAT;
    case ddspp::R32G32_UINT:
        return RenderFormat::R32G32_UINT;
    case ddspp::R32G32_SINT:
        return RenderFormat::R32G32_SINT;
    case ddspp::R8G8B8A8_TYPELESS:
        return RenderFormat::R8G8B8A8_TYPELESS;
    case ddspp::R8G8B8A8_UNORM:
        return RenderFormat::R8G8B8A8_UNORM;
    case ddspp::R8G8B8A8_UINT:
        return RenderFormat::R8G8B8A8_UINT;
    case ddspp::R8G8B8A8_SNORM:
        return RenderFormat::R8G8B8A8_SNORM;
    case ddspp::R8G8B8A8_SINT:
        return RenderFormat::R8G8B8A8_SINT;
    case ddspp::B8G8R8A8_UNORM:
        return RenderFormat::B8G8R8A8_UNORM;
    case ddspp::B8G8R8X8_UNORM:
        return RenderFormat::B8G8R8A8_UNORM;   
    case ddspp::R16G16_TYPELESS:
        return RenderFormat::R16G16_TYPELESS;
    case ddspp::R16G16_FLOAT:
        return RenderFormat::R16G16_FLOAT;
    case ddspp::R16G16_UNORM:
        return RenderFormat::R16G16_UNORM;
    case ddspp::R16G16_UINT:
        return RenderFormat::R16G16_UINT;
    case ddspp::R16G16_SNORM:
        return RenderFormat::R16G16_SNORM;
    case ddspp::R16G16_SINT:
        return RenderFormat::R16G16_SINT;
    case ddspp::R32_TYPELESS:
        return RenderFormat::R32_TYPELESS;
    case ddspp::D32_FLOAT:
        return RenderFormat::D32_FLOAT;
    case ddspp::R32_FLOAT:
        return RenderFormat::R32_FLOAT;
    case ddspp::R32_UINT:
        return RenderFormat::R32_UINT;
    case ddspp::R32_SINT:
        return RenderFormat::R32_SINT;
    case ddspp::R8G8_TYPELESS:
        return RenderFormat::R8G8_TYPELESS;
    case ddspp::R8G8_UNORM:
        return RenderFormat::R8G8_UNORM;
    case ddspp::R8G8_UINT:
        return RenderFormat::R8G8_UINT;
    case ddspp::R8G8_SNORM:
        return RenderFormat::R8G8_SNORM;
    case ddspp::R8G8_SINT:
        return RenderFormat::R8G8_SINT;
    case ddspp::R16_TYPELESS:
        return RenderFormat::R16_TYPELESS;
    case ddspp::R16_FLOAT:
        return RenderFormat::R16_FLOAT;
    case ddspp::D16_UNORM:
        return RenderFormat::D16_UNORM;
    case ddspp::R16_UNORM:
        return RenderFormat::R16_UNORM;
    case ddspp::R16_UINT:
        return RenderFormat::R16_UINT;
    case ddspp::R16_SNORM:
        return RenderFormat::R16_SNORM;
    case ddspp::R16_SINT:
        return RenderFormat::R16_SINT;
    case ddspp::R8_TYPELESS:
        return RenderFormat::R8_TYPELESS;
    case ddspp::R8_UNORM:
        return RenderFormat::R8_UNORM;
    case ddspp::R8_UINT:
        return RenderFormat::R8_UINT;
    case ddspp::R8_SNORM:
        return RenderFormat::R8_SNORM;
    case ddspp::R8_SINT:
        return RenderFormat::R8_SINT;
    case ddspp::BC1_TYPELESS:
        return RenderFormat::BC1_TYPELESS;
    case ddspp::BC1_UNORM:
        return RenderFormat::BC1_UNORM;
    case ddspp::BC1_UNORM_SRGB:
        return RenderFormat::BC1_UNORM_SRGB;
    case ddspp::BC2_TYPELESS:
        return RenderFormat::BC2_TYPELESS;
    case ddspp::BC2_UNORM:
        return RenderFormat::BC2_UNORM;
    case ddspp::BC2_UNORM_SRGB:
        return RenderFormat::BC2_UNORM_SRGB;
    case ddspp::BC3_TYPELESS:
        return RenderFormat::BC3_TYPELESS;
    case ddspp::BC3_UNORM:
        return RenderFormat::BC3_UNORM;
    case ddspp::BC3_UNORM_SRGB:
        return RenderFormat::BC3_UNORM_SRGB;
    case ddspp::BC4_TYPELESS:
        return RenderFormat::BC4_TYPELESS;
    case ddspp::BC4_UNORM:
        return RenderFormat::BC4_UNORM;
    case ddspp::BC4_SNORM:
        return RenderFormat::BC4_SNORM;
    case ddspp::BC5_TYPELESS:
        return RenderFormat::BC5_TYPELESS;
    case ddspp::BC5_UNORM:
        return RenderFormat::BC5_UNORM;
    case ddspp::BC5_SNORM:
        return RenderFormat::BC5_SNORM;
    case ddspp::BC6H_TYPELESS:
        return RenderFormat::BC6H_TYPELESS;
    case ddspp::BC6H_UF16:
        return RenderFormat::BC6H_UF16;
    case ddspp::BC6H_SF16:
        return RenderFormat::BC6H_SF16;
    case ddspp::BC7_TYPELESS:
        return RenderFormat::BC7_TYPELESS;
    case ddspp::BC7_UNORM:
        return RenderFormat::BC7_UNORM;
    case ddspp::BC7_UNORM_SRGB:
        return RenderFormat::BC7_UNORM_SRGB;
    default:
        assert(false && "Unsupported format from DDS.");
        return RenderFormat::UNKNOWN;
    }
}

static bool LoadTexture(GuestTexture& texture, const uint8_t* data, size_t dataSize, RenderComponentMapping componentMapping, bool forceCubeMap = false)
{
    ddspp::Descriptor ddsDesc;
    if (ddspp::decode_header((unsigned char *)(data), ddsDesc) != ddspp::Error)
    {
        forceCubeMap &= (ddsDesc.type == ddspp::Texture2D) && (ddsDesc.arraySize == 1);
        uint32_t arraySize = ddsDesc.type == ddspp::TextureType::Cubemap ? (ddsDesc.arraySize * 6) : ddsDesc.arraySize;
            
        RenderTextureDesc desc;
        desc.dimension = ConvertTextureDimension(ddsDesc.type);
        desc.width = ddsDesc.width;
        desc.height = ddsDesc.height;
        desc.depth = ddsDesc.depth;
        desc.mipLevels = ddsDesc.numMips;
        desc.arraySize = arraySize;
        desc.format = ConvertDXGIFormat(ddsDesc.format);
        desc.flags = ddsDesc.type == ddspp::TextureType::Cubemap ? RenderTextureFlag::CUBE : RenderTextureFlag::NONE;

        if (forceCubeMap)
        {
            desc.arraySize = 6;
            desc.flags = RenderTextureFlag::CUBE;
        }

        texture.textureHolder = g_device->createTexture(desc);
        texture.texture = texture.textureHolder.get();
        texture.layout = RenderTextureLayout::COPY_DEST;

        RenderTextureViewDesc viewDesc;
        viewDesc.format = desc.format;
        viewDesc.dimension = ConvertTextureViewDimension(ddsDesc.type);
        viewDesc.mipLevels = ddsDesc.numMips;
        viewDesc.componentMapping = componentMapping;

        if (forceCubeMap)
            viewDesc.dimension = RenderTextureViewDimension::TEXTURE_CUBE;

        texture.textureView = texture.texture->createTextureView(viewDesc);
        texture.descriptorIndex = g_textureDescriptorAllocator.allocate();
        SetTextureDescriptor(g_textureDescriptorSet, texture.descriptorIndex, texture.texture, ddsDesc.width, ddsDesc.height, RenderTextureLayout::SHADER_READ, texture.textureView.get(),
            (viewDesc.dimension == RenderTextureViewDimension::TEXTURE_2D && desc.arraySize == 1) ? ddsDesc.numMips : 0);

        texture.width = ddsDesc.width;
        texture.height = ddsDesc.height;
        texture.viewDimension = viewDesc.dimension;

        struct Slice
        {
            uint32_t width;
            uint32_t height;
            uint32_t depth;
            uint32_t srcOffset;
            uint32_t dstOffset;
            uint32_t srcRowPitch;
            uint32_t dstRowPitch;
            uint32_t rowCount;
        };

        std::vector<Slice> slices;
        uint32_t curSrcOffset = 0;
        uint32_t curDstOffset = 0;

        for (uint32_t arraySlice = 0; arraySlice < arraySize; arraySlice++)
        {
            for (uint32_t mipSlice = 0; mipSlice < ddsDesc.numMips; mipSlice++)
            {
                auto& slice = slices.emplace_back();

                slice.width = std::max(1u, ddsDesc.width >> mipSlice);
                slice.height = std::max(1u, ddsDesc.height >> mipSlice);
                slice.depth = std::max(1u, ddsDesc.depth >> mipSlice);
                slice.srcOffset = curSrcOffset;
                slice.dstOffset = curDstOffset;
                uint32_t rowPitch = ((slice.width + ddsDesc.blockWidth - 1) / ddsDesc.blockWidth) * ddsDesc.bitsPerPixelOrBlock;
                slice.srcRowPitch = (rowPitch + 7) / 8;
                slice.dstRowPitch = (slice.srcRowPitch + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
                slice.rowCount = (slice.height + ddsDesc.blockHeight - 1) / ddsDesc.blockHeight;

                curSrcOffset += slice.srcRowPitch * slice.rowCount * slice.depth;
                curDstOffset += (slice.dstRowPitch * slice.rowCount * slice.depth + PLACEMENT_ALIGNMENT - 1) & ~(PLACEMENT_ALIGNMENT - 1);
            }
        }

        auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(curDstOffset));
        uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

        for (auto& slice : slices)
        {
            const uint8_t* srcData = data + ddsDesc.headerSize + slice.srcOffset;
            uint8_t* dstData = mappedMemory + slice.dstOffset;

            if (slice.srcRowPitch == slice.dstRowPitch)
            {
                memcpy(dstData, srcData, slice.srcRowPitch * slice.rowCount * slice.depth);
            }
            else
            {
                for (size_t i = 0; i < slice.rowCount * slice.depth; i++)
                {
                    memcpy(dstData, srcData, slice.srcRowPitch);
                    srcData += slice.srcRowPitch;
                    dstData += slice.dstRowPitch;
                }
            }
        }

        uploadBuffer->unmap();

        ExecuteCopyCommandList([&]
            {
                g_copyCommandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture.texture, RenderTextureLayout::COPY_DEST));

                auto copyTextureRegion = [&](Slice& slice, uint32_t subresourceIndex)
                    {
                        g_copyCommandList->copyTextureRegion(
                            RenderTextureCopyLocation::Subresource(texture.texture, subresourceIndex % ddsDesc.numMips, subresourceIndex / ddsDesc.numMips),
                            RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), desc.format, slice.width, slice.height, slice.depth, (slice.dstRowPitch * 8) / ddsDesc.bitsPerPixelOrBlock * ddsDesc.blockWidth, slice.dstOffset));
                    };

                for (size_t i = 0; i < slices.size(); i++)
                    copyTextureRegion(slices[i], i);

                // Duplicate the first face across the remaining 6 faces.
                if (forceCubeMap)
                {
                    for (size_t i = 1; i < 6; i++)
                    {
                        for (size_t j = 0; j < slices.size(); j++)
                            copyTextureRegion(slices[j], (slices.size() * i) + j);
                    }
                }
            });

        return true;
    }
    else
    {
        int width, height;
        void* stbImage = stbi_load_from_memory(data, dataSize, &width, &height, nullptr, 4);

        if (stbImage != nullptr)
        {
            texture.textureHolder = g_device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, RenderFormat::R8G8B8A8_UNORM));
            texture.texture = texture.textureHolder.get();
            texture.viewDimension = RenderTextureViewDimension::TEXTURE_2D;
            texture.layout = RenderTextureLayout::COPY_DEST;

            texture.descriptorIndex = g_textureDescriptorAllocator.allocate();
            SetTextureDescriptor(g_textureDescriptorSet, texture.descriptorIndex, texture.texture, uint32_t(width), uint32_t(height), RenderTextureLayout::SHADER_READ, nullptr, 1);

            uint32_t rowPitch = (width * 4 + PITCH_ALIGNMENT - 1) & ~(PITCH_ALIGNMENT - 1);
            uint32_t slicePitch = rowPitch * height;

            auto uploadBuffer = g_device->createBuffer(RenderBufferDesc::UploadBuffer(slicePitch));
            uint8_t* mappedMemory = reinterpret_cast<uint8_t*>(uploadBuffer->map());

            if (rowPitch == (width * 4))
            {
                memcpy(mappedMemory, stbImage, slicePitch);
            }
            else
            {
                auto data = reinterpret_cast<const uint8_t*>(stbImage);

                for (size_t i = 0; i < height; i++)
                {
                    memcpy(mappedMemory, data, width * 4);
                    data += width * 4;
                    mappedMemory += rowPitch;
                }
            }

            uploadBuffer->unmap();

            stbi_image_free(stbImage);

            ExecuteCopyCommandList([&]
                {
                    g_copyCommandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture.texture, RenderTextureLayout::COPY_DEST));

                    g_copyCommandList->copyTextureRegion(
                        RenderTextureCopyLocation::Subresource(texture.texture, 0),
                        RenderTextureCopyLocation::PlacedFootprint(uploadBuffer.get(), RenderFormat::R8G8B8A8_UNORM, width, height, 1, rowPitch / 4, 0));
                });

            return true;
        }
    }

    return false;
}

std::unique_ptr<GuestTexture> LoadTexture(const uint8_t* data, size_t dataSize, RenderComponentMapping componentMapping)
{
    GuestTexture texture(ResourceType::Texture);

    if (LoadTexture(texture, data, dataSize, componentMapping))
        return std::make_unique<GuestTexture>(std::move(texture));

    return nullptr;
}

static void DiffPatchTexture(GuestTexture& texture, uint8_t* data, uint32_t dataSize, XXH64_hash_t hash)
{
    auto header = reinterpret_cast<BlockCompressionDiffPatchHeader*>(g_buttonBcDiff.get());
    auto entries = reinterpret_cast<BlockCompressionDiffPatchEntry*>(g_buttonBcDiff.get() + header->entriesOffset);
    auto end = entries + header->entryCount;
    
    auto findResult = std::lower_bound(entries, end, hash, [](BlockCompressionDiffPatchEntry& lhs, XXH64_hash_t rhs)
        {
            return lhs.hash < rhs;
        });

    if (findResult != end && findResult->hash == hash)
    {
        auto patch = reinterpret_cast<BlockCompressionDiffPatch*>(g_buttonBcDiff.get() + findResult->patchesOffset);
        for (size_t i = 0; i < findResult->patchCount; i++)
        {
            assert(patch->destinationOffset + patch->patchBytesSize <= dataSize);
            memcpy(data + patch->destinationOffset, g_buttonBcDiff.get() + patch->patchBytesOffset, patch->patchBytesSize);
            ++patch;
        }

        GuestTexture patchedTexture(ResourceType::Texture);
        if (LoadTexture(patchedTexture, data, dataSize, {}))
            texture.patchedTexture = std::make_unique<GuestTexture>(std::move(patchedTexture));
    }
}

static void MakePictureData(GuestPictureData* pictureData, uint8_t* data, uint32_t dataSize)
{
    if ((pictureData->flags & 0x1) == 0 && data != nullptr)
    {
        GuestTexture texture(ResourceType::Texture);

        if (LoadTexture(texture, data, dataSize, {}))
        {
#ifdef _DEBUG
            texture.texture->setName(reinterpret_cast<char*>(g_memory.Translate(pictureData->name + 2)));
#endif
            XXH64_hash_t hash = XXH3_64bits(data, dataSize);

            // The whale in Cool Edge has a 2D texture assigned as a cubemap which makes it not display in recomp.
            // The hardware duplicates the first face to the remaining 6 faces, so to simulate that we'll recreate the asset.
            bool forceCubeMap = (dataSize == 0xAB38) && (hash == 0x160E9E250FDE88A9);
            if (forceCubeMap)
            {
                GuestTexture recreatedCubeMapTexture(ResourceType::Texture);
                if (LoadTexture(recreatedCubeMapTexture, data, dataSize, {}, true))
                    texture.recreatedCubeMapTexture = std::make_unique<GuestTexture>(std::move(recreatedCubeMapTexture));
            }

            DiffPatchTexture(texture, data, dataSize, hash);

            auto* kept = g_userHeap.AllocPhysical<GuestTexture>(std::move(texture));
#if defined(__SWITCH__)
            if (kept->patchedTexture != nullptr)
                NotePatchedTexture(kept);
#endif
            pictureData->texture = g_memory.MapVirtual(kept);
            pictureData->type = 0;
        }
    }
}

void IndexBufferLengthMidAsmHook(PPCRegister& r3)
{
    r3.u64 *= 2;
}

void SetShadowResolutionMidAsmHook(PPCRegister& r11)
{
    auto res = (int32_t)Config::ShadowResolution.Value;

    if (res > 0)
        r11.u64 = res;
}

static void SetResolution(be<uint32_t>* device)
{
#if defined(__SWITCH__)
    // SwitchPresentWithoutRecordWait: the render thread may still be recording the previous frame.
    if (g_presentWithoutRecordWait)
        WaitForPresentTail(false);
#endif
    Video::ComputeViewportDimensions();

    uint32_t width = Video::SceneWidth();
    uint32_t height = Video::SceneHeight();
    device[46] = width == 0 ? 880 : width;
    device[47] = height == 0 ? 720 : height;
}

// The game does some weird stuff to render targets if they are above 
// 1024x1024 resolution, setting this bool at address 20 seems to avoid all that.
PPC_FUNC(sub_82E9F048)
{
    PPC_STORE_U8(ctx.r4.u32 + 20, 1);
    PPC_STORE_U32(ctx.r4.u32 + 44, PPC_LOAD_U32(ctx.r4.u32 + 8)); // Width
    PPC_STORE_U32(ctx.r4.u32 + 48, PPC_LOAD_U32(ctx.r4.u32 + 12)); // Height
}

static GuestShader* g_movieVertexShader;
static GuestVertexDeclaration* g_movieVertexDeclaration;

static void ScreenShaderInit(be<uint32_t>* a1, uint32_t a2, uint32_t a3, GuestVertexElement* vertexElements)
{
    if (g_moviePixelShader == nullptr)
    {
        g_moviePixelShader = g_userHeap.AllocPhysical<GuestShader>(ResourceType::PixelShader);
        g_moviePixelShader->shader = CREATE_SHADER(movie_ps);
#if defined(__SWITCH__)
#endif
    }

    if (g_movieVertexShader == nullptr)
    {
        g_movieVertexShader = g_userHeap.AllocPhysical<GuestShader>(ResourceType::VertexShader);
        g_movieVertexShader->shader = CREATE_SHADER(movie_vs);
#if defined(__SWITCH__)
        g_sceneOnly.movieVertexShader = g_movieVertexShader;
#endif
    }

    if (g_movieVertexDeclaration == nullptr)
        g_movieVertexDeclaration = CreateVertexDeclarationWithoutAddRef(vertexElements);

    g_moviePixelShader->AddRef();
    g_movieVertexShader->AddRef();
    g_movieVertexDeclaration->AddRef();

    a1[2] = g_memory.MapVirtual(g_moviePixelShader);
    a1[3] = g_memory.MapVirtual(g_movieVertexShader);
    a1[4] = g_memory.MapVirtual(g_movieVertexDeclaration);
}

void MovieRendererMidAsmHook(PPCRegister& r3)
{
    auto device = reinterpret_cast<GuestDevice*>(g_memory.Translate(r3.u32));

    // Force linear filtering & clamp addressing
    for (size_t i = 0; i < 3; i++)
    {
        device->samplerStates[i].data[0] = (device->samplerStates[i].data[0].get() & ~0x7fc00) | 0x24800;
        device->samplerStates[i].data[3] = (device->samplerStates[i].data[3].get() & ~0x1f80000) | 0x1280000;
    }

    device->dirtyFlags[3] = device->dirtyFlags[3].get() | 0xe0000000ull;
}

static PPCRegister g_r4;
static PPCRegister g_r5;

// CRenderDirectorFxPipeline::Initialize
PPC_FUNC_IMPL(__imp__sub_8258C8A0);
PPC_FUNC(sub_8258C8A0)
{
    g_r4 = ctx.r4;
    g_r5 = ctx.r5;
    __imp__sub_8258C8A0(ctx, base);
}

// CRenderDirectorFxPipeline::Update
PPC_FUNC_IMPL(__imp__sub_8258CAE0);
PPC_FUNC(sub_8258CAE0)
{
    if (g_needsResize)
    {
        // Backup job values. These get modified by cutscenes, 
        // and resizing will cause the values to be forgotten.
        auto traverseFxJobs = [&]<typename TCallback>(const TCallback& callback)
        {
            uint32_t scheduler = PPC_LOAD_U32(ctx.r3.u32 + 0xE0);
            if (scheduler != NULL)
            {
                uint32_t member = PPC_LOAD_U32(scheduler + 0x8);
                if (member != NULL)
                {
                    for (uint32_t it = PPC_LOAD_U32(member + 0x24); it != PPC_LOAD_U32(member + 0x28); it += 8)
                    {
                        uint32_t job = PPC_LOAD_U32(it);
                        if (job != NULL)
                            callback(job);
                    }
                }
            }
        };

        union JobValues
        {
            struct
            {
                uint8_t field50[0x18];
                uint8_t field88;
            } fade;

            struct
            {
                uint8_t camera[0x120];
                uint8_t field44;
                uint8_t fieldA0;
            } shadowMap;
        };

        std::map<uint32_t, JobValues> jobValuesMap;
        traverseFxJobs([&](uint32_t job)
            {
                uint32_t vfTable = PPC_LOAD_U32(job);

                if (vfTable == 0x820CA6F8) // SWA::CFxFade
                {
                    // NOTE: Intentionally not storing shared pointers here. 
                    // Game sends messages that assign these every frame already.
                    JobValues jobValues{};

                    memcpy(jobValues.fade.field50, base + job + 0x50, sizeof(jobValues.fade.field50));
                    jobValues.fade.field88 = PPC_LOAD_U8(job + 0x88);

                    jobValuesMap.emplace(PPC_LOAD_U32(job + 0x48), jobValues);
                }
                else if (vfTable == 0x820CAC5C) // SWA::CFxShadowMap
                {
                    for (uint32_t it = PPC_LOAD_U32(job + 0x88); it != PPC_LOAD_U32(job + 0x8C); it += 8)
                    {
                        uint32_t camera = PPC_LOAD_U32(it);
                        if (camera != NULL && PPC_LOAD_U32(camera) == 0x820BF83C) // SWA::CShadowMapCameraLiSPSM
                        {
                            JobValues jobValues{};

                            memcpy(jobValues.shadowMap.camera, base + camera, sizeof(jobValues.shadowMap.camera));
                            jobValues.shadowMap.field44 = PPC_LOAD_U8(job + 0x44);
                            jobValues.shadowMap.fieldA0 = PPC_LOAD_U8(job + 0xA0);

                            jobValuesMap.emplace(vfTable, jobValues);
                            break;
                        }
                    }
                }
            });

        auto r3 = ctx.r3;
        ctx.r4 = g_r4;
        ctx.r5 = g_r5;
        __imp__sub_8258C8A0(ctx, base);
        ctx.r3 = r3;

        // Restore job values.
        traverseFxJobs([&](uint32_t job)
            {
                uint32_t vfTable = PPC_LOAD_U32(job);

                if (vfTable == 0x820CA6F8) // SWA::CFxFade
                {
                    auto findResult = jobValuesMap.find(PPC_LOAD_U32(job + 0x48));
                    if (findResult != jobValuesMap.end()) // May NOT actually be found.
                    {
                        memcpy(base + job + 0x50, findResult->second.fade.field50, sizeof(findResult->second.fade.field50));
                        PPC_STORE_U8(job + 0x88, findResult->second.fade.field88);
                    }
                }
                else if (vfTable == 0x820CAC5C) // SWA::CFxShadowMap
                {
                    auto findResult = jobValuesMap.find(vfTable);
                    if (findResult != jobValuesMap.end()) // Would be weird if this one wasn't found.
                    {
                        for (uint32_t it = PPC_LOAD_U32(job + 0x88); it != PPC_LOAD_U32(job + 0x8C); it += 8)
                        {
                            uint32_t camera = PPC_LOAD_U32(it);
                            if (camera != NULL && PPC_LOAD_U32(camera) == 0x820BF83C) // SWA::CShadowMapCameraLiSPSM
                            {
                                memcpy(base + camera, findResult->second.shadowMap.camera, sizeof(findResult->second.shadowMap.camera));
                                PPC_STORE_U32(job + 0x80, camera);
                                PPC_STORE_U8(job + 0x44, findResult->second.shadowMap.field44);
                                PPC_STORE_U8(job + 0xA0, findResult->second.shadowMap.fieldA0);
                                break;
                            }
                        }
                    }
                }
            });

        g_needsResize = false;
    }

    __imp__sub_8258CAE0(ctx, base);
}

PPC_FUNC_IMPL(__imp__sub_824EB5B0);
PPC_FUNC(sub_824EB5B0)
{
    g_updateDirectorProfiler.Begin();
    __imp__sub_824EB5B0(ctx, base);
    g_updateDirectorProfiler.End();
}

PPC_FUNC_IMPL(__imp__sub_824EB290);
PPC_FUNC(sub_824EB290)
{
    g_renderDirectorProfiler.Begin();
    __imp__sub_824EB290(ctx, base);
    g_renderDirectorProfiler.End();
}

// World map disables VERT+, so scaling by width does not work for it.
static uint32_t g_forceCheckHeightForPostProcessFix;

// SWA::CWorldMapCamera::CWorldMapCamera
PPC_FUNC_IMPL(__imp__sub_824860E0);
PPC_FUNC(sub_824860E0)
{
    ++g_forceCheckHeightForPostProcessFix;
    __imp__sub_824860E0(ctx, base);
}

// SWA::CCameraController::~CCameraController
PPC_FUNC_IMPL(__imp__sub_824831D0);
PPC_FUNC(sub_824831D0)
{
    if (PPC_LOAD_U32(ctx.r3.u32) == 0x8202BF1C) // SWA::CWorldMapCamera
        --g_forceCheckHeightForPostProcessFix;

    __imp__sub_824831D0(ctx, base);
}

void PostProcessResolutionFix(PPCRegister& r4, PPCRegister& f1, PPCRegister& f2)
{
    auto device = reinterpret_cast<be<uint32_t>*>(g_memory.Translate(r4.u32));

    uint32_t width = device[46].get();
    uint32_t height = device[47].get();
    double aspectRatio = double(width) / double(height);

    double factor;
    if ((aspectRatio >= WIDE_ASPECT_RATIO) || (g_forceCheckHeightForPostProcessFix != 0))
        factor = 720.0 / double(height);
    else
        factor = 1280.0 / double(width);

    f1.f64 *= factor;
    f2.f64 *= factor;
}

void LightShaftAspectRatioFix(PPCRegister& f28, PPCRegister& f0)
{
    f28.f64 = f0.f64;
}

static const be<uint16_t> g_particleTestIndexBuffer[] =
{
    0, 1, 2,
    0, 2, 3,
    0, 3, 4,
    0, 4, 5
};

bool ParticleTestIndexBufferMidAsmHook(PPCRegister& r30)
{
    if (!g_capabilities.triangleFan)
    {
        auto buffer = CreateIndexBuffer(sizeof(g_particleTestIndexBuffer), 0, D3DFMT_INDEX16);
        void* memory = LockIndexBuffer(buffer, 0, 0, 0);
        memcpy(memory, g_particleTestIndexBuffer, sizeof(g_particleTestIndexBuffer));
        UnlockIndexBuffer(buffer);

        r30.u32 = g_memory.MapVirtual(buffer);
        return true;
    }
    return false;
}

void ParticleTestDrawIndexedPrimitiveMidAsmHook(PPCRegister& r7)
{
    if (!g_capabilities.triangleFan)
        r7.u64 = std::size(g_particleTestIndexBuffer);
}

void MotionBlurPrevInvViewProjectionMidAsmHook(PPCRegister& r10)
{
    auto mtxProjection = reinterpret_cast<be<float>*>(g_memory.Translate(r10.u32));

    // Reverse Z. Have to be done on CPU side because the matrix multiplications
    // add up and it loses precision by the time it's sent to GPU.
    mtxProjection[10] = -(mtxProjection[10] + 1.0f);
    mtxProjection[14] = -mtxProjection[14];
}

// Normally, we could delay setting IsMadeOne, but the game relies on that flag
// being present to handle load priority. To work around that, we can prevent
// IsMadeAll from being set until the compilation is finished. Time for a custom flag!
enum
{
    eDatabaseDataFlags_CompilingPipelines = 0x80
};

// This is passed to pipeline compilation threads to keep the loading screen busy until 
// all of them are finished. A shared pointer makes sure the destructor is called only once.
struct PipelineTaskToken
{
    PipelineTaskType type{};
    boost::shared_ptr<Hedgehog::Database::CDatabaseData> databaseData;

    PipelineTaskToken() : databaseData()
    {
    }

    PipelineTaskToken(const PipelineTaskToken&) = delete;

    PipelineTaskToken(PipelineTaskToken&& other)
        : type(std::exchange(other.type, PipelineTaskType::Null))
        , databaseData(std::exchange(other.databaseData, nullptr))
    {
    }

    ~PipelineTaskToken()
    {
        if (type != PipelineTaskType::Null)
        {
            if (databaseData.get() != nullptr)
                databaseData->m_Flags &= ~eDatabaseDataFlags_CompilingPipelines;

            if ((--g_compilingPipelineTaskCount) == 0)
                g_compilingPipelineTaskCount.notify_one();
        }
    }
};

struct PipelineStateQueueItem
{
    XXH64_hash_t pipelineHash;
    PipelineState pipelineState;
    std::shared_ptr<PipelineTaskToken> token;
#ifdef ASYNC_PSO_DEBUG
    std::string pipelineName;
#endif
};

static moodycamel::BlockingConcurrentQueue<PipelineStateQueueItem> g_pipelineStateQueue;

#if defined(__SWITCH__)
// Printed with each stall watchdog dump (os/switch_stall_watch.h), on its thread: only atomics and the
// queues' approximate sizes, nothing that locks.
static void ReportRendererState(std::string& out)
{
    AppendFormat(out, "render queue ~%zu commands (%llu taken so far), pipeline queue ~%zu, pipeline tasks %u pending "
        "and %u compiling, command list %s",
        g_renderQueue.size_approx(), (unsigned long long)g_renderCommandsTaken.load(std::memory_order_relaxed),
        g_pipelineStateQueue.size_approx(), g_pendingPipelineTaskCount.load(std::memory_order_relaxed),
        g_compilingPipelineTaskCount.load(std::memory_order_relaxed),
        g_executedCommandList.load(std::memory_order_relaxed) ? "executed" : "not executed yet");
}

// A pipeline variant the render thread wants but does not wait for (built by the compiler threads).
static void EnqueueSwitchPipelineVariant(const PipelineState& pipelineState, XXH64_hash_t hash)
{
    PipelineStateQueueItem queueItem;
    queueItem.pipelineHash = hash;
    queueItem.pipelineState = pipelineState;
#ifdef ASYNC_PSO_DEBUG
    queueItem.pipelineName = fmt::format("COVERAGE {:X}", hash);
#endif
    g_pipelineStateQueue.enqueue(queueItem);
}
#endif

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// Render thread only: specialized variants already handed to the compiler threads.
static ankerl::unordered_dense::set<XXH64_hash_t> g_specializedPipelinesRequested;

#if defined(__SWITCH__)
// Red, green and blue of a pixel constant are 0 (either sign).
static bool IsBlack(uint32_t pixelConstant)
{
    const uint32_t* c = &g_pixelShaderConstants[pixelConstant * 4];
    return ((c[0] | c[1] | c[2]) << 1) == 0;
}

// SwitchDeko3DDarkLights: mrgEyeLight_Diffuse and _Specular are c58 and c59, mrgLocalLight0-3_Color c39, c43, c47 and c51 in every shader.
static uint32_t DarkLightBits()
{
    uint32_t dark = 0;
    while (dark < 4 && IsBlack(51 - 4 * dark))
        dark++;

    return dark << SPEC_CONSTANT_LOCAL_LIGHTS_DARK_SHIFT | (IsBlack(58) && IsBlack(59) ? SPEC_CONSTANT_EYE_LIGHT_DARK : 0);
}
#endif

// The bits a sanitized state gets for the draw; bonesBits returns the skinning part alone.
static uint32_t SpecializationBits(const PipelineState& pipelineState, uint32_t& bonesBits)
{
    bonesBits = 0;

    // mrgHasBone is vertex boolean b0 in every shader carrying the bit (XenosRecomp checks).
    const auto* vertexEntry = pipelineState.vertexShader->shaderCacheEntry;
    if (g_bonesSpecialization && vertexEntry != nullptr && (vertexEntry->specConstantsMask & SPEC_CONSTANT_BONES_SPECIALIZED) != 0)
    {
        bonesBits = SPEC_CONSTANT_BONES_SPECIALIZED;
        if ((g_sharedConstants.booleans & 0x1) != 0)
            bonesBits |= SPEC_CONSTANT_HAS_BONES;
    }

    uint32_t gatherBits = 0;
#if defined(__SWITCH__)
    // [Switch] SwitchShadowGatherSpecialization. UpdateGatherableSlot marks the pipeline dirty whenever
    // g_GatherableSlots changes, so the choice is made again before the next draw.
    if (g_shadowGatherSpecialization && (pipelineState.specConstants & SPEC_CONSTANT_SHADOW_GATHER) != 0 &&
        pipelineState.pixelShader != nullptr && pipelineState.pixelShader->shaderCacheEntry != nullptr)
    {
        const uint32_t slots = pipelineState.pixelShader->shaderCacheEntry->gatherSlots;
        if (slots != 0 && (slots & ~g_sharedConstants.gatherableSlots) == 0)
            gatherBits = SPEC_CONSTANT_SHADOW_GATHER_KNOWN;
    }

    // SwitchDeko3DDarkLights. Only the lights that the shader has (a shader without local lights tests one bit). FlushRenderState marks the
    // pipeline dirty when they change.
    if (g_darkLights && pipelineState.pixelShader != nullptr && pipelineState.pixelShader->shaderCacheEntry != nullptr)
        gatherBits |= g_darkLightBits & pipelineState.pixelShader->shaderCacheEntry->specConstantsMask;
#endif

    return bonesBits | gatherBits;
}

static RenderPipeline* FindSpecializedPipeline(const PipelineState& pipelineState, uint32_t bits, bool request)
{
    PipelineState specialized = pipelineState;
    specialized.specConstants |= bits;

    const XXH64_hash_t hash = XXH3_64bits(&specialized, sizeof(specialized));
    auto findResult = g_pipelines.find(hash);
    if (findResult != g_pipelines.end() && findResult->second != nullptr)
        return findResult->second.get();

    // Built by the compiler threads at their low priority, like the loading-time pipelines; it arrives
    // through RenderCommandType::AddPipeline and is used from then on.
    if (request && g_specializedPipelinesRequested.emplace(hash).second)
    {
        PipelineStateQueueItem queueItem;
        queueItem.pipelineHash = hash;
        queueItem.pipelineState = specialized;
#ifdef ASYNC_PSO_DEBUG
        queueItem.pipelineName = fmt::format("SPECIALIZED {:X}", hash);
#endif
        g_pipelineStateQueue.enqueue(queueItem);
    }

    return nullptr;
}

static RenderPipeline* GetSpecializedPipeline(const PipelineState& pipelineState)
{
    uint32_t bonesBits = 0;
    const uint32_t bits = SpecializationBits(pipelineState, bonesBits);
    if (bits == 0)
        return nullptr;

    if (RenderPipeline* pipeline = FindSpecializedPipeline(pipelineState, bits, true))
        return pipeline;

#if defined(__SWITCH__)
    // While the variant for black lights is being built: the one that lights them.
    if ((bits & SPEC_CONSTANT_DARK_LIGHTS) != 0 && (bits & ~SPEC_CONSTANT_DARK_LIGHTS) != 0)
    {
        if (RenderPipeline* pipeline = FindSpecializedPipeline(pipelineState, bits & ~SPEC_CONSTANT_DARK_LIGHTS, true))
            return pipeline;
    }
#endif

    // While the full variant is being built: the skinning one, if loading built it.
    if (bonesBits != 0 && bonesBits != bits)
        return FindSpecializedPipeline(pipelineState, bonesBits, false);

    return nullptr;
}
#endif

static void CompilePipeline(XXH64_hash_t pipelineHash, const PipelineState& pipelineState
#ifdef ASYNC_PSO_DEBUG
    , const std::string& pipelineName
#endif
)
{
    auto pipeline = CreateGraphicsPipeline(pipelineState);
#ifdef ASYNC_PSO_DEBUG
    pipeline->setName(pipelineName);
#endif

    // Will get dropped in render thread if a different thread already managed to compile this.
    RenderCommand cmd;
    cmd.type = RenderCommandType::AddPipeline;
    cmd.addPipeline.hash = pipelineHash;
    cmd.addPipeline.pipeline = pipeline.release();
    EnqueueRenderCommand(cmd);
}

#if defined(__SWITCH__)
// SwitchPipelineCacheSaveAfterCompiles: see PipelineCompilerThread.
static std::atomic<uint32_t> g_pipelineCompilesInFlight{ 0 };
static std::atomic<bool> g_pipelinesCompiledSinceSave{ false };
#endif

static void PipelineCompilerThread()
{
#ifdef _WIN32
    int threadPriority = THREAD_PRIORITY_LOWEST;
    SetThreadPriority(GetCurrentThread(), threadPriority);
    GuestThread::SetThreadName(GetCurrentThreadId(), "Pipeline Compiler Thread");
#elif defined(__SWITCH__)
    // Lowest priority: only run when a core is otherwise idle, mirroring the
    // THREAD_PRIORITY_LOWEST intent above. Three shared cores cannot afford
    // shader compilation competing with game threads.
    svcSetThreadPriority(threadGetCurHandle(), 0x3B);
    os::switch_cpu_profiler::RegisterCurrentThread("pipeline compiler");
#endif

    std::unique_ptr<GuestThreadContext> ctx;
#if defined(__SWITCH__)
    bool coreApplied = false;
#endif

    while (true)
    {
        PipelineStateQueueItem queueItem;
        g_pipelineStateQueue.wait_dequeue(queueItem);

        if (ctx == nullptr)
            ctx = std::make_unique<GuestThreadContext>(0);

#if defined(__SWITCH__)
        if (!coreApplied && g_hostThreadCoresReady.load(std::memory_order_acquire))
        {
            coreApplied = true;
            SetHostThreadCore(2);
        }
#endif

#ifdef _WIN32
        int newThreadPriority = threadPriority;

        bool loading = *SWA::SGlobals::ms_IsLoading;
        if (loading)
            newThreadPriority = THREAD_PRIORITY_HIGHEST;
        else
            newThreadPriority = THREAD_PRIORITY_LOWEST;

        if (newThreadPriority != threadPriority)
        {
            SetThreadPriority(GetCurrentThread(), newThreadPriority);
            threadPriority = newThreadPriority;
        }
#endif

#if defined(__SWITCH__)
        g_pipelineCompilesInFlight.fetch_add(1, std::memory_order_acq_rel);
#endif
        CompilePipeline(queueItem.pipelineHash, queueItem.pipelineState
#ifdef ASYNC_PSO_DEBUG
            , queueItem.pipelineName.c_str()
#endif
        );
#if defined(__SWITCH__)
        // SwitchPipelineCacheSaveAfterCompiles: the pipelines compiled after a stage load (a loading screen's end
        // saves the cache before they are made) are saved once the queue drains, instead of at the next loading
        // screen, which may never come in this session. The save skips everything when they all hit the cache.
        g_pipelinesCompiledSinceSave.store(true, std::memory_order_release);
        if (g_pipelineCompilesInFlight.fetch_sub(1, std::memory_order_acq_rel) == 1 && Config::SwitchPipelineCacheSaveAfterCompiles &&
            g_pipelineStateQueue.size_approx() == 0 && !*SWA::SGlobals::ms_IsLoading &&
            g_pipelinesCompiledSinceSave.exchange(false, std::memory_order_acq_rel))
        {
            RequestPipelineCacheSave();
        }
#endif

        std::this_thread::yield();
    }
}

static std::vector<std::unique_ptr<std::thread>> g_pipelineCompilerThreads = []()
    {
        size_t threadCount = std::max(2u, (std::thread::hardware_concurrency() * 2) / 3);

        std::vector<std::unique_ptr<std::thread>> threads(threadCount);
        for (auto& thread : threads)
            thread = std::make_unique<std::thread>(PipelineCompilerThread);

        return threads;
    }();

static constexpr uint32_t MODEL_DATA_VFTABLE = 0x82073A44;
static constexpr uint32_t TERRAIN_MODEL_DATA_VFTABLE = 0x8211D25C;
static constexpr uint32_t PARTICLE_MATERIAL_VFTABLE = 0x8211F198;

// Allocate the shared pointer only when new compilations are happening.
// If nothing was compiled, the local "token" variable will get destructed with RAII instead.
struct PipelineTaskTokenPair
{
    PipelineTaskToken token;
    std::shared_ptr<PipelineTaskToken> sharedToken;
};

// Having this separate, because I don't want to lock a mutex in the render thread before
// every single draw. Might be worth profiling to see if it actually has an impact and merge them.
static xxHashMap<PipelineState> g_asyncPipelineStates;

static void EnqueueGraphicsPipelineCompilation(
    const PipelineState& pipelineState, 
    PipelineTaskTokenPair& tokenPair, 
    const char* name,
    bool isPrecompiledPipeline = false)
{
#if defined(__SWITCH__)
    // SwitchSceneR11G11B10: the scene's target is the RGBA16F one with a depth buffer (its other user is asked for as before, in vain).
    if (g_scene.smallColorFormat && pipelineState.renderTargetFormat == RenderFormat::R16G16B16A16_FLOAT &&
        pipelineState.depthStencilFormat == RenderFormat::D32_FLOAT)
    {
        PipelineState scenePipelineState = pipelineState;
        scenePipelineState.renderTargetFormat = RenderFormat::R11G11B10_FLOAT;
        return EnqueueGraphicsPipelineCompilation(scenePipelineState, tokenPair, name, isPrecompiledPipeline);
    }
#endif

    XXH64_hash_t hash = XXH3_64bits(&pipelineState, sizeof(pipelineState));
    bool shouldCompile = g_asyncPipelineStates.emplace(hash, pipelineState).second;

    if (shouldCompile)
    {
        bool loading = *SWA::SGlobals::ms_IsLoading;
        if (!loading && isPrecompiledPipeline)
        {
            // We can just compile here during the logos.
            CompilePipeline(hash, pipelineState
#ifdef ASYNC_PSO_DEBUG
                , fmt::format("CACHE {} {:X}", name, hash)
#endif
            );
        }
        else
        {
            if (tokenPair.sharedToken == nullptr && tokenPair.token.type != PipelineTaskType::Null)
                tokenPair.sharedToken = std::make_shared<PipelineTaskToken>(std::move(tokenPair.token));

            PipelineStateQueueItem queueItem;
            queueItem.pipelineHash = hash;
            queueItem.pipelineState = pipelineState;
            queueItem.token = tokenPair.sharedToken;
#ifdef ASYNC_PSO_DEBUG
            queueItem.pipelineName = fmt::format("ASYNC {} {:X}", name, hash);
#endif
            g_pipelineStateQueue.enqueue(queueItem);
        }
    }

#ifdef PSO_CACHING_CLEANUP
    if (shouldCompile && isPrecompiledPipeline)
    {
        std::lock_guard lock(g_pipelineCacheMutex);
        g_pipelineStatesToCache.emplace(hash, pipelineState);
    }
#endif

#ifdef PSO_CACHING
    if (!isPrecompiledPipeline)
    {
        std::lock_guard lock(g_pipelineCacheMutex);
        g_pipelineStatesToCache.erase(hash);
    }
#endif
}

struct CompilationArgs
{
    PipelineTaskTokenPair tokenPair;
    bool noGI{};
    bool hasMoreThanOneBone{};
    bool velocityMapQuickStep{};
    bool objectIcon{};
    bool instancing{};
};

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
// [Switch] SwitchPrecompileBonesVariants. The render thread asks for the variant of a pipeline built for
// the draw's mrgHasBone (vertex boolean b0) and draws with the generic one until a compiler thread has
// built it. Loading screens build the variant a model will use too (b0 is set for models with more than
// one node), so it is ready from the first frame. A wrong guess only costs the unused variant.
static void EnqueueBonesVariantCompilation(const PipelineState& sanitizedState, bool hasBones, PipelineTaskTokenPair& tokenPair, const char* name)
{
    if (!g_precompileBonesVariants || sanitizedState.vertexShader == nullptr)
        return;

    const auto* shaderCacheEntry = sanitizedState.vertexShader->shaderCacheEntry;
    if (shaderCacheEntry == nullptr || (shaderCacheEntry->specConstantsMask & SPEC_CONSTANT_BONES_SPECIALIZED) == 0)
        return;

    // The same state as SpecializationBits builds from the sanitized one, so the same hash.
    PipelineState specialized = sanitizedState;
    specialized.specConstants |= SPEC_CONSTANT_BONES_SPECIALIZED;
    if (hasBones)
        specialized.specConstants |= SPEC_CONSTANT_HAS_BONES;

#if defined(__SWITCH__)
    // Its shadow slots will most likely be gatherable (shadow maps are point-sampled, one mip, power of
    // two): build the variant the render thread will ask for then. A wrong guess costs an unused pipeline.
    if (g_shadowGatherSpecialization && (specialized.specConstants & SPEC_CONSTANT_SHADOW_GATHER) != 0 &&
        specialized.pixelShader != nullptr && specialized.pixelShader->shaderCacheEntry != nullptr &&
        specialized.pixelShader->shaderCacheEntry->gatherSlots != 0)
    {
        specialized.specConstants |= SPEC_CONSTANT_SHADOW_GATHER_KNOWN;
    }
#endif

    EnqueueGraphicsPipelineCompilation(specialized, tokenPair, name);
}
#endif

enum class MeshLayer
{
    Opaque,
    Transparent,
    PunchThrough,
    Special
};

struct Mesh
{
    uint32_t vertexSize{};
    uint32_t morphTargetVertexSize{};
    GuestVertexDeclaration* vertexDeclaration{};
    Hedgehog::Mirage::CMaterialData* material{};
    MeshLayer layer{};
    bool morphModel{};
};

static void CompileMeshPipeline(const Mesh& mesh, CompilationArgs& args)
{
    if (mesh.material == nullptr || mesh.material->m_spShaderListData.get() == nullptr)
        return;

    auto& shaderList = mesh.material->m_spShaderListData;

    bool isFur = !mesh.morphModel && !args.instancing &&
        strstr(shaderList->m_TypeAndName.c_str(), "Fur") != nullptr;

    bool isSky = !mesh.morphModel && !args.instancing &&
        strstr(shaderList->m_TypeAndName.c_str(), "Sky") != nullptr;

    bool isSonicMouth = !mesh.morphModel && !args.instancing &&
        strcmp(mesh.material->m_TypeAndName.c_str() + 2, "sonic_gm_mouth_duble") == 0 &&
        strcmp(shaderList->m_TypeAndName.c_str() + 3, "SonicSkin_dspf[b]") == 0;

    bool compiledOutsideMainFramebuffer = !args.instancing && !isFur && !isSky;

    bool constTexCoord;
    if (args.instancing)
    {
        constTexCoord = false;
    }
    else
    {
        constTexCoord = true;
        if (mesh.material->m_spTexsetData.get() != nullptr)
        {
            for (size_t i = 1; i < mesh.material->m_spTexsetData->m_TextureList.size(); i++)
            {
                if (mesh.material->m_spTexsetData->m_TextureList[i]->m_TexcoordIndex !=
                    mesh.material->m_spTexsetData->m_TextureList[0]->m_TexcoordIndex)
                {
                    constTexCoord = false;
                    break;
                }
            }
        }
    }

    // Shadow pipeline.
    if (compiledOutsideMainFramebuffer && (mesh.layer == MeshLayer::Opaque || mesh.layer == MeshLayer::PunchThrough))
    {
        PipelineState pipelineState{};

        if (mesh.layer == MeshLayer::PunchThrough)
        {
            pipelineState.vertexShader = FindShaderCacheEntry(0xDD4FA7BB53876300)->guestShader;
            pipelineState.pixelShader = FindShaderCacheEntry(0xE2ECA594590DDE8B)->guestShader;
        }
        else
        {
            pipelineState.vertexShader = FindShaderCacheEntry(0x8E4BB23465BD909E)->guestShader;
        }

        pipelineState.vertexDeclaration = mesh.vertexDeclaration;
        pipelineState.cullMode = mesh.material->m_DoubleSided ? RenderCullMode::NONE : RenderCullMode::BACK;
        pipelineState.zFunc = RenderComparisonFunction::LESS_EQUAL;
        
        if (g_capabilities.dynamicDepthBias)
        {
            // Put common depth bias values for reducing unnecessary calls.
            if (!g_deko3d)
            {
                pipelineState.depthBias = COMMON_DEPTH_BIAS_VALUE;
                pipelineState.slopeScaledDepthBias = COMMON_SLOPE_SCALED_DEPTH_BIAS_VALUE;
            }
        }
        else 
        {
            pipelineState.depthBias = (1 << 24) * (*reinterpret_cast<be<float>*>(g_memory.Translate(0x83302760)));
            pipelineState.slopeScaledDepthBias = *reinterpret_cast<be<float>*>(g_memory.Translate(0x83302764));
        }

        pipelineState.colorWriteEnable = 0;
        pipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
        pipelineState.vertexStrides[0] = mesh.vertexSize;
        pipelineState.depthStencilFormat = RenderFormat::D32_FLOAT;

        if (mesh.layer == MeshLayer::PunchThrough)
            pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TEST;

        const char* name = (mesh.layer == MeshLayer::PunchThrough ? "MakeShadowMapTransparent" : "MakeShadowMap");
        SanitizePipelineState(pipelineState);
        EnqueueGraphicsPipelineCompilation(pipelineState, args.tokenPair, name);
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
        if (!mesh.morphModel)
            EnqueueBonesVariantCompilation(pipelineState, args.hasMoreThanOneBone, args.tokenPair, name);
#endif

        // Morph models have 4 targets where unused targets default to the first vertex stream.
        if (mesh.morphModel)
        {
            for (size_t i = 0; i < 5; i++)
            {
                for (size_t j = 0; j < 4; j++)
                    pipelineState.vertexStrides[j + 1] = i > j ? mesh.morphTargetVertexSize : mesh.vertexSize;

                SanitizePipelineState(pipelineState);
                EnqueueGraphicsPipelineCompilation(pipelineState, args.tokenPair, name);
            }
        }
    }

    // Motion blur pipeline. We could normally do the player here only, but apparently Werehog enemies also have object blur.
    // TODO: Do punch through meshes get rendered?
    if (!mesh.morphModel && compiledOutsideMainFramebuffer && args.hasMoreThanOneBone && mesh.layer == MeshLayer::Opaque)
    {
        PipelineState pipelineState{};
        pipelineState.vertexShader = FindShaderCacheEntry(0x4620B236DC38100C)->guestShader;
        pipelineState.pixelShader = FindShaderCacheEntry(0xBBDB735BEACC8F41)->guestShader;
        pipelineState.vertexDeclaration = mesh.vertexDeclaration;
        pipelineState.cullMode = RenderCullMode::NONE;
        pipelineState.zFunc = RenderComparisonFunction::GREATER_EQUAL;
        pipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
        pipelineState.vertexStrides[0] = mesh.vertexSize;
        pipelineState.renderTargetFormat = RenderFormat::R8G8B8A8_UNORM;
        pipelineState.depthStencilFormat = RenderFormat::D32_FLOAT;
        pipelineState.specConstants = SPEC_CONSTANT_REVERSE_Z;

        SanitizePipelineState(pipelineState);
        EnqueueGraphicsPipelineCompilation(pipelineState, args.tokenPair, "FxVelocityMap");
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
        EnqueueBonesVariantCompilation(pipelineState, args.hasMoreThanOneBone, args.tokenPair, "FxVelocityMap");
#endif

        if (args.velocityMapQuickStep)
        {
            pipelineState.vertexShader = FindShaderCacheEntry(0x99DC3F27E402700D)->guestShader;
            SanitizePipelineState(pipelineState);
            EnqueueGraphicsPipelineCompilation(pipelineState, args.tokenPair, "FxVelocityMapQuickStep");
        }
    }

    uint32_t defaultStr = args.instancing ? 0x820C8734 : 0x8202DDBC; // "instancing" for instancing, "default" for regular
    guest_stack_var<Hedgehog::Base::CStringSymbol> defaultSymbol(reinterpret_cast<const char*>(g_memory.Translate(defaultStr)));
    auto defaultFindResult = shaderList->m_PixelShaderPermutations.find(*defaultSymbol);
    if (defaultFindResult == shaderList->m_PixelShaderPermutations.end())
        return;

    uint32_t pixelShaderSubPermutationsToCompile = 0;
    if (constTexCoord) pixelShaderSubPermutationsToCompile |= 0x1;
    if (args.noGI) pixelShaderSubPermutationsToCompile |= 0x2;

    if ((defaultFindResult->second.m_SubPermutations.get() & (1 << pixelShaderSubPermutationsToCompile)) == 0) pixelShaderSubPermutationsToCompile &= ~0x1;
    if ((defaultFindResult->second.m_SubPermutations.get() & (1 << pixelShaderSubPermutationsToCompile)) == 0) pixelShaderSubPermutationsToCompile &= ~0x2;

    uint32_t noneStr = mesh.morphModel ? 0x820D72F0 : 0x8200D938; // "p" for morph, "none" for regular
    guest_stack_var<Hedgehog::Base::CStringSymbol> noneSymbol(reinterpret_cast<const char*>(g_memory.Translate(noneStr)));
    auto noneFindResult = defaultFindResult->second.m_VertexShaderPermutations.find(*noneSymbol);
    if (noneFindResult == defaultFindResult->second.m_VertexShaderPermutations.end())
        return;

    uint32_t vertexShaderSubPermutationsToCompile = 0;
    if (constTexCoord) vertexShaderSubPermutationsToCompile |= 0x1;

    if ((noneFindResult->second->m_SubPermutations.get() & (1 << vertexShaderSubPermutationsToCompile)) == 0)
        vertexShaderSubPermutationsToCompile &= ~0x1;

    auto vertexDeclaration = mesh.vertexDeclaration;
    bool instancing = args.instancing || isFur;

    if (instancing)
    {
        GuestVertexElement vertexElements[64];
        memcpy(vertexElements, mesh.vertexDeclaration->vertexElements.get(), (mesh.vertexDeclaration->vertexElementCount - 1) * sizeof(GuestVertexElement));

        if (args.instancing)
        {
            vertexElements[mesh.vertexDeclaration->vertexElementCount - 1] = { 1, 0, 0x2A23B9, 0, 5, 4 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount] = { 1, 12, 0x2C2159, 0, 5, 5 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount + 1] = { 1, 16, 0x2C2159, 0, 5, 6 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount + 2] = { 1, 20, 0x182886, 0, 10, 1 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount + 3] = { 2, 0, 0x2C82A1, 0, 0, 1 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount + 4] = D3DDECL_END();
        }
        else if (isFur)
        {
            vertexElements[mesh.vertexDeclaration->vertexElementCount - 1] = { 1, 0, 0x2C82A1, 0, 0, 1 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount] = { 2, 0, 0x2C83A4, 0, 0, 2 };
            vertexElements[mesh.vertexDeclaration->vertexElementCount + 1] = D3DDECL_END();
        }

        vertexDeclaration = CreateVertexDeclarationWithoutAddRef(vertexElements);
    }

    for (auto& [pixelShaderSubPermutations, pixelShader] : defaultFindResult->second.m_PixelShaders)
    {
        if (pixelShader.get() == nullptr || (pixelShaderSubPermutations & 0x3) != pixelShaderSubPermutationsToCompile)
            continue;

        for (auto& [vertexShaderSubPermutations, vertexShader] : noneFindResult->second->m_VertexShaders)
        {
            if (vertexShader.get() == nullptr || (vertexShaderSubPermutations & 0x1) != vertexShaderSubPermutationsToCompile)
                continue;

            PipelineState pipelineState{};
            pipelineState.vertexShader = reinterpret_cast<GuestShader*>(vertexShader->m_spCode->m_pD3DVertexShader.get());
            pipelineState.pixelShader = reinterpret_cast<GuestShader*>(pixelShader->m_spCode->m_pD3DPixelShader.get());
            pipelineState.vertexDeclaration = vertexDeclaration;
            pipelineState.instancing = instancing;
            pipelineState.zWriteEnable = !isSky && mesh.layer != MeshLayer::Transparent;
            pipelineState.srcBlend = RenderBlend::SRC_ALPHA;
            pipelineState.destBlend = mesh.material->m_Additive ? RenderBlend::ONE : RenderBlend::INV_SRC_ALPHA;
            pipelineState.cullMode = mesh.material->m_DoubleSided ? RenderCullMode::NONE : RenderCullMode::BACK;
            pipelineState.zFunc = RenderComparisonFunction::GREATER_EQUAL; // Reverse Z
            pipelineState.alphaBlendEnable = mesh.layer == MeshLayer::Transparent || mesh.layer == MeshLayer::Special;
            pipelineState.srcBlendAlpha = RenderBlend::SRC_ALPHA;
            pipelineState.destBlendAlpha = RenderBlend::INV_SRC_ALPHA;
            pipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
            pipelineState.vertexStrides[0] = mesh.vertexSize;

            if (args.instancing)
            {
                pipelineState.vertexStrides[1] = 24;
                pipelineState.vertexStrides[2] = 4;
            }
            else if (isFur)
            {
                pipelineState.vertexStrides[1] = 4;
                pipelineState.vertexStrides[2] = 4;
            }

            pipelineState.renderTargetFormat = RenderFormat::R16G16B16A16_FLOAT;
            pipelineState.depthStencilFormat = RenderFormat::D32_FLOAT;
            pipelineState.sampleCount = Config::AntiAliasing != EAntiAliasing::None ? int32_t(Config::AntiAliasing.Value) : 1;

            if (pipelineState.vertexDeclaration->hasR11G11B10Normal)
                pipelineState.specConstants |= SPEC_CONSTANT_R11G11B10_NORMAL;

            if (Config::GITextureFiltering == EGITextureFiltering::Bicubic)
                pipelineState.specConstants |= SPEC_CONSTANT_BICUBIC_GI_FILTER;

            if (mesh.layer == MeshLayer::PunchThrough)
            {
                if (Config::AntiAliasing != EAntiAliasing::None && Config::TransparencyAntiAliasing)
                {
                    pipelineState.enableAlphaToCoverage = true;
                    pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TO_COVERAGE;
                }
                else
                {
                    pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TEST;
                }
            }

            if (!isSky)
                pipelineState.specConstants |= SPEC_CONSTANT_REVERSE_Z;

            auto createGraphicsPipeline = [&](PipelineState& pipelineStateToCreate)
                {
                    SanitizePipelineState(pipelineStateToCreate);
                    EnqueueGraphicsPipelineCompilation(pipelineStateToCreate, args.tokenPair, shaderList->m_TypeAndName.c_str() + 3);
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
                    if (!mesh.morphModel)
                        EnqueueBonesVariantCompilation(pipelineStateToCreate, args.hasMoreThanOneBone, args.tokenPair, shaderList->m_TypeAndName.c_str() + 3);
#endif

                    // Morph models have 4 targets where unused targets default to the first vertex stream.
                    if (mesh.morphModel)
                    {
                        for (size_t i = 0; i < 5; i++)
                        {
                            for (size_t j = 0; j < 4; j++)
                                pipelineStateToCreate.vertexStrides[j + 1] = i > j ? mesh.morphTargetVertexSize : mesh.vertexSize;

                            SanitizePipelineState(pipelineStateToCreate);
                            EnqueueGraphicsPipelineCompilation(pipelineStateToCreate, args.tokenPair, shaderList->m_TypeAndName.c_str() + 3);
                        }
                    }
                };

            createGraphicsPipeline(pipelineState);

            // We cannot rely on this being accurate during loading as SceneEffect.prm.xml gets loaded a bit later.
            bool planarReflectionEnabled = *reinterpret_cast<bool*>(g_memory.Translate(0x832FA0D8));
            bool loading = *SWA::SGlobals::ms_IsLoading;
            bool compileNoMsaaPipeline = pipelineState.sampleCount != 1 && (loading || planarReflectionEnabled);

            auto noMsaaPipeline = pipelineState;
            noMsaaPipeline.sampleCount = 1;
            noMsaaPipeline.enableAlphaToCoverage = false;

            if ((noMsaaPipeline.specConstants & SPEC_CONSTANT_ALPHA_TO_COVERAGE) != 0)
            {
                noMsaaPipeline.specConstants &= ~SPEC_CONSTANT_ALPHA_TO_COVERAGE;
                noMsaaPipeline.specConstants |= SPEC_CONSTANT_ALPHA_TEST;
            }

            if (compileNoMsaaPipeline)
            {
                // Planar reflections don't use MSAA.
                createGraphicsPipeline(noMsaaPipeline);
            }

            if (args.objectIcon) 
            {
                // Object icons get rendered to a SDR buffer without MSAA.
                auto iconPipelineState = noMsaaPipeline;
                iconPipelineState.renderTargetFormat = RenderFormat::R8G8B8A8_UNORM;
                createGraphicsPipeline(iconPipelineState);
            }

            if (isSonicMouth)
            {
                // Sonic's mouth switches between "SonicSkin_dspf[b]" or "SonicSkinNodeInvX_dspf[b]" depending on the view angle.
                auto mouthPipelineState = pipelineState;
                mouthPipelineState.vertexShader = FindShaderCacheEntry(0x689AA3140AB9EBAA)->guestShader;
                createGraphicsPipeline(mouthPipelineState);

                if (compileNoMsaaPipeline)
                {
                    auto noMsaaMouthPipelineState = noMsaaPipeline;
                    noMsaaMouthPipelineState.vertexShader = mouthPipelineState.vertexShader;
                    createGraphicsPipeline(noMsaaMouthPipelineState);
                }
            }
        }
    }
}

static void CompileMeshPipeline(Hedgehog::Mirage::CMeshData* mesh, MeshLayer layer, CompilationArgs& args)
{
    CompileMeshPipeline(Mesh
        {
            mesh->m_VertexSize,
            0,
            reinterpret_cast<GuestVertexDeclaration*>(mesh->m_VertexDeclarationPtr.m_pD3DVertexDeclaration.get()),
            mesh->m_spMaterial.get(),
            layer,
            false
        }, args);
}

static void CompileMeshPipeline(Hedgehog::Mirage::CMorphModelData* morphModel, Hedgehog::Mirage::CMeshIndexData* mesh, MeshLayer layer, CompilationArgs& args)
{
    CompileMeshPipeline(Mesh
        {
            morphModel->m_VertexSize,
            morphModel->m_MorphTargetVertexSize,
            reinterpret_cast<GuestVertexDeclaration*>(morphModel->m_VertexDeclarationPtr.m_pD3DVertexDeclaration.get()),
            mesh->m_spMaterial.get(),
            layer,
            true
        }, args);
}

template<typename T>
static void CompileMeshPipelines(const T& modelData, CompilationArgs& args)
{
    for (auto& meshGroup : modelData.m_NodeGroupModels)
    {
        for (auto& mesh : meshGroup->m_OpaqueMeshes)
        {
            CompileMeshPipeline(mesh.get(), MeshLayer::Opaque, args);

            if (args.noGI) // For models that can be shown transparent (eg. medals)
                CompileMeshPipeline(mesh.get(), MeshLayer::Transparent, args);
        }

        for (auto& mesh : meshGroup->m_TransparentMeshes)
            CompileMeshPipeline(mesh.get(), MeshLayer::Transparent, args);

        for (auto& mesh : meshGroup->m_PunchThroughMeshes)
            CompileMeshPipeline(mesh.get(), MeshLayer::PunchThrough, args);

        for (auto& specialMeshGroup : meshGroup->m_SpecialMeshGroups)
        {
            for (auto& mesh : specialMeshGroup)
                CompileMeshPipeline(mesh.get(), MeshLayer::Special, args); // TODO: Are there layer types other than water in this game??
        }
    }

    for (auto& mesh : modelData.m_OpaqueMeshes)
    {
        CompileMeshPipeline(mesh.get(), MeshLayer::Opaque, args);

        if (args.noGI)
            CompileMeshPipeline(mesh.get(), MeshLayer::Transparent, args);
    }

    for (auto& mesh : modelData.m_TransparentMeshes)
        CompileMeshPipeline(mesh.get(), MeshLayer::Transparent, args);

    for (auto& mesh : modelData.m_PunchThroughMeshes)
        CompileMeshPipeline(mesh.get(), MeshLayer::PunchThrough, args);

    if constexpr (std::is_same_v<T, Hedgehog::Mirage::CModelData>)
    {
        for (auto& morphModel : modelData.m_MorphModels)
        {
            for (auto& mesh : morphModel->m_OpaqueMeshList)
                CompileMeshPipeline(morphModel.get(), mesh.get(), MeshLayer::Opaque, args);

            for (auto& mesh : morphModel->m_TransparentMeshList)
                CompileMeshPipeline(morphModel.get(), mesh.get(), MeshLayer::Transparent, args);

            for (auto& mesh : morphModel->m_PunchThroughMeshList)
                CompileMeshPipeline(morphModel.get(), mesh.get(), MeshLayer::PunchThrough, args);
        }
    }
}

static void CompileParticleMaterialPipeline(const Hedgehog::Sparkle::CParticleMaterial& material, PipelineTaskTokenPair& tokenPair)
{
    auto& shaderList = material.m_spShaderListData;
    if (shaderList.get() == nullptr)
        return;

    guest_stack_var<Hedgehog::Base::CStringSymbol> defaultSymbol(reinterpret_cast<const char*>(g_memory.Translate(0x8202DDBC)));
    auto defaultFindResult = shaderList->m_PixelShaderPermutations.find(*defaultSymbol);
    if (defaultFindResult == shaderList->m_PixelShaderPermutations.end())
        return;

    guest_stack_var<Hedgehog::Base::CStringSymbol> noneSymbol(reinterpret_cast<const char*>(g_memory.Translate(0x8200D938)));
    auto noneFindResult = defaultFindResult->second.m_VertexShaderPermutations.find(*noneSymbol);
    if (noneFindResult == defaultFindResult->second.m_VertexShaderPermutations.end())
        return;

    // All the particle models in the game come with the unoptimized format, so we can assume it.
    uint8_t unoptimizedVertexElements[144] = 
    {
        0x00, 0x00, 0x00, 0x00, 0x00, 0x2A, 0x23, 0xB9, 0x00, 0x00, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x0C, 0x00, 0x2A, 0x23, 0xB9, 0x00, 0x03, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x18, 0x00, 0x2A, 0x23, 0xB9, 0x00, 0x06, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x24, 0x00, 0x2A, 0x23, 0xB9, 0x00, 0x07, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x30, 0x00, 0x2C, 0x23, 0xA5, 0x00, 0x05, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x38, 0x00, 0x2C, 0x23, 0xA5, 0x00, 0x05, 0x01, 0x00,
        0x00, 0x00, 0x00, 0x40, 0x00, 0x2C, 0x23, 0xA5, 0x00, 0x05, 0x02, 0x00,
        0x00, 0x00, 0x00, 0x48, 0x00, 0x2C, 0x23, 0xA5, 0x00, 0x05, 0x03, 0x00,
        0x00, 0x00, 0x00, 0x50, 0x00, 0x1A, 0x23, 0xA6, 0x00, 0x0A, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x60, 0x00, 0x1A, 0x23, 0x86, 0x00, 0x02, 0x00, 0x00,
        0x00, 0x00, 0x00, 0x64, 0x00, 0x1A, 0x20, 0x86, 0x00, 0x01, 0x00, 0x00,
        0x00, 0xFF, 0x00, 0x00, 0xFF, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00, 0x00
    };

    auto unoptimizedVertexDeclaration = CreateVertexDeclarationWithoutAddRef(reinterpret_cast<GuestVertexElement*>(unoptimizedVertexElements));
    auto sparkleVertexDeclaration = CreateVertexDeclarationWithoutAddRef(reinterpret_cast<GuestVertexElement*>(g_memory.Translate(0x8211F540)));

    bool isMeshShader = strstr(shaderList->m_TypeAndName.c_str(), "Mesh") != nullptr;

    PipelineState pipelineState{};
    pipelineState.vertexShader = reinterpret_cast<GuestShader*>(noneFindResult->second->m_VertexShaders.begin()->second->m_spCode->m_pD3DVertexShader.get());
    pipelineState.pixelShader = reinterpret_cast<GuestShader*>(defaultFindResult->second.m_PixelShaders.begin()->second->m_spCode->m_pD3DPixelShader.get());
    pipelineState.vertexDeclaration = isMeshShader ? unoptimizedVertexDeclaration : sparkleVertexDeclaration;
    pipelineState.zWriteEnable = false;
    pipelineState.zFunc = RenderComparisonFunction::GREATER_EQUAL;
    pipelineState.alphaBlendEnable = true;
    pipelineState.srcBlendAlpha = RenderBlend::SRC_ALPHA;
    pipelineState.destBlendAlpha = RenderBlend::INV_SRC_ALPHA;
    pipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
    pipelineState.vertexStrides[0] = isMeshShader ? 104 : 28;
    pipelineState.depthStencilFormat = RenderFormat::D32_FLOAT;
    pipelineState.specConstants = SPEC_CONSTANT_REVERSE_Z;

    if (pipelineState.vertexDeclaration->hasR11G11B10Normal)
        pipelineState.specConstants |= SPEC_CONSTANT_R11G11B10_NORMAL;

    switch (material.m_BlendMode.get())
    {
    case Hedgehog::Sparkle::CParticleMaterial::eBlendMode_Zero:
        pipelineState.srcBlend = RenderBlend::ZERO;
        pipelineState.destBlend = RenderBlend::ZERO;
        break;
    case Hedgehog::Sparkle::CParticleMaterial::eBlendMode_Typical:
        pipelineState.srcBlend = RenderBlend::SRC_ALPHA;
        pipelineState.destBlend = RenderBlend::INV_SRC_ALPHA;
        break;
    case Hedgehog::Sparkle::CParticleMaterial::eBlendMode_Add:
        pipelineState.srcBlend = RenderBlend::SRC_ALPHA;
        pipelineState.destBlend = RenderBlend::ONE;
        break;
    default:
        pipelineState.srcBlend = RenderBlend::ONE;
        pipelineState.destBlend = RenderBlend::ONE;
        break;
    }

    auto createGraphicsPipeline = [&](PipelineState& pipelineStateToCreate)
        {
            SanitizePipelineState(pipelineStateToCreate);
            EnqueueGraphicsPipelineCompilation(pipelineStateToCreate, tokenPair, shaderList->m_TypeAndName.c_str() + 3);
        };

    // Mesh particles can use both cull modes. Quad particles are only NONE.
    RenderCullMode cullModes[] = { RenderCullMode::NONE, RenderCullMode::BACK };
    uint32_t cullModeCount = isMeshShader ? std::size(cullModes) : 1;
    RenderFormat renderTargetFormats[] = { RenderFormat::R16G16B16A16_FLOAT, RenderFormat::R8G8B8A8_UNORM };

    for (size_t i = 0; i < cullModeCount; i++)
    {
        pipelineState.cullMode = cullModes[i];

        for (auto renderTargetFormat : renderTargetFormats)
        {
            pipelineState.renderTargetFormat = renderTargetFormat;

            if (renderTargetFormat == RenderFormat::R16G16B16A16_FLOAT)
                pipelineState.sampleCount = Config::AntiAliasing != EAntiAliasing::None ? int32_t(Config::AntiAliasing.Value) : 1;
            else
                pipelineState.sampleCount = 1;

            createGraphicsPipeline(pipelineState);

            // Always compile no MSAA variant for particles, as the planar
            // reflection variable isn't reliable at this time of compilation.
            bool compileNoMsaaPipeline = pipelineState.sampleCount != 1;

            auto noMsaaPipelineState = pipelineState;
            noMsaaPipelineState.sampleCount = 1;

            if (compileNoMsaaPipeline)
                createGraphicsPipeline(noMsaaPipelineState);

            if (!isMeshShader)
            {
                // Previous compilation was for locus particles. This one will be for quads.
                auto quadPipelineState = pipelineState;
                quadPipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
                createGraphicsPipeline(quadPipelineState);

                if (compileNoMsaaPipeline)
                {
                    auto noMsaaQuadPipelineState = noMsaaPipelineState;
                    noMsaaQuadPipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
                    createGraphicsPipeline(noMsaaQuadPipelineState);
                }
            }
        }
    }
}

static std::thread::id g_mainThreadId = std::this_thread::get_id();

// SWA::CGameModeStage::ExitLoading
PPC_FUNC_IMPL(__imp__sub_825369A0);
PPC_FUNC(sub_825369A0)
{
    assert(std::this_thread::get_id() == g_mainThreadId);

    // Wait for pipeline compilations to finish.
    uint32_t value;
    while ((value = g_compilingPipelineTaskCount.load()) != 0)
    {
        // Pump SDL events to prevent the OS
        // from thinking the process is unresponsive.
#if !defined(__SWITCH__)
        SDL_PumpEvents();
        SDL_FlushEvents(SDL_FIRSTEVENT, SDL_LASTEVENT);
#endif

        g_compilingPipelineTaskCount.wait(value);
    }

    __imp__sub_825369A0(ctx, base);
}

// CModelData::CheckMadeAll
PPC_FUNC_IMPL(__imp__sub_82E2EFB0);
PPC_FUNC(sub_82E2EFB0)
{   
    if (reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32)->m_Flags & eDatabaseDataFlags_CompilingPipelines)
    {
        ctx.r3.u64 = 0;
    }
    else
    {
        __imp__sub_82E2EFB0(ctx, base);
    }
}

// CTerrainModelData::CheckMadeAll
PPC_FUNC_IMPL(__imp__sub_82E243D8);
PPC_FUNC(sub_82E243D8)
{   
    if (reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32)->m_Flags & eDatabaseDataFlags_CompilingPipelines)
    {
        ctx.r3.u64 = 0;
    }
    else
    {
        __imp__sub_82E243D8(ctx, base);
    }
}

// CParticleMaterial::CheckMadeAll
PPC_FUNC_IMPL(__imp__sub_82E87598);
PPC_FUNC(sub_82E87598)
{   
    if (reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32)->m_Flags & eDatabaseDataFlags_CompilingPipelines)
    {
        ctx.r3.u64 = 0;
    }
    else
    {
        __imp__sub_82E87598(ctx, base);
    }
}

void GetDatabaseDataMidAsmHook(PPCRegister& r1, PPCRegister& r4)
{
    auto& databaseData = *reinterpret_cast<boost::shared_ptr<Hedgehog::Database::CDatabaseData>*>(
        g_memory.Translate(r1.u32 + 0x58));

    if (!databaseData->IsMadeOne() && r4.u32 != NULL)
    {
        if (databaseData->m_pVftable.ptr == MODEL_DATA_VFTABLE)
        {
            // Ignore particle models, the materials they point at don't actually
            // get used and give the threads unnecessary work.
            bool isParticleModel = *reinterpret_cast<be<uint32_t>*>(g_memory.Translate(r4.u32 + 4)) != 5 &&
                strncmp(databaseData->m_TypeAndName.c_str() + 2, "eff_", 4) == 0;

            if (isParticleModel)
                return;

            // Adabat water is broken in original game, which they tried to fix by partially including the files in the update,
            // which then finally fixed for real in the DLC. This confuses the async PSO compiler and causes a hang if the DLC is missing.
            // We'll just ignore it.
            bool isAdabatWater = strcmp(databaseData->m_TypeAndName.c_str() + 2, "evl_sea_obj_st_waterCircle") == 0;
            if (isAdabatWater)
                return;
        }

        databaseData->m_Flags |= eDatabaseDataFlags_CompilingPipelines;
        EnqueuePipelineTask(PipelineTaskType::DatabaseData, databaseData);
    }
}

static bool CheckMadeAll(Hedgehog::Mirage::CMeshData* meshData)
{
    if (!meshData->IsMadeOne())
        return false;

    if (meshData->m_spMaterial.get() != nullptr)
    {
        if (!meshData->m_spMaterial->IsMadeOne())
            return false;

        if (meshData->m_spMaterial->m_spTexsetData.get() != nullptr)
        {
            if (!meshData->m_spMaterial->m_spTexsetData->IsMadeOne())
                return false;

            for (auto& texture : meshData->m_spMaterial->m_spTexsetData->m_TextureList)
            {
                if (!texture->IsMadeOne())
                    return false;
            }
        }
    }

    return true;
}

template<typename T>
static bool CheckMadeAll(const T& modelData)
{
    if (!modelData.IsMadeOne())
        return false;

    for (auto& meshGroup : modelData.m_NodeGroupModels)
    {
        for (auto& mesh : meshGroup->m_OpaqueMeshes)
        {
            if (!CheckMadeAll(mesh.get()))
                return false;
        }     

        for (auto& mesh : meshGroup->m_TransparentMeshes)
        {
            if (!CheckMadeAll(mesh.get()))
                return false;
        }    

        for (auto& mesh : meshGroup->m_PunchThroughMeshes)
        {
            if (!CheckMadeAll(mesh.get()))
                return false;
        }

        for (auto& specialMeshGroup : meshGroup->m_SpecialMeshGroups)
        {
            for (auto& mesh : specialMeshGroup)
            {
                if (!CheckMadeAll(mesh.get()))
                    return false;
            }
        }
    }

    for (auto& mesh : modelData.m_OpaqueMeshes)
    {
        if (!CheckMadeAll(mesh.get()))
            return false;
    }

    for (auto& mesh : modelData.m_TransparentMeshes)
    {
        if (!CheckMadeAll(mesh.get()))
            return false;
    }

    for (auto& mesh : modelData.m_PunchThroughMeshes)
    {
        if (!CheckMadeAll(mesh.get()))
            return false;
    }

    return true;
}

static void PipelineTaskConsumerThread()
{
#ifdef _WIN32
    SetThreadPriority(GetCurrentThread(), THREAD_PRIORITY_IDLE);
    GuestThread::SetThreadName(GetCurrentThreadId(), "Pipeline Task Consumer Thread");
#elif defined(__SWITCH__)
    svcSetThreadPriority(threadGetCurHandle(), 0x3B);
#endif

    std::vector<PipelineTask> localPipelineTaskQueue;
    std::unique_ptr<GuestThreadContext> ctx;
#if defined(__SWITCH__)
    bool coreApplied = false;
#endif

    while (true)
    {
        // Wait for tasks to arrive.
        uint32_t pendingPipelineTaskCount;
        while ((pendingPipelineTaskCount = g_pendingPipelineTaskCount.load()) == 0)
            g_pendingPipelineTaskCount.wait(pendingPipelineTaskCount);

        if (ctx == nullptr)
            ctx = std::make_unique<GuestThreadContext>(0);

#if defined(__SWITCH__)
        if (!coreApplied && g_hostThreadCoresReady.load(std::memory_order_acquire))
        {
            coreApplied = true;
            SetHostThreadCore(2);
        }
#endif

        {
            std::lock_guard lock(g_pipelineTaskMutex);
            localPipelineTaskQueue.insert(localPipelineTaskQueue.end(), g_pipelineTaskQueue.begin(), g_pipelineTaskQueue.end());
            g_pipelineTaskQueue.clear();
        }

        bool allHandled = true;

        for (auto& [type, databaseData] : localPipelineTaskQueue)
        {
            switch (type)
            {
            case PipelineTaskType::DatabaseData:
            {
                bool ready = false;

                if (databaseData->m_pVftable.ptr == MODEL_DATA_VFTABLE)
                    ready = CheckMadeAll(*reinterpret_cast<Hedgehog::Mirage::CModelData*>(databaseData.get()));
                else
                    ready = databaseData->IsMadeOne();

                if (ready || databaseData.unique())
                {
                    if (databaseData->m_pVftable.ptr == TERRAIN_MODEL_DATA_VFTABLE)
                    {
                        CompilationArgs args{};
                        args.tokenPair.token.type = type;
                        args.tokenPair.token.databaseData = databaseData;
                        args.instancing = strncmp(databaseData->m_TypeAndName.c_str() + 3, "ins", 3) == 0;
                        CompileMeshPipelines(*reinterpret_cast<Hedgehog::Mirage::CTerrainModelData*>(databaseData.get()), args);
                    }
                    else if (databaseData->m_pVftable.ptr == PARTICLE_MATERIAL_VFTABLE)
                    {
                        PipelineTaskTokenPair tokenPair;
                        tokenPair.token.type = type;
                        tokenPair.token.databaseData = databaseData;
                        CompileParticleMaterialPipeline(*reinterpret_cast<Hedgehog::Sparkle::CParticleMaterial*>(databaseData.get()), tokenPair);
                    }
                    else
                    {
                        assert(databaseData->m_pVftable.ptr == MODEL_DATA_VFTABLE);

                        auto modelData = reinterpret_cast<Hedgehog::Mirage::CModelData*>(databaseData.get());

                        CompilationArgs args{};
                        args.tokenPair.token.type = type;
                        args.tokenPair.token.databaseData = databaseData;
                        args.noGI = true;
                        args.hasMoreThanOneBone = modelData->m_NodeNum > 1;
                        args.velocityMapQuickStep = strcmp(databaseData->m_TypeAndName.c_str() + 2, "SonicRoot") == 0;

                        // Check for the on screen items, eg. rings going to HUD.
                        auto items = reinterpret_cast<xpointer<const char>*>(g_memory.Translate(0x832A8DD0));
                        for (size_t i = 0; i < 50; i++)
                        {
                            if (strcmp(databaseData->m_TypeAndName.c_str() + 2, (*items).get()) == 0)
                            {
                                args.objectIcon = true;
                                break;
                            }
                            items += 7;
                        }

                        CompileMeshPipelines(*modelData, args);
                    }

                    type = PipelineTaskType::Null;
                    databaseData = nullptr;

                    --g_pendingPipelineTaskCount;
                }
                else
                {
                    allHandled = false;
                }

                break;
            }

            case PipelineTaskType::PrecompilePipelines:
            {
                // Deliberately leaving the type null to account for the enqueue
                // call not incrementing the compiling pipeline task counter.
                PipelineTaskTokenPair tokenPair;

                for (auto vertexElements : g_vertexDeclarationCache)
                    CreateVertexDeclarationWithoutAddRef(reinterpret_cast<GuestVertexElement*>(vertexElements));

                for (auto pipelineState : g_pipelineStateCache)
                {
                    // The hashes were reinterpret casted to pointers in the cache.
                    pipelineState.vertexShader = FindShaderCacheEntry(reinterpret_cast<XXH64_hash_t>(pipelineState.vertexShader))->guestShader;

                    if (pipelineState.pixelShader != nullptr)
                        pipelineState.pixelShader = FindShaderCacheEntry(reinterpret_cast<XXH64_hash_t>(pipelineState.pixelShader))->guestShader;

                    {
                        std::lock_guard lock(g_vertexDeclarationMutex);
                        pipelineState.vertexDeclaration = g_vertexDeclarations[reinterpret_cast<XXH64_hash_t>(pipelineState.vertexDeclaration)];
                    }

                    if (!g_capabilities.triangleFan && pipelineState.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_FAN)
                        pipelineState.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;

                    // Zero out depth bias for deko3d, we only store common values for D3D12.
                    if (g_capabilities.dynamicDepthBias && g_deko3d)
                    {
                        pipelineState.depthBias = 0;
                        pipelineState.slopeScaledDepthBias = 0.0f;
                    }

                    if (Config::GITextureFiltering == EGITextureFiltering::Bicubic)
                        pipelineState.specConstants |= SPEC_CONSTANT_BICUBIC_GI_FILTER;

                    auto createGraphicsPipeline = [&](PipelineState& pipelineStateToCreate, const char* name)
                        {
                            SanitizePipelineState(pipelineStateToCreate);
                            EnqueueGraphicsPipelineCompilation(pipelineStateToCreate, tokenPair, name, true);
                        };

                    // Compile both MSAA and non MSAA variants to work with reflection maps. The render formats are an assumption but it should hold true.
                    if (Config::AntiAliasing != EAntiAliasing::None &&
                        pipelineState.renderTargetFormat == RenderFormat::R16G16B16A16_FLOAT && 
                        pipelineState.depthStencilFormat == RenderFormat::D32_FLOAT)
                    {
                        auto msaaPipelineState = pipelineState;
                        msaaPipelineState.sampleCount = int32_t(Config::AntiAliasing.Value);

                        if (Config::TransparencyAntiAliasing && (msaaPipelineState.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0)
                        {
                            msaaPipelineState.enableAlphaToCoverage = true;
                            msaaPipelineState.specConstants &= ~SPEC_CONSTANT_ALPHA_TEST;
                            msaaPipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TO_COVERAGE;
                        }

                        createGraphicsPipeline(msaaPipelineState, "Precompiled Pipeline MSAA");
                    }

                    if (pipelineState.pixelShader != nullptr &&
                        pipelineState.pixelShader->shaderCacheEntry != nullptr)
                    {
                        XXH64_hash_t hash = pipelineState.pixelShader->shaderCacheEntry->hash;

                        // Compile the custom gaussian blur shaders that we pass to the game.
                        if (hash == 0x4294510C775F4EE8)
                        {
                            for (auto& shader : g_gaussianBlurShaders)
                            {
                                auto newPipelineState = pipelineState;
                                newPipelineState.pixelShader = shader.get();
                                createGraphicsPipeline(newPipelineState, "Precompiled Gaussian Blur Pipeline");
                            }
                        }
                        // Compile enhanced motion blur shader.
                        else if (hash == 0x6B9732B4CD7E7740)
                        {
                            auto newPipelineState = pipelineState;
                            newPipelineState.pixelShader = g_enhancedMotionBlurShader.get();
                            createGraphicsPipeline(newPipelineState, "Precompiled Enhanced Motion Blur Pipeline");
                        }
#if defined(__SWITCH__)
                        for (const auto& post : g_postShaders)
                        {
                            for (const auto& own : post.shader)
                            {
                                if (post.hash != hash || own == nullptr)
                                    continue;
                                auto newPipelineState = pipelineState;
                                newPipelineState.pixelShader = own.get();
                                createGraphicsPipeline(newPipelineState, "Precompiled Post Pipeline");
                            }
                        }
#endif
                    }
                
                    createGraphicsPipeline(pipelineState, "Precompiled Pipeline");

                    // Compile the CSD filter shader that we pass to the game when point filtering is used.
                    if (pipelineState.pixelShader == g_csdShader)
                    {
                        pipelineState.pixelShader = g_csdFilterShader.get();
                        createGraphicsPipeline(pipelineState, "Precompiled CSD Filter Pipeline");
                    }
                }

                type = PipelineTaskType::Null;
                --g_pendingPipelineTaskCount;

                break;
            }

            case PipelineTaskType::RecompilePipelines:
            {
                PipelineTaskTokenPair tokenPair;
                tokenPair.token.type = type;

                auto asyncPipelines = g_asyncPipelineStates.values();

                for (auto& [hash, pipelineState] : asyncPipelines)
                {
                    bool alphaTest = (pipelineState.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0;
                    bool msaa = pipelineState.sampleCount != 1 || (pipelineState.renderTargetFormat == RenderFormat::R16G16B16A16_FLOAT && pipelineState.depthStencilFormat == RenderFormat::D32_FLOAT);

                    pipelineState.sampleCount = 1;
                    pipelineState.enableAlphaToCoverage = false;
                    pipelineState.specConstants &= ~(SPEC_CONSTANT_BICUBIC_GI_FILTER | SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE);

                    if (msaa && Config::AntiAliasing != EAntiAliasing::None)
                    {
                        pipelineState.sampleCount = int32_t(Config::AntiAliasing.Value);

                        if (alphaTest)
                        {
                            if (Config::TransparencyAntiAliasing)
                            {
                                pipelineState.enableAlphaToCoverage = true;
                                pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TO_COVERAGE;
                            }
                            else
                            {
                                pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TEST;
                            }
                        }
                    }
                    else if (alphaTest)
                    {
                        pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TEST;
                    }

                    if (Config::GITextureFiltering == EGITextureFiltering::Bicubic)
                        pipelineState.specConstants |= SPEC_CONSTANT_BICUBIC_GI_FILTER;

                    SanitizePipelineState(pipelineState);
                    EnqueueGraphicsPipelineCompilation(pipelineState, tokenPair, "Recompiled Pipeline State");
                }

                type = PipelineTaskType::Null;
                --g_pendingPipelineTaskCount;

                break;
            }
            }
        }

        if (allHandled)
            localPipelineTaskQueue.clear();

#if defined(__SWITCH__)
        // Retry throttle while resources finish loading; a yield spin here
        // burns a shared core for the whole loading screen.
        if (!allHandled)
            svcSleepThread(500000);
#else
        std::this_thread::yield();
#endif
    }
}

static std::thread g_pipelineTaskConsumerThread(PipelineTaskConsumerThread);

#ifdef ASYNC_PSO_DEBUG

PPC_FUNC_IMPL(__imp__sub_82E33330);
PPC_FUNC(sub_82E33330)
{
    auto vertexShaderCode = reinterpret_cast<Hedgehog::Mirage::CVertexShaderCodeData*>(g_memory.Translate(ctx.r4.u32));
    __imp__sub_82E33330(ctx, base);
    reinterpret_cast<GuestShader*>(vertexShaderCode->m_pD3DVertexShader.get())->name = vertexShaderCode->m_TypeAndName.c_str() + 3;
}

PPC_FUNC_IMPL(__imp__sub_82E328D8);
PPC_FUNC(sub_82E328D8)
{
    auto pixelShaderCode = reinterpret_cast<Hedgehog::Mirage::CPixelShaderCodeData*>(g_memory.Translate(ctx.r4.u32));
    __imp__sub_82E328D8(ctx, base);
    reinterpret_cast<GuestShader*>(pixelShaderCode->m_pD3DPixelShader.get())->name = pixelShaderCode->m_TypeAndName.c_str() + 2;
}

#endif

#ifdef PSO_CACHING
class SDLEventListenerForPSOCaching : public SDLEventListener
{
public:
    bool OnSDLEvent(SDL_Event* event) override 
    {
        if (event->type != SDL_QUIT)
            return false;

        std::lock_guard lock(g_pipelineCacheMutex);
        if (g_pipelineStatesToCache.empty())
            return false;

        FILE* f = fopen("send_this_file_to_skyth.txt", "ab");
        if (f != nullptr)
        {
            ankerl::unordered_dense::set<GuestVertexDeclaration*> vertexDeclarations;
            xxHashMap<PipelineState> pipelineStatesToCache;

            for (auto& [hash, pipelineState] : g_pipelineStatesToCache)
            {
                if (pipelineState.vertexShader->shaderCacheEntry == nullptr ||
                    (pipelineState.pixelShader != nullptr && pipelineState.pixelShader->shaderCacheEntry == nullptr))
                {
                    continue;
                }

                vertexDeclarations.emplace(pipelineState.vertexDeclaration);

                // Mask out the config options.
                pipelineState.sampleCount = 1;
                pipelineState.enableAlphaToCoverage = false;

                pipelineState.specConstants &= ~SPEC_CONSTANT_BICUBIC_GI_FILTER;
                if ((pipelineState.specConstants & SPEC_CONSTANT_ALPHA_TO_COVERAGE) != 0)
                {
                    pipelineState.specConstants &= ~SPEC_CONSTANT_ALPHA_TO_COVERAGE;
                    pipelineState.specConstants |= SPEC_CONSTANT_ALPHA_TEST;
                }

                pipelineStatesToCache.emplace(XXH3_64bits(&pipelineState, sizeof(pipelineState)), pipelineState);
            }

            for (auto vertexDeclaration : vertexDeclarations)
            {
                fmt::print(f, "static uint8_t g_vertexElements_{:016X}[] = {{", vertexDeclaration->hash);

                auto bytes = reinterpret_cast<uint8_t*>(vertexDeclaration->vertexElements.get());
                for (size_t i = 0; i < vertexDeclaration->vertexElementCount * sizeof(GuestVertexElement); i++)
                    fmt::print(f, "0x{:X},", bytes[i]);

                fmt::println(f, "}};");
            }

            for (auto& [pipelineHash, pipelineState] : pipelineStatesToCache)
            {
                fmt::println(f, "{{ "
                    "reinterpret_cast<GuestShader*>(0x{:X}),"
                    "reinterpret_cast<GuestShader*>(0x{:X}),"
                    "reinterpret_cast<GuestVertexDeclaration*>(0x{:X}),"
                    "{},"
                    "{},"
                    "{},"
                    "RenderBlend::{},"
                    "RenderBlend::{},"
                    "RenderCullMode::{},"
                    "RenderComparisonFunction::{},"
                    "{},"
                    "RenderBlendOperation::{},"
                    "{},"
                    "{},"
                    "RenderBlend::{},"
                    "RenderBlend::{},"
                    "RenderBlendOperation::{},"
                    "0x{:X},"
                    "RenderPrimitiveTopology::{},"
                    "{{ {},{},{},{},{},{},{},{},{},{},{},{},{},{},{},{} }},"
                    "RenderFormat::{},"
                    "RenderFormat::{},"
                    "{},"
                    "{},"
                    "0x{:X} }},",
                    pipelineState.vertexShader->shaderCacheEntry->hash,
                    pipelineState.pixelShader != nullptr ? pipelineState.pixelShader->shaderCacheEntry->hash : 0,
                    pipelineState.vertexDeclaration->hash,
                    pipelineState.instancing,
                    pipelineState.zEnable,
                    pipelineState.zWriteEnable,
                    magic_enum::enum_name(pipelineState.srcBlend),
                    magic_enum::enum_name(pipelineState.destBlend),
                    magic_enum::enum_name(pipelineState.cullMode),
                    magic_enum::enum_name(pipelineState.zFunc),
                    pipelineState.alphaBlendEnable,
                    magic_enum::enum_name(pipelineState.blendOp),
                    pipelineState.slopeScaledDepthBias,
                    pipelineState.depthBias,
                    magic_enum::enum_name(pipelineState.srcBlendAlpha),
                    magic_enum::enum_name(pipelineState.destBlendAlpha),
                    magic_enum::enum_name(pipelineState.blendOpAlpha),
                    pipelineState.colorWriteEnable,
                    magic_enum::enum_name(pipelineState.primitiveTopology),
                    pipelineState.vertexStrides[0],
                    pipelineState.vertexStrides[1],
                    pipelineState.vertexStrides[2],
                    pipelineState.vertexStrides[3],
                    pipelineState.vertexStrides[4],
                    pipelineState.vertexStrides[5],
                    pipelineState.vertexStrides[6],
                    pipelineState.vertexStrides[7],
                    pipelineState.vertexStrides[8],
                    pipelineState.vertexStrides[9],
                    pipelineState.vertexStrides[10],
                    pipelineState.vertexStrides[11],
                    pipelineState.vertexStrides[12],
                    pipelineState.vertexStrides[13],
                    pipelineState.vertexStrides[14],
                    pipelineState.vertexStrides[15],
                    magic_enum::enum_name(pipelineState.renderTargetFormat),
                    magic_enum::enum_name(pipelineState.depthStencilFormat),
                    pipelineState.sampleCount,
                    pipelineState.enableAlphaToCoverage,
                    pipelineState.specConstants);
            }

            fclose(f);
        }

        return false;
    }
};
SDLEventListenerForPSOCaching g_sdlEventListenerForPSOCaching;
#endif

void VideoConfigValueChangedCallback(IConfigDef* config)
{
#if defined(__SWITCH__)
    // SwitchPresentWithoutRecordWait: the render thread may still be recording the previous frame, which reads the
    // viewport and these settings.
    if (g_presentWithoutRecordWait)
        WaitForPresentTail(false);

    if (config == &Config::SwitchSceneScale)
        SetSceneScale(Config::SwitchSceneScale);
#endif
    // Config options that require internal resolution resize
    g_needsResize |=
        config == &Config::AspectRatio ||
        config == &Config::ResolutionScale ||
        config == &Config::AntiAliasing ||
        config == &Config::ShadowResolution;

    if (g_needsResize)
        Video::ComputeViewportDimensions();
        
    // Config options that require pipeline recompilation
    bool shouldRecompile =
        config == &Config::AntiAliasing ||
        config == &Config::TransparencyAntiAliasing ||
        config == &Config::GITextureFiltering;

    if (shouldRecompile)
        EnqueuePipelineTask(PipelineTaskType::RecompilePipelines, {});
}

// SWA::CCsdTexListMirage::SetFilter
PPC_FUNC_IMPL(__imp__sub_825E4300);
PPC_FUNC(sub_825E4300)
{
    g_csdFilterState = ctx.r5.u32 == 0 ? CsdFilterState::On : CsdFilterState::Off;
    ctx.r5.u32 = 1;
    __imp__sub_825E4300(ctx, base);
}

// SWA::CCsdPlatformMirage::EndScene
PPC_FUNC_IMPL(__imp__sub_825E2F78);
PPC_FUNC(sub_825E2F78)
{
    g_csdFilterState = CsdFilterState::Unknown;
    __imp__sub_825E2F78(ctx, base);
}

// Game shares surfaces with identical descriptions. We don't want to share shadow maps,
// so we can set its format to a depth format that still resolves to the same type in recomp,
// but manages to keep the surfaces actually separated in guest code.
void FxShadowMapInitMidAsmHook(PPCRegister& r11)
{
    uint8_t* base = g_memory.base;

    uint32_t surface = PPC_LOAD_U32(PPC_LOAD_U32(PPC_LOAD_U32(r11.u32 + 0x24) + 0x4));
    PPC_STORE_U32(surface + 0x20, D3DFMT_D24FS8);
}

// Re-render objects in the terrain shadow map instead of copying the texture.
static bool g_jumpOverStretchRect;

void FxShadowMapNoTerrainMidAsmHook(PPCRegister& r4, PPCRegister& r30)
{
    // Set the no terrain shadow map as the render target.
    uint8_t* base = g_memory.base;
    r4.u64 = PPC_LOAD_U32(r30.u32 + 0x58);
}

bool FxShadowMapMidAsmHook(PPCRegister& r4, PPCRegister& r5, PPCRegister& r6, PPCRegister& r30)
{
    if (g_jumpOverStretchRect)
    {
        // Reset for the next time shadow maps get rendered.
        g_jumpOverStretchRect = false;

        // Jump over the stretch rect call.
        return false;
    }
    else
    {
        // Mark to jump over the stretch call the next time.
        g_jumpOverStretchRect = true;

        // Jump to the beginning. Set registers accordingly to set the terrain shadow map as the render target.
        uint8_t* base = g_memory.base;
        r6.u64 = 0;
        r5.u64 = 0;
        r4.u64 = PPC_LOAD_U32(r30.u32 + 0x50);

        return true;
    }
}

// There is a bug on AMD where restart indices cause incorrect culling and prevent some triangles from being rendered.
// This seems to happen on both Windows AMD drivers and Mesa. Converting restart indices to degenerate triangles fixes it.
static void ConvertToDegenerateTriangles(uint16_t* indices, uint32_t indexCount, uint16_t*& newIndices, uint32_t& newIndexCount)
{
    newIndices = reinterpret_cast<uint16_t*>(g_userHeap.Alloc(indexCount * sizeof(uint16_t) * 3));
    newIndexCount = 0;

    bool stripStart = true;
    uint32_t stripSize = 0;
    uint16_t lastIndex = 0;

    for (uint32_t i = 0; i < indexCount; i++)
    {
        uint16_t index = indices[i];
        if (index == 0xFFFF)
        {
            if ((stripSize % 2) != 0)
                newIndices[newIndexCount++] = lastIndex;

            stripStart = true;
            stripSize = 0;
        }
        else 
        {
            if (stripStart && newIndexCount != 0)
            {
                newIndices[newIndexCount++] = lastIndex;
                newIndices[newIndexCount++] = index;
            }

            newIndices[newIndexCount++] = index;
            stripStart = false;
            ++stripSize;
            lastIndex = index;
        }
    }
}

struct MeshResource
{
    SWA_INSERT_PADDING(0x4);
    be<uint32_t> indexCount;
    be<uint32_t> indices;
};

static std::vector<uint16_t*> g_newIndicesToFree;

// Hedgehog::Mirage::CMeshData::Make
PPC_FUNC_IMPL(__imp__sub_82E44AF8);
PPC_FUNC(sub_82E44AF8)
{
    uint16_t* newIndicesToFree = nullptr;

    auto databaseData = reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32);
    if (g_triangleStripWorkaround && !databaseData->IsMadeOne())
    {
        auto meshResource = reinterpret_cast<MeshResource*>(base + ctx.r4.u32);

        if (meshResource->indexCount != 0)
        {
            uint16_t* newIndices;
            uint32_t newIndexCount;

            ConvertToDegenerateTriangles(
                reinterpret_cast<uint16_t*>(base + meshResource->indices),
                meshResource->indexCount,
                newIndices,
                newIndexCount);

            meshResource->indexCount = newIndexCount;
            meshResource->indices = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(newIndices) - base);

            if (PPC_LOAD_U32(0x83396E98) != NULL)
            {
                // If index buffers are getting merged, new indices need to survive until the merge happens.
                g_newIndicesToFree.push_back(newIndices);
            }
            else 
            {
                // Otherwise, we can free it immediately.
                newIndicesToFree = newIndices;
            }
        }
    }

    __imp__sub_82E44AF8(ctx, base);

    if (newIndicesToFree != nullptr)
        g_userHeap.Free(newIndicesToFree);
}

// Hedgehog::Mirage::CShareVertexBuffer::Reset
PPC_FUNC_IMPL(__imp__sub_82E250D0);
PPC_FUNC(sub_82E250D0)
{
    __imp__sub_82E250D0(ctx, base);

    for (auto newIndicesToFree : g_newIndicesToFree)
        g_userHeap.Free(newIndicesToFree);

    g_newIndicesToFree.clear();
}

struct LightAndIndexBufferResourceV1
{
    SWA_INSERT_PADDING(0x4);
    be<uint32_t> indexCount;
    be<uint32_t> indices;
};

// Hedgehog::Mirage::CLightAndIndexBufferData::MakeV1
PPC_FUNC_IMPL(__imp__sub_82E3AFC8);
PPC_FUNC(sub_82E3AFC8)
{
    uint16_t* newIndices = nullptr;

    auto databaseData = reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32);
    if (g_triangleStripWorkaround && !databaseData->IsMadeOne())
    {
        auto lightAndIndexBufferResource = reinterpret_cast<LightAndIndexBufferResourceV1*>(base + ctx.r4.u32);

        if (lightAndIndexBufferResource->indexCount != 0)
        {
            uint32_t newIndexCount;

            ConvertToDegenerateTriangles(
                reinterpret_cast<uint16_t*>(base + lightAndIndexBufferResource->indices),
                lightAndIndexBufferResource->indexCount,
                newIndices,
                newIndexCount);

            lightAndIndexBufferResource->indexCount = newIndexCount;
            lightAndIndexBufferResource->indices = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(newIndices) - base);
        }
    }

    __imp__sub_82E3AFC8(ctx, base);

    if (newIndices != nullptr)
        g_userHeap.Free(newIndices);
}

struct LightAndIndexBufferResourceV5
{
    SWA_INSERT_PADDING(0x8);
    be<uint32_t> indexCount;
    be<uint32_t> indices;
};

// Hedgehog::Mirage::CLightAndIndexBufferData::MakeV5
PPC_FUNC_IMPL(__imp__sub_82E3B1C0);
PPC_FUNC(sub_82E3B1C0)
{
    uint16_t* newIndices = nullptr;

    auto databaseData = reinterpret_cast<Hedgehog::Database::CDatabaseData*>(base + ctx.r3.u32);
    if (g_triangleStripWorkaround && !databaseData->IsMadeOne())
    {
        auto lightAndIndexBufferResource = reinterpret_cast<LightAndIndexBufferResourceV5*>(base + ctx.r4.u32);

        if (lightAndIndexBufferResource->indexCount != 0)
        {
            uint32_t newIndexCount;

            ConvertToDegenerateTriangles(
                reinterpret_cast<uint16_t*>(base + lightAndIndexBufferResource->indices),
                lightAndIndexBufferResource->indexCount,
                newIndices,
                newIndexCount);

            lightAndIndexBufferResource->indexCount = newIndexCount;
            lightAndIndexBufferResource->indices = static_cast<uint32_t>(reinterpret_cast<uint8_t*>(newIndices) - base);
        }
    }

    __imp__sub_82E3B1C0(ctx, base);

    if (newIndices != nullptr)
        g_userHeap.Free(newIndices);
}

GUEST_FUNCTION_HOOK(sub_82BD99B0, CreateDevice);

GUEST_FUNCTION_HOOK(sub_82BE6230, DestructResource);

GUEST_FUNCTION_HOOK(sub_82BE9300, LockTextureRect);
GUEST_FUNCTION_HOOK(sub_82BE7780, UnlockTextureRect);

GUEST_FUNCTION_HOOK(sub_82BE6B98, LockVertexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE6BE8, UnlockVertexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE61D0, GetVertexBufferDesc);

GUEST_FUNCTION_HOOK(sub_82BE6CA8, LockIndexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE6CF0, UnlockIndexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE6200, GetIndexBufferDesc);

GUEST_FUNCTION_HOOK(sub_82BE96F0, GetSurfaceDesc);

GUEST_FUNCTION_HOOK(sub_82BE04B0, GetVertexDeclaration);
GUEST_FUNCTION_HOOK(sub_82BE0530, HashVertexDeclaration);

GUEST_FUNCTION_HOOK(sub_82BDA8C0, Video::Present);
GUEST_FUNCTION_HOOK(sub_82BDD330, GetBackBuffer);

GUEST_FUNCTION_HOOK(sub_82BE9498, CreateTexture);
GUEST_FUNCTION_HOOK(sub_82BE6AD0, CreateVertexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE6BF8, CreateIndexBuffer);
GUEST_FUNCTION_HOOK(sub_82BE95B8, CreateSurface);

GUEST_FUNCTION_HOOK(sub_82BF6400, StretchRect);

GUEST_FUNCTION_HOOK(sub_82BDD9F0, SetRenderTarget);
GUEST_FUNCTION_HOOK(sub_82BDDD38, SetDepthStencilSurface);

GUEST_FUNCTION_HOOK(sub_82BFE4C8, Clear);

GUEST_FUNCTION_HOOK(sub_82BDD8C0, SetViewport);

GUEST_FUNCTION_HOOK(sub_82BE9818, SetTexture);
GUEST_FUNCTION_HOOK(sub_82BDCFB0, SetScissorRect);

GUEST_FUNCTION_HOOK(sub_82BE5900, DrawPrimitive);
GUEST_FUNCTION_HOOK(sub_82BE5CF0, DrawIndexedPrimitive);
GUEST_FUNCTION_HOOK(sub_82BE52F8, DrawPrimitiveUP);

GUEST_FUNCTION_HOOK(sub_82BE0428, CreateVertexDeclaration);
GUEST_FUNCTION_HOOK(sub_82BE02E0, SetVertexDeclaration);

GUEST_FUNCTION_HOOK(sub_82BE1A80, CreateVertexShader);
GUEST_FUNCTION_HOOK(sub_82BE0110, SetVertexShader);

GUEST_FUNCTION_HOOK(sub_82BDD0F8, SetStreamSource);
GUEST_FUNCTION_HOOK(sub_82BDD218, SetIndices);

GUEST_FUNCTION_HOOK(sub_82BE1990, CreatePixelShader);
GUEST_FUNCTION_HOOK(sub_82BDFE58, SetPixelShader);

GUEST_FUNCTION_HOOK(sub_82C003B8, D3DXFillTexture);
GUEST_FUNCTION_HOOK(sub_82C00910, D3DXFillVolumeTexture);

GUEST_FUNCTION_HOOK(sub_82E43FC8, MakePictureData);

GUEST_FUNCTION_HOOK(sub_82E9EE38, SetResolution);

GUEST_FUNCTION_HOOK(sub_82AE2BF8, ScreenShaderInit);

// This is a buggy function that recreates framebuffers
// if the inverse capture ratio is not 2.0, but the parameter
// is completely unused and not stored, so it ends up
// recreating framebuffers every single frame instead.
GUEST_FUNCTION_STUB(sub_82BAAD38);

GUEST_FUNCTION_STUB(sub_822C15D8);
GUEST_FUNCTION_STUB(sub_822C1810);
GUEST_FUNCTION_STUB(sub_82BD97A8);
GUEST_FUNCTION_STUB(sub_82BD97E8);
GUEST_FUNCTION_STUB(sub_82BDD370); // SetGammaRamp
GUEST_FUNCTION_STUB(sub_82BE05B8);
GUEST_FUNCTION_STUB(sub_82BE9C98);
GUEST_FUNCTION_STUB(sub_82BEA308);
GUEST_FUNCTION_STUB(sub_82CD5D68);
GUEST_FUNCTION_STUB(sub_82BE9B28);
GUEST_FUNCTION_STUB(sub_82BEA018);
GUEST_FUNCTION_STUB(sub_82BEA7C0);
GUEST_FUNCTION_STUB(sub_82BFFF88); // D3DXFilterTexture
GUEST_FUNCTION_STUB(sub_82BD96D0);
