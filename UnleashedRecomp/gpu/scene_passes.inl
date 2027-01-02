// The scene's passes and draws on the Switch: the code (state and counters: gpu/scene_passes.h, rules: gpu/scene_rules.h). Included once, by
// video.cpp, just before FlushRenderStateForRenderThread, whose state it uses. Render thread only.

#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
static uint32_t SpecializationBits(const PipelineState& pipelineState, uint32_t& bonesBits);
#endif

// A list of shader hashes, 16 hex digits with commas between, sorted.
static std::vector<uint64_t> SceneShaderList(const std::string& listed, const char* key)
{
    std::vector<uint64_t> hashes;
    for (size_t at = 0; at < listed.size();)
    {
        const size_t end = std::min(listed.find(',', at), listed.size());
        const std::string name = listed.substr(at, end - at);
        at = end + 1;

        char* rest = nullptr;
        const uint64_t hash = strtoull(name.c_str(), &rest, 16);
        while (rest != nullptr && *rest == ' ')
            rest++;
        if (hash != 0 && *rest == 0)
            hashes.push_back(hash);
        else
            fprintf(stderr, "%s: \"%s\" is not a shader's hash\n", key, name.c_str());
    }
    std::sort(hashes.begin(), hashes.end());
    return hashes;
}

static bool SceneShaderListed(const std::vector<uint64_t>& listed, const GuestShader* shader)
{
    return !listed.empty() && shader != nullptr && shader->shaderCacheEntry != nullptr &&
        std::binary_search(listed.begin(), listed.end(), uint64_t(shader->shaderCacheEntry->hash));
}

static void SceneReadConfig()
{
    g_scene.depthReadsBeforeClears = Config::SwitchDepthReadsBeforeClears;
    g_scene.depthPrepass = Config::SwitchDepthPrepass;
    g_scene.depthPrepassMaxIndices = Config::SwitchDepthPrepassMaxIndices;
    g_scene.depthPrepassPixelsPerIndex = std::clamp<int32_t>(Config::SwitchDepthPrepassPixelsPerIndex, 0, 10000);
    g_scene.depthPrepassWholePass = Config::SwitchDepthPrepassWholePass;
    g_scene.depthPrepassLeanVertices = Config::SwitchDepthPrepassLeanVertices;
    g_scene.smallColorFormat = Config::SwitchSceneR11G11B10;
    g_scene.shadowCullIndices = Config::SwitchShadowCullIndices;
    g_scene.reflectionHalfRate = Config::SwitchReflectionHalfRate;
    g_scene.shadowCensus = Config::SwitchShadowMapCensus && g_passProfilerEnabled;
    g_scene.skipUnseenShadows = Config::SwitchSkipUnseenShadowDraws;
    g_scene.skipUnseenScene = Config::SwitchSkipUnseenSceneDraws;
    g_scene.skipUnseenWalk = Config::SwitchSkipUnseenInWalk;
    g_scene.judgeUnseenWalk = Config::SwitchSkipUnseenWalkJudge;
    g_scene.countUnseenWalk = Config::SwitchCountUnseenInWalk;
    g_scene.timeUnseenWalk = Config::SwitchTimeUnseenInWalk;
    g_scene.spareUnseenLooks = Config::SwitchSpareUnseenLooks;
    g_scene.skipUnseenCheck = Config::SwitchSkipUnseenCheck;
    g_scene.checkDrawState = Config::SwitchCheckDrawState;

    g_scene.earlyDepthShaders = SceneShaderList(Config::SwitchEarlyDepthShaders.Value, "SwitchEarlyDepthShaders");
    g_scene.halfSizeLayers = SceneShaderList(Config::SwitchHalfSizeLayers.Value, "SwitchHalfSizeLayers");
    g_scene.halfSizeLayersFrom = uint32_t(std::max<int32_t>(0, Config::SwitchHalfSizeLayersFrom));
    g_scene.pixelCounters = Config::SwitchGpuPixelCounters && g_passProfilerEnabled;

    fprintf(stderr, "Switch scene: depth reads before clears %s, depth pre-pass %s (at most %d indices a draw, 0: any; at least %d pixels an index; %s; %s), "
        "R11G11B10F scene %s, pixel counters %s, %d shaders with early depth, %d of half-size layers, shadow casters of %d indices left out, reflection %s; "
        "draws outside the view left out: shadow maps %s, scene %s, by the game's thread %s%s\n",
        g_scene.depthReadsBeforeClears ? "on" : "off", g_scene.depthPrepass ? "on" : "off", g_scene.depthPrepassMaxIndices,
        g_scene.depthPrepassPixelsPerIndex, g_scene.depthPrepassWholePass ? "before the whole pass" : "from the first joining draw on",
        g_scene.depthPrepassLeanVertices ? "position-only vertex shaders where checked" : "the scene's vertex shaders",
        g_scene.smallColorFormat ? "on" : "off", g_scene.pixelCounters ? "on" : "off",
        int(g_scene.earlyDepthShaders.size()), int(g_scene.halfSizeLayers.size()), g_scene.shadowCullIndices, g_scene.reflectionHalfRate ? "every second frame" : "every frame",
        g_scene.skipUnseenShadows ? "on" : "off", g_scene.skipUnseenScene ? "on" : "off", g_scene.skipUnseenWalk ? g_scene.judgeUnseenWalk ? "where it pays" : "on" : "off", g_scene.skipUnseenCheck ? " (CHECK: drawn and counted)" : "");
}

