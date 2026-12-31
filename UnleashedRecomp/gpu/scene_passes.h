#pragma once

// The scene's passes and draws on the Switch (rules: gpu/scene_rules.h; code: gpu/scene_passes.inl). Included once, by video.cpp, with
// its pass profiler: the switches, what they counted for its report, and what video.cpp's functions before the code need of it.
#include <gpu/scene_rules.h>

// Set from the configuration when the device is made (SceneReadConfig); a phase of SwitchDeko3DGpuPhases changes them between two frames.
struct SceneSwitches
{
    bool depthReadsBeforeClears = false;
    bool depthPrepass = false;
    int32_t depthPrepassMaxIndices = 0;
    int32_t depthPrepassPixelsPerIndex = 0;
    bool depthPrepassWholePass = false;
    bool depthPrepassLeanVertices = false;
    bool smallColorFormat = false;
    int32_t shadowCullIndices = 0;
    bool reflectionHalfRate = false;
    bool shadowCensus = false;
    bool skipUnseenShadows = false;
    bool skipUnseenScene = false;
    bool skipUnseenWalk = false;
    bool judgeUnseenWalk = false; // SwitchSkipUnseenWalkJudge
    bool countUnseenWalk = false;
    bool timeUnseenWalk = false;
    bool spareUnseenLooks = false;
    bool skipUnseenCheck = false;
    bool checkDrawState = false;
    std::vector<uint64_t> earlyDepthShaders; // sorted, as the next
    std::vector<uint64_t> halfSizeLayers;
    uint32_t halfSizeLayersFrom = 8;
    bool pixelCounters = false;
};
static SceneSwitches g_scene;
static double g_unseenLeftFrames = 0.0; // draws a frame that the game's walk left out (unseen_walk.inl), for the report
static double UnseenTakeLeft();

enum ScenePrepassClose : uint32_t
{
    PREPASS_CLOSE_TARGETS,  // a draw into other targets
    PREPASS_CLOSE_STATE,    // a draw that writes depth but keeps some of the old colour (or a depth copy)
    PREPASS_CLOSE_RESOLVE,  // a resolve
    PREPASS_CLOSE_CLEAR,    // a clear
    PREPASS_CLOSE_BUFFER,   // a buffer copied into place in the frame's list
    PREPASS_CLOSE_READ,     // the depth buffer leaves its layout
    PREPASS_CLOSE_END,      // the end of the frame
    PREPASS_CLOSE_COUNT
};

struct SceneCounters
{
    uint64_t depthReadsBeforeClears = 0; // depth buffers made readable before a clear
    uint64_t depthDrawsWithZcull = 0;    // draws that test depth while the buffer's Zcull data of its last clear stand
    uint64_t depthDrawsWithoutZcull = 0;
    uint64_t smallFormatDraws = 0;       // draws into an R11G11B10F scene target
    uint64_t smallFormatAlphaBlends = 0; // of them, those that blend with the alpha it does not have
    uint64_t depthWriteDraws = 0;        // the scene's draws that write depth (with the profiler; the three after it: tested after their shader)
    uint64_t lateAlphaTest = 0;          // by the alpha test
    uint64_t lateAlphaTestZero = 0;      // of them, with a threshold of 0
    uint64_t lateOwnDiscard = 0;         // by a discard of the shader's own
    uint64_t halfLayerDraws = 0;
    uint64_t halfLayerPasses = 0;
    uint64_t shadowCastersCulled = 0;
    uint64_t unseenDraws = 0;            // draws outside the view that were left out (draw_bounds.inl)
    uint64_t reflectionsKept = 0;
    uint64_t reflectionDrawsSkipped = 0;
    uint64_t prepassGroups = 0;
    uint64_t prepassDraws = 0;
    uint64_t prepassVertices = 0;
    uint64_t prepassStays = 0;           // depth writes that stayed in the frame's list alone, while the pre-pass was open
    uint64_t prepassTooLarge = 0;        // left out by SwitchDepthPrepassMaxIndices
    uint64_t prepassHidesLittle = 0;     // left out by SwitchDepthPrepassPixelsPerIndex
    uint64_t prepassUnknown = 0;         // of them, not measured yet
    uint64_t prepassMeasures = 0;        // frames whose draws were measured
    uint64_t prepassPixelsIn = 0;        // what the draws that are in, and those left out, had passed when they were measured
    uint64_t prepassPixelsOut = 0;
    uint64_t prepassLeanDraws = 0;       // with the position-only vertex shader
    uint64_t prepassConstantBytes = 0;   // vertex constants sent in its list (SwitchDeko3DPushConstants)
    uint64_t prepassNoPipeline = 0;
    uint64_t prepassCloses[PREPASS_CLOSE_COUNT]{};
};
static SceneCounters g_sceneCounters;