// SwitchDeko3DGpuPhases: "name" turns one of these on for the phase, "noname" off; everything else is as the configuration has it. The four
// switches of round 9 (off by default, see config_def.h) are among them, so that one run can try each on its own.
static std::string SceneSetPhase(const std::string& phase)
{
    struct Name
    {
        const char* name;
        bool* flag;
    };
    static const Name NAMES[] =
    {
        { "earlyreads", &g_scene.depthReadsBeforeClears },
        { "prepass", &g_scene.depthPrepass },
        { "prelean", &g_scene.depthPrepassLeanVertices },
        { "prewhole", &g_scene.depthPrepassWholePass },
        { "halfreflection", &g_scene.reflectionHalfRate },
        { "cullshadow", &g_scene.skipUnseenShadows },
        { "cullscene", &g_scene.skipUnseenScene },
        { "cullwalk", &g_scene.skipUnseenWalk },
        { "walkjudge", &g_scene.judgeUnseenWalk },
        { "walkcounts", &g_scene.countUnseenWalk },
        { "walktime", &g_scene.timeUnseenWalk },
        { "walkspare", &g_scene.spareUnseenLooks },
        { "cullcheck", &g_scene.skipUnseenCheck },
        { "statecheck", &g_scene.checkDrawState },
        { "deadcopies", &g_skipDeadCopies },
        { "carryclears", &g_carryClears },
        { "depthclears", &g_deferDepthClears },
        { "eagerdepth", &g_eagerDepthTransitions },
        { "dark", &g_darkLights }, // SwitchDeko3DDarkLights
        { "scenenatives", &g_sceneNatives }, // SwitchNativeScene (patches/native_scene.h)
    };

    static bool s_configured[std::size(NAMES)];
    static int32_t s_configuredMaxIndices = 0, s_configuredPixelsPerIndex = 0;
    static bool s_known = false;
    if (!s_known)
    {
        for (size_t i = 0; i < std::size(NAMES); i++)
            s_configured[i] = *NAMES[i].flag;
        s_configuredMaxIndices = g_scene.depthPrepassMaxIndices;
        s_configuredPixelsPerIndex = g_scene.depthPrepassPixelsPerIndex;
        s_known = true;
    }

    for (size_t i = 0; i < std::size(NAMES); i++)
        *NAMES[i].flag = s_configured[i];
    g_scene.depthPrepassMaxIndices = s_configuredMaxIndices;
    g_scene.depthPrepassPixelsPerIndex = s_configuredPixelsPerIndex;

    std::string rest;
    for (size_t at = 0; at <= phase.size();)
    {
        const size_t end = std::min(phase.find('+', at), phase.size());
        const std::string name = phase.substr(at, end - at);
        at = end + 1;

        bool known = false;
        for (const Name& entry : NAMES)
        {
            const bool on = name == entry.name;
            if (on || name == std::string("no") + entry.name)
            {
                *entry.flag = on;
                known = true;
                break;
            }
        }

        // prepass300: with SwitchDepthPrepassMaxIndices at 300. prepix2: with SwitchDepthPrepassPixelsPerIndex at 2.
        static constexpr std::pair<std::string_view, int32_t SceneSwitches::*> NUMBERS[] =
        {
            { "prepass", &SceneSwitches::depthPrepassMaxIndices },
            { "prepix", &SceneSwitches::depthPrepassPixelsPerIndex },
        };
        for (const auto& [word, number] : NUMBERS)
        {
            if (!known && name.size() > word.size() && name.size() < word.size() + 7 && name.compare(0, word.size(), word) == 0 &&
                name.find_first_not_of("0123456789", word.size()) == std::string::npos)
            {
                g_scene.depthPrepass = known = true;
                g_scene.*number = atoi(name.c_str() + word.size());
            }
        }

        if (!known && !name.empty())
            rest += (rest.empty() ? "" : "+") + name;
    }

    return rest.empty() ? "base" : rest;
}

// ---- SwitchShadowMapCensus: whether static shadow maps would ever pay. What a draw is made of is hashed (not the contents of the buffers,
// so the answer is "at most this often").
struct ShadowCensus
{
    const GuestSurface* surface = nullptr;
    std::vector<uint64_t> last, now;
    uint64_t frames = 0, equal = 0, firstDifference = 0, draws = 0;
};
static std::vector<ShadowCensus> g_shadowCensus;

static void SceneShadowCensusDraw(const GuestSurface* depthStencil, const RenderPipeline* pipeline)
{
    auto found = std::find_if(g_shadowCensus.begin(), g_shadowCensus.end(), [&](const auto& c) { return c.surface == depthStencil; });
    if (found == g_shadowCensus.end())
    {
        if (g_shadowCensus.size() >= 8)
            return;
        found = g_shadowCensus.emplace(g_shadowCensus.end());
        found->surface = depthStencil;
    }

    struct
    {
        const RenderPipeline* pipeline;
        RenderViewport viewport;
        RenderRect scissor;
        int32_t depthBias;
        float slope;
    } state{};
    state.pipeline = pipeline;
    state.viewport = g_viewport;
    state.scissor = g_scissorRect;
    state.depthBias = g_depthBias;
    state.slope = g_slopeScaledDepthBias;

    uint64_t hash = XXH3_64bits(&state, sizeof(state));
    hash = XXH3_64bits_withSeed(g_vertexShaderConstants, ConstantBytesToUpload(g_pipelineState.vertexShader, sizeof(g_vertexShaderConstants)), hash);
    hash = XXH3_64bits_withSeed(&g_sharedConstants, sizeof(g_sharedConstants), hash);
    for (const auto& view : g_vertexBufferViews)
    {
        const uint64_t words[] = { uint64_t(uintptr_t(view.buffer.ref)), view.buffer.offset, view.size };
        hash = XXH3_64bits_withSeed(words, sizeof(words), hash);
    }
    const uint64_t indices[] = { uint64_t(uintptr_t(g_indexBufferView.buffer.ref)), g_indexBufferView.buffer.offset, g_indexBufferView.size };
    found->now.push_back(XXH3_64bits_withSeed(indices, sizeof(indices), hash));
}

static void SceneShadowCensusFrame()
{
    for (auto& census : g_shadowCensus)
    {
        if (census.now.empty())
            continue;

        const size_t shared = std::min(census.last.size(), census.now.size());
        size_t same = 0;
        while (same < shared && census.last[same] == census.now[same])
            same++;
        census.frames++;
        census.draws += census.now.size();
        census.firstDifference += same;
        if (same == census.now.size() && census.last.size() == census.now.size())
            census.equal++;
        std::swap(census.last, census.now);
        census.now.clear();
    }
}

static void SceneShadowCensusReport(std::string& report)
{
    for (auto& census : g_shadowCensus)
    {
        if (census.frames == 0)
            continue;

        AppendFormat(report, "  shadow map %u: drawn in %llu frames, as in the one before in at most %llu; %.0f draws, the first %.1f the same\n",
            uint32_t(&census - g_shadowCensus.data()), (unsigned long long)census.frames, (unsigned long long)census.equal,
            double(census.draws) / double(census.frames), double(census.firstDifference) / double(census.frames));
        census.frames = census.equal = census.firstDifference = census.draws = 0;
    }
}

static void SceneReport(std::string& report, double frames)
{
    const auto& c = g_sceneCounters;
    AppendFormat(report, "  per frame (scene): %.1f draws tested depth with the Zcull data of the last clear, %.1f without; %.1f depth "
        "buffers made readable before a clear\n",
        double(c.depthDrawsWithZcull) / frames, double(c.depthDrawsWithoutZcull) / frames,
        double(c.depthReadsBeforeClears) / frames);
    AppendFormat(report, "  per frame (scene, depth writes with a colour target): %.1f draws, tested after their shader: %.1f by the alpha "
        "test (%.1f with a threshold of 0), %.1f by a discard of their own\n",
        double(c.depthWriteDraws) / frames, double(c.lateAlphaTest) / frames, double(c.lateAlphaTestZero) / frames,
        double(c.lateOwnDiscard) / frames);
    if (g_scene.shadowCullIndices > 0 || g_scene.reflectionHalfRate || c.reflectionsKept != 0)
    {
        AppendFormat(report, "  per frame (scene, left out): %.1f shadow casters, %.2f reflections kept from the frame before with %.1f "
            "draws\n", double(c.shadowCastersCulled) / frames, double(c.reflectionsKept) / frames,
            double(c.reflectionDrawsSkipped) / frames);
    }
    if (!g_scene.halfSizeLayers.empty())
    {
        AppendFormat(report, "  per frame (scene, half-size layers): %.1f draws in %.2f passes\n", double(c.halfLayerDraws) / frames,
            double(c.halfLayerPasses) / frames);
    }
    BoundsReport(report, frames);
    if (g_scene.shadowCensus)
        SceneShadowCensusReport(report);
    if (g_scene.smallColorFormat)
    {
        AppendFormat(report, "  per frame (R11G11B10F scene): %.1f draws into it, %.1f of them blend with the alpha it does not have\n",
            double(c.smallFormatDraws) / frames, double(c.smallFormatAlphaBlends) / frames);
    }
    if (g_scene.depthPrepass || c.prepassGroups != 0)
    {
        AppendFormat(report, "  per frame (depth pre-pass): %.2f groups, %.1f draws, %.0f vertices; %.1f depth writes stayed out (alpha "
            "test, no vertex buffers), %.1f too large, %.1f without a pipeline; closed by: %.2f targets, %.2f state, %.2f resolve, %.2f "
            "clear, %.2f buffer copy, %.2f depth read, %.2f end of frame\n",
            double(c.prepassGroups) / frames, double(c.prepassDraws) / frames, double(c.prepassVertices) / frames,
            double(c.prepassStays) / frames, double(c.prepassTooLarge) / frames, double(c.prepassNoPipeline) / frames,
            double(c.prepassCloses[PREPASS_CLOSE_TARGETS]) / frames, double(c.prepassCloses[PREPASS_CLOSE_STATE]) / frames,
            double(c.prepassCloses[PREPASS_CLOSE_RESOLVE]) / frames, double(c.prepassCloses[PREPASS_CLOSE_CLEAR]) / frames,
            double(c.prepassCloses[PREPASS_CLOSE_BUFFER]) / frames, double(c.prepassCloses[PREPASS_CLOSE_READ]) / frames,
            double(c.prepassCloses[PREPASS_CLOSE_END]) / frames);
        AppendFormat(report, "  per frame (depth pre-pass, chosen): %.1f draws hide too little for their vertices, %.1f of them not measured yet; "
            "pixels passed when measured: %.3f M by those in, %.3f M by those left out; %.3f of the frames measured; %.1f draws with a "
            "position-only vertex shader; %.1f KB of constants\n",
            double(c.prepassHidesLittle) / frames, double(c.prepassUnknown) / frames, double(c.prepassPixelsIn) / frames / 1e6,
            double(c.prepassPixelsOut) / frames / 1e6, double(c.prepassMeasures) / frames, double(c.prepassLeanDraws) / frames,
            double(c.prepassConstantBytes) / 1024.0 / frames);
    }
    g_sceneCounters = {};
}

// ---- SwitchDepthReadsBeforeClears: before the barriers of a clear of `cleared` (scene_rules::ReadBeforeClear).
static void SceneDepthReadsBeforeClear(const GuestSurface* cleared)
{
    if (!g_scene.depthReadsBeforeClears || cleared == nullptr)
        return;

    for (GuestSurface* surface : g_pendingSurfaceCopies)
    {
        if (surface == nullptr || surface->texture == nullptr)
            continue;

        const scene_rules::WaitingDepth waiting =
        {
            surface == cleared || surface->texture == cleared->texture,
            surface->format == RenderFormat::D32_FLOAT,
            surface->sampleCount == RenderSampleCount::COUNT_1,
            !surface->destinationTextures.empty(),
            surface->layout == RenderTextureLayout::DEPTH_WRITE
        };
        if (scene_rules::ReadBeforeClear(waiting))
        {
            AddBarrier(surface, RenderTextureLayout::SHADER_READ);
            g_sceneCounters.depthReadsBeforeClears++;
        }
    }
}

// ---- Draws and clears left out.
struct SceneReflection
{
    const GuestSurface* surface = nullptr;
    scene_rules::ReflectionRate rate;
};
static std::vector<SceneReflection> g_sceneReflections;
static const GuestSurface* g_sceneReflectionKept = nullptr; // this frame's draws into it are left out
static uint32_t g_sceneFrame = 0;

static bool SceneEarlyDepthListed(const GuestShader* pixelShader)
{
    return SceneShaderListed(g_scene.earlyDepthShaders, pixelShader);
}

static bool SceneSkipsDraw(uint32_t indices)
{
    if (g_sceneReflectionKept != nullptr && g_renderTarget == g_sceneReflectionKept)
    {
        g_sceneCounters.reflectionDrawsSkipped++;
        return true;
    }

    if (g_scene.shadowCullIndices <= 0)
        return false;

    const GuestSurface* const depth = g_pipelineState.zEnable ? g_depthStencil : nullptr;
    const bool shadowMap = scene_rules::ShadowMap(g_renderTarget != nullptr && g_pipelineState.colorWriteEnable != 0, depth != nullptr,
        depth != nullptr ? depth->width : 0, depth != nullptr ? depth->height : 0);
    if (!scene_rules::SmallShadowCaster(shadowMap, indices, g_scene.shadowCullIndices))
        return false;

    g_sceneCounters.shadowCastersCulled++;
    return true;
}