// ---- Which depth image has the Zcull data its last whole clear gave it (after the base's ZcullKept, port 1256): for the report, and it
// says what SwitchDepthReadsBeforeClears is for. deko3d drops them when another depth image is bound, a colour target alone leaves them.
static const RenderTexture* g_sceneZcullImage = nullptr;
static const RenderTexture* g_sceneClearedDepth = nullptr; // the depth image cleared last in this frame

static void SceneNoteDepthBound(const RenderTexture* image)
{
    if (image != nullptr && image != g_sceneZcullImage)
        g_sceneZcullImage = nullptr;
}

static void SceneNoteDepthCleared(const RenderTexture* image)
{
    g_sceneZcullImage = image;
    g_sceneClearedDepth = image;
}

// A texture moves to a layout for reading: a depth target's image is bound for its decompression (plume, depthResolveLazy).
static void SceneNoteLayout(const RenderTexture* image, RenderFormat format, RenderTextureLayout from, RenderTextureLayout to)
{
    if (format == RenderFormat::D32_FLOAT && (from == RenderTextureLayout::DEPTH_WRITE || from == RenderTextureLayout::DEPTH_READ) &&
        to != RenderTextureLayout::DEPTH_WRITE && to != RenderTextureLayout::DEPTH_READ)
    {
        SceneNoteDepthBound(image);
    }
}

// The size of the game's scene targets: Video::SceneWidth/SceneHeight where the build has them (SwitchSceneScale), else as SetResolution
// makes it.
template<typename V = Video>
static uint32_t SceneTargetWidth()
{
    if constexpr (requires { V::SceneWidth(); })
        return V::SceneWidth();
    else
        return uint32_t(std::round(V::s_viewportWidth * Config::ResolutionScale));
}

template<typename V = Video>
static uint32_t SceneTargetHeight()
{
    if constexpr (requires { V::SceneHeight(); })
        return V::SceneHeight();
    else
        return uint32_t(std::round(V::s_viewportHeight * Config::ResolutionScale));
}

// SwitchSceneR11G11B10: the format an image of the game's is made with.
static RenderFormat SceneImageFormat(RenderFormat format, bool target, bool flat, uint32_t width, uint32_t height)
{
    if (!g_scene.smallColorFormat)
        return format;

    return scene_rules::SmallSceneFormat(format == RenderFormat::R16G16B16A16_FLOAT, target, flat, width, height,
        SceneTargetWidth(), SceneTargetHeight()) ? RenderFormat::R11G11B10_FLOAT : format;
}

static void SceneReadConfig();
// SwitchEarlyDepthShaders, for a pipeline.
static bool SceneEarlyDepthListed(const GuestShader* pixelShader);
// A draw or a clear left out (SwitchShadowCullIndices, SwitchReflectionHalfRate). The surface goes: nothing is known of it.
static bool SceneSkipsDraw(uint32_t indices);
// SwitchSkipUnseenShadowDraws, SwitchSkipUnseenSceneDraws (draw_bounds.inl).
static void BoundsBeginFrame();
static void BoundsReport(std::string& report, double frames);
static bool SceneSkipsClear(uint32_t flags);
static void SceneForgetSurface(const GuestResource* resource);
// SwitchHalfSizeLayers (half_layers.inl): the scene's image while its layers go to the small target, and the end of that.
static const RenderTexture* g_halfLayersScene = nullptr;
static void HalfLayersClose();
static void HalfLayersBeginFrame();
// Before the barriers of a depth clear.
static void SceneDepthReadsBeforeClear(const GuestSurface* cleared);
// The phase's switches this file knows, applied; returns the others (for the renderer's own, "base" when none is left).
static std::string SceneSetPhase(const std::string& phase);
static void SceneReport(std::string& report, double frames);

// The depth pre-pass.
static bool PrepassLeanShader(const GuestShader* vertexShader); // SwitchDepthPrepassLeanVertices, for a pipeline
static bool g_prepassOpen = false;
static const RenderTexture* g_prepassDepthImage = nullptr; // the open group's depth image
static uint32_t g_prepassPass = UINT32_MAX;                // its pass in the profiler
static void PrepassClose(ScenePrepassClose why);
static void PrepassBeginFrame();
// The lists of the frame that go before `last`, in order, then `last`; returns how many.
static uint32_t PrepassFrameLists(const RenderCommandList* last, const RenderCommandList* lists[3]);