// At a clear, before anything of it: the reflection's, in the frame that keeps the last one. Its image is left as it is, and with it the
// texture that reads it (a colour resolve stays linked to its surface over the frame's end, or was copied).
static bool SceneSkipsClear(uint32_t flags)
{
    if (g_renderTarget != nullptr && g_renderTarget == g_sceneReflectionKept)
        g_sceneReflectionKept = nullptr;
    if (!g_scene.reflectionHalfRate || g_renderTarget == nullptr)
        return false;

    if (!scene_rules::ReflectionTarget(g_renderTarget->format == RenderFormat::R8G8B8A8_UNORM, g_depthStencil != nullptr,
        g_depthStencil != nullptr && g_depthStencil->width == g_renderTarget->width && g_depthStencil->height == g_renderTarget->height,
        (flags & D3DCLEAR_TARGET) != 0 && (flags & D3DCLEAR_ZBUFFER) != 0, g_renderTarget->width, g_renderTarget->height,
        SceneTargetWidth(), SceneTargetHeight()))
    {
        return false;
    }

    auto found = std::find_if(g_sceneReflections.begin(), g_sceneReflections.end(), [](const auto& r) { return r.surface == g_renderTarget; });
    if (found == g_sceneReflections.end())
    {
        found = g_sceneReflections.emplace(g_sceneReflections.end());
        found->surface = g_renderTarget;
    }

    if (!found->rate.Skips(g_sceneFrame))
        return false;

    g_sceneReflectionKept = g_renderTarget;
    g_sceneCounters.reflectionsKept++;
    return true;
}

static void SceneForgetSurface(const GuestResource* resource)
{
    if (g_halfLayersScene != nullptr)
        HalfLayersClose();
    std::erase_if(g_sceneReflections, [&](const auto& r) { return static_cast<const GuestResource*>(r.surface) == resource; });
    std::erase_if(g_shadowCensus, [&](const auto& c) { return static_cast<const GuestResource*>(c.surface) == resource; });
    if (static_cast<const GuestResource*>(g_sceneReflectionKept) == resource)
        g_sceneReflectionKept = nullptr;
}

// With the profiler: which draws of the scene have their depth tested only after their pixel shader (the base's ports 1212, 1547 and 751
// are about them).
static void SceneNoteLateDepth(const GuestSurface* renderTarget, const GuestSurface* depthStencil)
{
    const auto& state = g_pipelineState;
    if (renderTarget == nullptr || depthStencil == nullptr || !state.zWriteEnable)
        return;

    auto& c = g_sceneCounters;
    c.depthWriteDraws++;
    if ((state.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0)
    {
        c.lateAlphaTest++;
        if (g_sharedConstants.alphaThreshold <= 0.0f)
            c.lateAlphaTestZero++;
    }
    else if (state.pixelShader != nullptr && state.pixelShader->shaderCacheEntry != nullptr &&
        (state.pixelShader->shaderCacheEntry->flags & SHADER_FLAG_PIXEL_KILL) != 0)
    {
        c.lateOwnDiscard++;
    }
}

// SwitchSceneR11G11B10, for the report: what the missing alpha would have been read for.
static void SceneNoteColorDraw(const GuestSurface* renderTarget)
{
    if (renderTarget == nullptr || renderTarget->format != RenderFormat::R11G11B10_FLOAT)
        return;

    auto readsAlpha = [](RenderBlend blend)
        {
            return blend == RenderBlend::DEST_ALPHA || blend == RenderBlend::INV_DEST_ALPHA || blend == RenderBlend::SRC_ALPHA_SAT;
        };
    const auto& state = g_pipelineState;
    g_sceneCounters.smallFormatDraws++;
    if (state.alphaBlendEnable && (readsAlpha(state.srcBlend) || readsAlpha(state.destBlend)))
        g_sceneCounters.smallFormatAlphaBlends++;
}

// ---- SwitchDepthPrepass (scene_rules.h says what joins and why the picture is the same).
//
// The frame is recorded into up to three lists, run in this order: the one it began with, up to the first joining draw of the scene's
// pass; the pre-pass; the rest of the frame. The last two are recorded side by side: every draw goes into the frame's list as ever
// (g_commandLists[g_frame] is that list from then on) and a joining one into the pre-pass as well, with the same vertex shader
// binary (plume's Deko3DLeavePixelStageOut), the same constants, buffers, viewport and depth bias, so its positions are the same bits.
struct PrepassLists
{
    std::unique_ptr<RenderCommandList> before; // the frame's first part, once it is split
    std::unique_ptr<RenderCommandList> depth;
    std::unique_ptr<RenderCommandList> after;
    bool split = false;
};

static PrepassLists g_prepassLists[NUM_FRAMES];

struct PrepassState
{
    bool done = false;               // this frame had its group
    bool failed = false;             // a list could not be made: never tried again
    bool joins = false;              // the draw being flushed joins
    bool counts = false;             // and is one whose pixels are of interest (SwitchDepthPrepassPixelsPerIndex)
    const RenderTexture* color = nullptr;
    RenderComparisonFunction zFunc = RenderComparisonFunction::NEVER;

    // What is bound in the pre-pass's list.
    const RenderPipeline* colorPipeline = nullptr;
    RenderPipeline* pipeline = nullptr;
    bool lean = false;
    bool positionStream = false;     // `pipeline` is for a stream of the position alone
    bool viewportSet = false, scissorSet = false, biasSet = false, indicesSet = false;
    RenderViewport viewport;
    RenderRect scissor;
    int32_t depthBias = 0;
    float slopeScaledDepthBias = 0.0f;
    uint32_t streamFirst = 0, streamLast = 15;
    ConstantsUboBinding constants;   // SwitchDeko3DPushConstants off
    bool constantsBound = false;     // on: g_prepassConstants' buffer is bound

    // SwitchDepthPrepassPixelsPerIndex.
    bool measures = false;           // this frame's draws are measured
    bool markFresh = false;          // nothing was drawn since the last mark
    uint32_t markBefore = 0;         // the mark before the draw being flushed
    uint64_t pixelsBefore = 0;       // what the draws so far had passed when they were measured
    uint32_t draws = 0, unknown = 0;
};
static PrepassState g_prepass;

// SwitchDepthPrepassPixelsPerIndex: how many samples each draw of the scene's pass that writes depth passed, by the GPU's counter, read when
// the frame's slot comes round again (its fence has been waited for then): nothing waits for it.
struct PrepassMeasure
{
    struct Draw
    {
        uint64_t mesh, place; // PrepassDrawNames
        uint32_t before, after;
    };
    static constexpr uint32_t MARKS = 4096;
    std::unique_ptr<RenderQueryPool> pool;
    std::vector<Draw> draws;
    uint32_t marks = 0;
};
static PrepassMeasure g_prepassMeasures[NUM_FRAMES];

struct PrepassKnownDraw
{
    uint64_t pixels = 0; // of all its draws in the last measured frame that had any
    uint32_t draws = 0;
    uint32_t measure = 0;
    bool wasIn = false;
};
// By the mesh and by the mesh in its place. What is asked of it are hints: a wrong or an old one costs time, never a pixel.
static ankerl::unordered_dense::map<uint64_t, PrepassKnownDraw> g_prepassKnown;
static uint32_t g_prepassMeasureNumber = 0;
static uint32_t g_prepassMeasuredFrame = 0;              // g_sceneFrame of the last one
static uint32_t g_prepassDraws = 0, g_prepassUnknown = 0; // of the last frame with a pre-pass

// The frame's slot is free again: what its last frame measured.
static void PrepassCollect()
{
    auto& measure = g_prepassMeasures[g_frame];
    const volatile uint64_t* const words = measure.pool != nullptr && !measure.draws.empty() ?
        plume::Deko3DQueryPoolWords(measure.pool.get()) : nullptr;
    if (words != nullptr)
    {
        if (g_prepassKnown.size() > 0x8000)
            g_prepassKnown.clear();

        g_prepassMeasureNumber++;
        uint32_t lastMark = UINT32_MAX; // the memory is not cached: a mark between two draws is read once
        uint64_t last = 0;
        for (const auto& draw : measure.draws)
        {
            const uint64_t from = draw.before == lastMark ? last : words[size_t(draw.before) * 2], to = words[size_t(draw.after) * 2];
            lastMark = draw.after;
            last = to;
            const uint64_t pixels = to >= from && to - from < (uint64_t(1) << 32) ? to - from : 0;
            for (const uint64_t name : { draw.mesh, draw.place })
            {
                auto& known = g_prepassKnown[name];
                if (known.measure != g_prepassMeasureNumber)
                {
                    known.measure = g_prepassMeasureNumber;
                    known.pixels = known.draws = 0;
                }
                known.pixels += pixels;
                known.draws++;
            }
        }
    }
    measure.draws.clear();
    measure.marks = 0;
}

static void PrepassMark(uint32_t& mark)
{
    auto& measure = g_prepassMeasures[g_frame];
    mark = measure.marks++;
    plume::Deko3DReportCounter(g_commandLists[g_frame].get(), measure.pool.get(), mark, 2); // DkCounter_SamplesPassed
}

// Before a draw whose pixels are of interest. The frame stops measuring when its marks run out.
static void PrepassMarkBefore(bool fresh)
{
    auto& measure = g_prepassMeasures[g_frame];
    if (measure.marks + 2 > PrepassMeasure::MARKS)
        g_prepass.measures = false;
    else if (fresh)
        g_prepass.markBefore = measure.marks - 1;
    else
        PrepassMark(g_prepass.markBefore);
}

// The draw's names: its mesh, and the mesh in its place (c8 to c11 are the object's matrix in the scene's shaders).
static void PrepassDrawNames(bool indexed, uint32_t count, uint32_t instances, uint32_t start, int32_t baseVertex, uint64_t& mesh, uint64_t& place)
{
    struct
    {
        const void* vertexShader;
        const void* vertices;
        uint64_t verticesOffset;
        const void* indices;
        uint64_t indicesOffset;
        uint32_t indexed, count, instances, start;
        int64_t baseVertex;
    } name{};
    static_assert(std::has_unique_object_representations_v<decltype(name)>);
    name.vertexShader = g_pipelineState.vertexShader;
    name.vertices = g_vertexBufferViews[0].buffer.ref;
    name.verticesOffset = g_vertexBufferViews[0].buffer.offset;
    if (indexed)
    {
        name.indices = g_indexBufferView.buffer.ref;
        name.indicesOffset = g_indexBufferView.buffer.offset;
    }
    name.indexed = indexed;
    name.count = count;
    name.instances = instances;
    name.start = start;
    name.baseVertex = baseVertex;
    mesh = XXH3_64bits(&name, sizeof(name));
    place = XXH3_64bits_withSeed(g_vertexShaderConstants + 8 * 4, 4 * 4 * sizeof(uint32_t), mesh);
}

// After a draw whose pixels are of interest: marks the counter in a frame that measures, and says whether the draw is worth its vertices.
static bool PrepassHides(bool indexed, uint32_t count, uint32_t instances, uint32_t start, int32_t baseVertex, bool joins)
{
    auto& now = g_prepass;
    uint64_t mesh, place;
    PrepassDrawNames(indexed, count, instances, start, baseVertex, mesh, place);

    if (now.measures)
    {
        uint32_t after;
        PrepassMark(after);
        g_prepassMeasures[g_frame].draws.push_back({ mesh, place, now.markBefore, after });
        now.markFresh = true;
    }

    now.draws++;
    auto known = g_prepassKnown.find(place);
    const bool inPlace = known != g_prepassKnown.end();
    if (!inPlace)
        known = g_prepassKnown.find(mesh); // it moved, or another one of it was measured
    if (known == g_prepassKnown.end() || known->second.draws == 0)
    {
        now.unknown++;
        g_sceneCounters.prepassUnknown += joins;
        return false;
    }

    const uint64_t pixels = known->second.pixels / known->second.draws;
    const bool hides = joins && scene_rules::PrepassDrawHides(pixels, now.pixelsBefore, uint64_t(count) * instances,
        uint32_t(g_scene.depthPrepassPixelsPerIndex), known->second.wasIn);
    if (inPlace)
        known->second.wasIn = hides;
    now.pixelsBefore += pixels;
    if (joins)
        (hides ? g_sceneCounters.prepassPixelsIn : g_sceneCounters.prepassPixelsOut) += pixels;
    return hides;
}

// SwitchDepthPrepassLeanVertices: the vertex shaders whose position-only form was found to give the same position.
static constexpr uint64_t PREPASS_LEAN_SHADERS[] =
{
#include <gpu/scene_lean_shaders.inl>
    UINT64_MAX
};
static_assert(std::is_sorted(std::begin(PREPASS_LEAN_SHADERS), std::end(PREPASS_LEAN_SHADERS)));

static bool PrepassLeanShader(const GuestShader* vertexShader)
{
    return g_scene.depthPrepassLeanVertices && vertexShader != nullptr && vertexShader->shaderCacheEntry != nullptr &&
        std::binary_search(std::begin(PREPASS_LEAN_SHADERS), std::end(PREPASS_LEAN_SHADERS), uint64_t(vertexShader->shaderCacheEntry->hash));
}

// lean_streams.inl: the stream that a pre-pass draw is made from in place of the game's, if there is one.
struct LeanStream;
static const LeanStream* LeanStreamOfPrepassDraw(uint32_t indexCount, uint32_t startIndex, int32_t baseVertex, bool& position);
static void LeanPutInState(const LeanStream& stream, PipelineState& state);
static void LeanBindPrepassStream(RenderCommandList* commandList, const LeanStream& stream);
static const PipelineState& LeanPipelineState();

// The pipeline the draw being flushed has bound (FlushRenderStateForRenderThread).
static RenderPipeline* g_boundScenePipeline = nullptr;

// The depth-only pipelines, by the pipeline they were made from (g_pipelines keeps every pipeline for good). Null: it could not be made.
// The second map: with position-only vertex shaders where the list has them. The third: those for a stream of the position alone (its
// layout follows from the colour pipeline's).
struct PrepassPipelineEntry
{
    std::unique_ptr<RenderPipeline> pipeline;
    bool lean = false;
};
static ankerl::unordered_dense::map<const RenderPipeline*, PrepassPipelineEntry> g_prepassPipelines[3];

// The state `pipeline` was made from: that of the draw being flushed, with the specialization it was found with (GetSpecializedPipeline).
static bool FindBoundPipelineState(const RenderPipeline* pipeline, PipelineState& state)
{
    PipelineState sanitized = LeanPipelineState(); // (The game's, but for a draw from a stream of ours.)
    SanitizePipelineState(sanitized);

    uint32_t bonesBits = 0;
    uint32_t bits = 0;
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    bits = SpecializationBits(sanitized, bonesBits);
#endif
    for (const uint32_t extra : { bits, bonesBits, 0u })
    {
        state = sanitized;
        state.specConstants |= extra;
        const auto found = g_pipelines.find(XXH3_64bits(&state, sizeof(state)));
        if (found != g_pipelines.end() && found->second.get() == pipeline)
            return true;
    }

    return false;
}

static const PrepassPipelineEntry* PrepassPipeline(const RenderPipeline* colorPipeline, const LeanStream* positions)
{
    auto& pipelines = g_prepassPipelines[positions != nullptr ? 2 : g_scene.depthPrepassLeanVertices ? 1 : 0];
    const auto found = pipelines.find(colorPipeline);
    if (found != pipelines.end())
        return &found->second;

    // Not remembered when it is not found: the state may name it at a later draw.
    PipelineState state;
    if (!FindBoundPipelineState(colorPipeline, state))
        return nullptr;

    if (positions != nullptr)
        LeanPutInState(*positions, state);

    const bool lean = PrepassLeanShader(state.vertexShader);
    return &pipelines.emplace(colorPipeline, PrepassPipelineEntry{ CreateGraphicsPipeline(state, true), lean }).first->second;
}

static void PrepassBeginFrame()
{
    auto& lists = g_prepassLists[g_frame];
    if (lists.split)
    {
        // The slot's last frame ended in its third list, which begins this one; the one it began with can end it.
        std::swap(lists.before, lists.after);
        lists.split = false;
    }

    if (g_prepass.draws != 0)
    {
        g_prepassDraws = g_prepass.draws;
        g_prepassUnknown = g_prepass.unknown;
    }
    PrepassCollect();
    BoundsBeginFrame();

    const bool failed = g_prepass.failed;
    g_prepass = {};
    g_prepass.failed = failed;
    g_prepassOpen = false;
    g_prepassDepthImage = nullptr;
    g_prepassPass = UINT32_MAX;
    g_boundScenePipeline = nullptr;
    g_sceneZcullImage = nullptr;
    g_sceneClearedDepth = nullptr;

    g_sceneFrame = std::max(1u, g_sceneFrame + 1);
    g_sceneReflectionKept = nullptr;
    if (g_scene.shadowCensus)
        SceneShadowCensusFrame();
}

static uint32_t PrepassFrameLists(const RenderCommandList* last, const RenderCommandList* lists[3])
{
    uint32_t count = 0;
    const auto& frame = g_prepassLists[g_frame];
    if (frame.split)
    {
        lists[count++] = frame.before.get();
        lists[count++] = frame.depth.get();
    }
    lists[count++] = last;
    return count;
}

static void PrepassClose(ScenePrepassClose why)
{
    if (!g_prepassOpen)
        return;

    g_prepassOpen = false;
    g_prepassDepthImage = nullptr;
    g_prepass.joins = g_prepass.counts = g_prepass.markFresh = false;
    g_sceneCounters.prepassCloses[why]++;

    // Ending the list marks the depth buffer as one to decompress before it is read (plume, depthResolveLazy). The frame's list has the
    // same buffer bound and says so itself later: bound there again, it takes that mark over, and it is not decompressed twice.
    // The two lists are recorded side by side but plume's note of what was sampled since the last wait follows the recording: told that
    // it knows nothing, it waits once more at the next barrier instead of once too few.
    g_prepassLists[g_frame].depth->end();
    plume::Deko3DSampleMarksNow().Unknown();
    if (g_framebuffer != nullptr)
        g_commandLists[g_frame]->setFramebuffer(g_framebuffer);
}

// Whether the scene's pass, whose depth buffer has just been cleared, may have a pre-pass from this draw on.
static bool PrepassMayOpen(const GuestSurface* renderTarget, const GuestSurface* depthStencil)
{
    if (!g_scene.depthPrepass || g_prepass.done || g_prepass.failed || g_coverageFixup.pending || renderTarget == nullptr ||
        depthStencil == nullptr || g_framebuffer == nullptr || renderTarget->width != depthStencil->width ||
        renderTarget->height != depthStencil->height || renderTarget->sampleCount != depthStencil->sampleCount ||
        depthStencil->texture != g_sceneClearedDepth)
    {
        return false;
    }

    // Equal depths have to pass (scene_rules.h).
    if (g_pipelineState.zFunc != RenderComparisonFunction::GREATER_EQUAL && g_pipelineState.zFunc != RenderComparisonFunction::LESS_EQUAL)
        return false;

    return scene_rules::PrepassPassLargeEnough(depthStencil->width, depthStencil->height, SceneTargetWidth(), SceneTargetHeight());
}

static RenderFramebuffer* DepthOnlyFramebuffer(GuestSurface* depthStencil)
{
    auto& framebuffer = depthStencil->framebuffers[nullptr];
    if (framebuffer == nullptr)
    {
        RenderFramebufferDesc desc;
        desc.depthAttachment = depthStencil->texture;
        framebuffer = g_device->createFramebuffer(desc);
    }
    return framebuffer.get();
}

static void BindSceneTables(RenderCommandList* commandList)
{
    commandList->setGraphicsPipelineLayout(g_pipelineLayout.get());
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 1);
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 2);
    commandList->setGraphicsDescriptorSet(g_samplerDescriptorSet.get(), 3);
}

// Ends the frame's list here and goes on in the third one, with the pre-pass's open beside it. The draw's targets are bound and its
// barriers recorded, in the list that ends.
static bool PrepassOpen(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& lists = g_prepassLists[g_frame];
    if (lists.depth == nullptr)
        lists.depth = g_queue->createCommandList();
    if (lists.after == nullptr)
        lists.after = g_queue->createCommandList();

    RenderFramebuffer* const depthOnly = DepthOnlyFramebuffer(depthStencil);
    if (lists.depth == nullptr || lists.after == nullptr || depthOnly == nullptr)
    {
        g_prepass.failed = true;
        return false;
    }

    // SwitchDeko3DPushConstants: without a buffer of its own the pre-pass's draws would read the constants of the last draw before it.
    g_prepassConstants.BeginList(g_device.get());
    if (g_pushedConstants.On() && !g_prepassConstants.On())
    {
        g_prepass.failed = true;
        return false;
    }

    g_commandLists[g_frame]->end();
    std::swap(lists.before, g_commandLists[g_frame]);
    std::swap(g_commandLists[g_frame], lists.after);
    lists.split = true;

    RenderCommandList* const depth = lists.depth.get();
    RenderCommandList* const frame = g_commandLists[g_frame].get();
    depth->begin();
    frame->begin();

    // The pass profiler: a pass for each of the two, their first timestamps in their own lists.
    if (g_passProfilerEnabled)
    {
        PassProfilerPass pass{};
        pass.width = depthStencil->width;
        pass.height = depthStencil->height;
        pass.samples = uint32_t(depthStencil->sampleCount);
        pass.depthFormat = depthStencil->format;
        pass.kind = PASS_PROFILER_DEPTH_PREPASS;
        g_prepassPass = PassProfilerOpen(pass, depth);
        PassProfilerFramebuffer(renderTarget, depthStencil);
    }

    BindSceneTables(depth);
    depth->setFramebuffer(depthOnly);
    BindSceneTables(frame);
    frame->setFramebuffer(g_framebuffer);

    // The frame's new list knows nothing of the state: everything is bound again, the constants where they are.
    const DirtyStates before = g_dirtyStates;
    g_dirtyStates = DirtyStates(true);
    g_dirtyStates.renderTargetAndDepthStencil = before.renderTargetAndDepthStencil;
    g_dirtyStates.vertexShaderConstants = before.vertexShaderConstants;
    g_dirtyStates.pixelShaderConstants = before.pixelShaderConstants;
    g_dirtyStates.sharedConstants = before.sharedConstants;
    g_constantsUboBinding.boundSet = nullptr;
    FlushViewport();

    g_prepass.color = renderTarget->texture;
    g_prepass.zFunc = g_pipelineState.zFunc;
    g_prepass.done = true;
    g_prepassDepthImage = depthStencil->texture;
    g_prepassOpen = true;
    g_sceneCounters.prepassGroups++;

    if (g_scene.depthPrepassPixelsPerIndex > 0 && scene_rules::PrepassMeasuresFrame(g_sceneFrame - g_prepassMeasuredFrame, g_prepassDraws, g_prepassUnknown))
    {
        auto& measure = g_prepassMeasures[g_frame];
        if (measure.pool == nullptr)
            measure.pool = g_device->createQueryPool(PrepassMeasure::MARKS);
        if (measure.pool != nullptr)
        {
            g_prepass.measures = true;
            g_prepassMeasuredFrame = g_sceneFrame;
            g_sceneCounters.prepassMeasures++;
        }
    }
    return true;
}

// In the draw's flush, its targets bound and its barriers recorded: what the draw is to the pre-pass.
static void PrepassBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    g_prepass.joins = g_prepass.counts = false;
    const bool markFresh = std::exchange(g_prepass.markFresh, false);
    if (!g_prepassOpen && !PrepassMayOpen(renderTarget, depthStencil))
        return;

    const auto& state = g_pipelineState;
    const GuestShader* const vertexShader = state.vertexShader;
    const GuestShader* const pixelShader = state.pixelShader;

    scene_rules::PrepassDraw draw{};
    draw.sameColor = renderTarget != nullptr && (!g_prepassOpen || renderTarget->texture == g_prepass.color);
    draw.noDepthBuffer = depthStencil == nullptr;
    draw.sameDepth = depthStencil != nullptr && (!g_prepassOpen || depthStencil->texture == g_prepassDepthImage);
    draw.writesDepth = depthStencil != nullptr && state.zEnable && state.zWriteEnable;
    draw.groupTest = !g_prepassOpen || state.zFunc == g_prepass.zFunc;
    if (renderTarget != nullptr)
    {
        const uint32_t channels = FormatChannelMask(renderTarget->format);
        draw.replacesColor = channels != 0 && (state.colorWriteEnable & channels) == channels &&
            (!state.alphaBlendEnable || BlendIgnoresDestination(state, renderTarget->format));
    }
    draw.plainPixels = pixelShader != nullptr && pixelShader->removableInDepthOnlyPass.load(std::memory_order_acquire);
    draw.alphaTested = state.enableAlphaToCoverage ||
        (state.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0;
    draw.readsInVertex = vertexShader == nullptr || vertexShader->shaderCacheEntry == nullptr ||
        (vertexShader->shaderCacheEntry->textureSlotsRead & 0xFFFF) != 0;
    draw.fromBuffers = g_currentDrawVertices.data == nullptr;

    const scene_rules::PrepassRole role = g_coverageFixup.pending ? scene_rules::PrepassRole::Breaks : scene_rules::PrepassRoleOf(draw);
    if (role == scene_rules::PrepassRole::Breaks)
    {
        PrepassClose(draw.sameColor && (draw.sameDepth || draw.noDepthBuffer) ? PREPASS_CLOSE_STATE : PREPASS_CLOSE_TARGETS);
        return;
    }

    if (role == scene_rules::PrepassRole::Stays)
    {
        if (!g_prepassOpen && g_scene.depthPrepassWholePass && scene_rules::PrepassMayBeginWith(draw, role))
            PrepassOpen(renderTarget, depthStencil);
        if (g_prepassOpen && draw.writesDepth)
        {
            g_sceneCounters.prepassStays++;
            g_prepass.counts = g_scene.depthPrepassPixelsPerIndex > 0;
        }
    }
    else
    {
        if (!g_prepassOpen && !PrepassOpen(renderTarget, depthStencil))
            return;

        g_prepass.joins = true;
        g_prepass.counts = g_scene.depthPrepassPixelsPerIndex > 0;
    }

    if (g_prepass.counts && g_prepass.measures)
        PrepassMarkBefore(markFresh);
}

// The draw's streams and index buffer, before its flush forgets what changed: the pre-pass's list may not have had the last draws.
static void PrepassNoteStreams()
{
    if (!g_prepassOpen)
        return;

    if (g_dirtyStates.vertexStreamFirst <= g_dirtyStates.vertexStreamLast)
    {
        g_prepass.streamFirst = std::min<uint32_t>(g_prepass.streamFirst, g_dirtyStates.vertexStreamFirst);
        g_prepass.streamLast = std::max<uint32_t>(g_prepass.streamLast, g_dirtyStates.vertexStreamLast);
    }
    if (g_dirtyStates.indices)
        g_prepass.indicesSet = false;
}

// After the draw's flush: the same draw into the pre-pass, if it joins. `indexed`: `start` is its first index, else its first vertex.
static void PrepassDraw(bool indexed, uint32_t count, uint32_t instances, uint32_t start, int32_t baseVertex)
{
    if (!g_prepassOpen || (!g_prepass.joins && !g_prepass.counts))
        return;

    const bool joins = std::exchange(g_prepass.joins, false);
    const bool hides = !std::exchange(g_prepass.counts, false) || PrepassHides(indexed, count, instances, start, baseVertex, joins);
    if (!joins)
        return;

    if (!scene_rules::PrepassDrawWorthIt(count, g_scene.depthPrepassMaxIndices))
    {
        g_sceneCounters.prepassTooLarge++;
        return;
    }
    if (!hides)
    {
        g_sceneCounters.prepassHidesLittle++;
        return;
    }

    RenderCommandList* const commandList = g_prepassLists[g_frame].depth.get();
    auto& bound = g_prepass;
    bool positions = false;
    const LeanStream* const stream = indexed && instances == 1 ? LeanStreamOfPrepassDraw(count, start, baseVertex, positions) : nullptr;
    if (g_boundScenePipeline != bound.colorPipeline || positions != bound.positionStream)
    {
        const PrepassPipelineEntry* const entry = g_boundScenePipeline != nullptr ?
            PrepassPipeline(g_boundScenePipeline, positions ? stream : nullptr) : nullptr;
        RenderPipeline* const pipeline = entry != nullptr ? entry->pipeline.get() : nullptr;
        if (pipeline == nullptr)
        {
            g_sceneCounters.prepassNoPipeline++;
            return;
        }

        if (pipeline != bound.pipeline)
        {
            commandList->setPipeline(pipeline);
            bound.pipeline = pipeline;
        }
        bound.lean = entry->lean;
        bound.colorPipeline = g_boundScenePipeline;
        bound.positionStream = positions;
    }

    RenderViewport viewport = g_viewport;
    if (viewport.minDepth > viewport.maxDepth)
        std::swap(viewport.minDepth, viewport.maxDepth);
    if (!bound.viewportSet || memcmp(&viewport, &bound.viewport, sizeof(viewport)) != 0)
    {
        commandList->setViewports(viewport);
        bound.viewport = viewport;
        bound.viewportSet = true;
    }

    const RenderRect scissor = g_scissorTestEnable ? g_scissorRect : RenderRect(g_viewport.x, g_viewport.y, g_viewport.x + g_viewport.width,
        g_viewport.y + g_viewport.height);
    if (!bound.scissorSet || memcmp(&scissor, &bound.scissor, sizeof(scissor)) != 0)
    {
        commandList->setScissors(scissor);
        bound.scissor = scissor;
        bound.scissorSet = true;
    }

    if (g_capabilities.dynamicDepthBias && (!bound.biasSet || bound.depthBias != g_depthBias ||
        bound.slopeScaledDepthBias != g_slopeScaledDepthBias))
    {
        commandList->setDepthBias(g_depthBias, 0.0f, g_slopeScaledDepthBias);
        bound.depthBias = g_depthBias;
        bound.slopeScaledDepthBias = g_slopeScaledDepthBias;
        bound.biasSet = true;
    }

    if (g_prepassConstants.On())
    {
        // All a vertex shader reads of the shared block is its float4 16 (one that reads textures does not join).
        SharedConstants shared{};
        shared.booleans = g_sharedConstants.booleans;
        shared.swappedTexcoords = g_sharedConstants.swappedTexcoords;
        shared.halfPixelOffsetX = g_sharedConstants.halfPixelOffsetX;
        shared.halfPixelOffsetY = g_sharedConstants.halfPixelOffsetY;
        g_sceneCounters.prepassConstantBytes += g_prepassConstants.Push(commandList, g_vertexShaderConstants,
            ConstantBytesToUpload(g_pipelineState.vertexShader, sizeof(g_vertexShaderConstants)), g_pixelShaderConstants, 0, &shared, true,
            !bound.constantsBound);
        bound.constantsBound = true;
    }
    else
    {
        memcpy(bound.constants.sets, g_constantsUboBinding.sets, sizeof(bound.constants.sets));
        memcpy(bound.constants.offsets, g_constantsUboBinding.offsets, sizeof(bound.constants.offsets));
        bound.constants.Bind(commandList);
    }

    if (stream != nullptr)
    {
        // It begins with the draw's first index, and has its base in it. The next draw that is not from one binds the game's again.
        LeanBindPrepassStream(commandList, *stream);
        bound.streamFirst = 0;
        bound.indicesSet = false;
        start = 0;
        baseVertex = 0;
    }
    else if (bound.streamFirst <= bound.streamLast)
    {
        commandList->setVertexBuffers(bound.streamFirst, g_vertexBufferViews + bound.streamFirst, bound.streamLast - bound.streamFirst + 1,
            g_inputSlots + bound.streamFirst);
        bound.streamFirst = 255;
        bound.streamLast = 0;
    }

    if (stream == nullptr && !bound.indicesSet && g_indexBufferView.buffer.ref != nullptr)
    {
        commandList->setIndexBuffer(&g_indexBufferView);
        bound.indicesSet = true;
    }

    if (indexed)
        commandList->drawIndexedInstanced(count, instances, start, baseVertex, 0);
    else
        commandList->drawInstanced(count, instances, start, 0);

    g_sceneCounters.prepassDraws++;
    g_sceneCounters.prepassLeanDraws += bound.lean;
    g_sceneCounters.prepassVertices += uint64_t(count) * instances;
    if (g_passProfilerEnabled && g_prepassPass < g_passProfilerFrames[g_frame].passes.size())
        g_passProfilerFrames[g_frame].passes[g_prepassPass].draws++;
}
