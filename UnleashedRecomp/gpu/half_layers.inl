// SwitchHalfSizeLayers: blended layers drawn into a target of half the scene's size each way and laid over it once
// (renut-ultimate's ports 1767 and 1953, gpu/render/half_layers.cpp, from svr2007-nx, seaman-271). The rules are in scene_rules.h.
// Included by video.cpp, after scene_passes.inl; the render thread's.
//
// The draw's flush goes on as if it drew into the scene (barriers, framebuffer, dirty states); only what the command list has bound is
// another: the small framebuffer, the small viewport, a pipeline that keeps the scene's share in the alpha. Whatever else touches the
// scene's colour ends the pass first (AddBarrier, a clear, a resolve, a draw that is no layer, the frame's end).

#include "shader/deko3d/half_layers_depth_ps.h"
#include "shader/deko3d/half_layers_over_ps.h"

struct HalfLayers
{
    bool failed = false;
    bool draws = false;                        // the draw being flushed goes to the small target
    RenderPipeline* pipeline = nullptr;        // and with this one
    GuestSurface* scene = nullptr;             // the pass is open
    const GuestSurface* sceneDepth = nullptr;
    const RenderFramebuffer* bound = nullptr;  // the game's framebuffer when the small one was bound over it
    scene_rules::HalfLayerGate gate;

    std::unique_ptr<RenderShader> depthShader, overShader;
    std::unique_ptr<RenderPipeline> depthPipeline, overPipeline;
    std::unique_ptr<RenderSampler> sampler;
    RenderFormat overFormat = RenderFormat::UNKNOWN;

    struct Targets
    {
        std::unique_ptr<RenderTexture> color, depth;
        std::unique_ptr<RenderFramebuffer> framebuffer, depthOnly; // (go before their images)
        uint32_t width = 0, height = 0;
        RenderFormat format = RenderFormat::UNKNOWN;
        RenderTextureLayout layout = RenderTextureLayout::UNKNOWN; // the colour's
    };
    Targets targets;
    std::vector<Targets> retired[NUM_FRAMES]; // the frames still on the GPU may use them
    uint32_t slot = 0;                         // the colour's place in the texture table
};
static HalfLayers g_halfLayers;

// The game's pipelines with the alpha blended as "what is left of the scene".
static ankerl::unordered_dense::map<const RenderPipeline*, std::unique_ptr<RenderPipeline>> g_halfLayerPipelines;

static constexpr uint32_t HALF_LAYERS_SAMPLER = SAMPLER_DESCRIPTOR_SIZE - 16; // (-1 to -3: CMAA2's and MAKO's)

static void HalfLayersBeginFrame()
{
    g_halfLayers.retired[g_frame].clear();
    g_halfLayers.draws = false;
}

static bool HalfLayersFail(const char* what)
{
    g_halfLayers.failed = true;
    fprintf(stderr, "[half-size layers] %s could not be made: the layers are drawn whole\n", what);
    return false;
}

static bool HalfLayersMakePasses(RenderFormat format)
{
    auto& h = g_halfLayers;
    if (h.overPipeline != nullptr)
        return h.overFormat == format; // One format a run; layers of another are drawn whole.

    h.depthShader = g_device->createShader(g_half_layers_depth_ps, sizeof(g_half_layers_depth_ps), "main", RenderShaderFormat::DEKO3D);
    h.overShader = g_device->createShader(g_half_layers_over_ps, sizeof(g_half_layers_over_ps), "main", RenderShaderFormat::DEKO3D);

    RenderSamplerDesc samplerDesc;
    samplerDesc.addressU = samplerDesc.addressV = samplerDesc.addressW = RenderTextureAddressMode::CLAMP;
    h.sampler = g_device->createSampler(samplerDesc);
    if (h.depthShader == nullptr || h.overShader == nullptr || h.sampler == nullptr)
        return HalfLayersFail("the shaders");
    g_samplerDescriptorSet->setSampler(HALF_LAYERS_SAMPLER, h.sampler.get());

    RenderGraphicsPipelineDesc desc;
    desc.pipelineLayout = g_imPipelineLayout.get();
    desc.vertexShader = g_copyShader.get();
    desc.pixelShader = h.depthShader.get();
    desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    desc.cullMode = RenderCullMode::NONE;
    desc.depthFunction = RenderComparisonFunction::ALWAYS;
    desc.depthEnabled = true;
    desc.depthWriteEnabled = true;
    desc.depthTargetFormat = RenderFormat::D32_FLOAT;
    h.depthPipeline = g_device->createGraphicsPipeline(desc);

    desc = {};
    desc.pipelineLayout = g_imPipelineLayout.get();
    desc.vertexShader = g_copyShader.get();
    desc.pixelShader = h.overShader.get();
    desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
    desc.cullMode = RenderCullMode::NONE;
    desc.renderTargetCount = 1;
    desc.renderTargetFormat[0] = format;
    desc.renderTargetBlend[0] = RenderBlendDesc::Copy(); // (its source factor is one, its operation adds)
    desc.renderTargetBlend[0].blendEnabled = true;
    desc.renderTargetBlend[0].dstBlend = RenderBlend::SRC_ALPHA; // scene * alpha + colour
    desc.renderTargetBlend[0].renderTargetWriteMask = 0x7;       // The scene's own alpha is left as it was.
    std::unique_ptr<RenderPipeline> over = g_device->createGraphicsPipeline(desc);

    if (h.depthPipeline == nullptr || over == nullptr || !plume::Deko3DPipelineValid(h.depthPipeline.get()) ||
        !plume::Deko3DPipelineValid(over.get()))
    {
        return HalfLayersFail("the passes");
    }

    h.overPipeline = std::move(over);
    h.overFormat = format;
    return true;
}

static bool HalfLayersMakeTargets(uint32_t width, uint32_t height, RenderFormat format)
{
    auto& h = g_halfLayers;
    if (h.targets.framebuffer != nullptr && h.targets.width == width && h.targets.height == height && h.targets.format == format)
        return true;

    // (Its slot in the texture table as well: a frame still on the GPU may sample the old image.)
    if (h.targets.color != nullptr)
    {
        g_handOverDescriptors[g_frame].push_back(h.slot);
        h.retired[g_frame].push_back(std::move(h.targets));
    }

    auto& t = h.targets;
    t = {};
    t.color = g_device->createTexture(RenderTextureDesc::ColorTarget(width, height, format));
    t.depth = g_device->createTexture(RenderTextureDesc::DepthTarget(width, height, RenderFormat::D32_FLOAT));
    if (t.color == nullptr || t.depth == nullptr)
        return HalfLayersFail("the small target");

    const RenderTexture* color = t.color.get();
    RenderFramebufferDesc desc;
    desc.depthAttachment = t.depth.get();
    t.depthOnly = g_device->createFramebuffer(desc);
    desc.colorAttachments = &color;
    desc.colorAttachmentsCount = 1;
    t.framebuffer = g_device->createFramebuffer(desc);
    if (t.framebuffer == nullptr || t.depthOnly == nullptr)
        return HalfLayersFail("the small target");

    h.slot = g_textureDescriptorAllocator.allocate();
    SetTextureDescriptor(g_textureDescriptorSet, h.slot, t.color.get(), width, height, RenderTextureLayout::SHADER_READ);
    g_commandLists[g_frame]->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(t.depth.get(), RenderTextureLayout::DEPTH_WRITE));

    t.width = width;
    t.height = height;
    t.format = format;
    fprintf(stderr, "[half-size layers] a target of %ux%u\n", width, height);
    return true;
}

static void HalfLayersMove(RenderTextureLayout layout)
{
    auto& t = g_halfLayers.targets;
    if (t.layout != layout)
        g_commandLists[g_frame]->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(t.color.get(), layout));
    t.layout = layout;
}

// A full-screen pass of its own, with one texture.
static void HalfLayersPass(const RenderFramebuffer* framebuffer, const RenderPipeline* pipeline, uint32_t texture, uint32_t width,
    uint32_t height, uint32_t sceneWidth, uint32_t sceneHeight)
{
    RenderCommandList* const commandList = g_commandLists[g_frame].get();
    const float constants[8] = { 1.0f / float(sceneWidth), 1.0f / float(sceneHeight) };
    const uint32_t bound = texture | (HALF_LAYERS_SAMPLER << 20);

    commandList->setGraphicsPipelineLayout(g_imPipelineLayout.get());
    commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
    commandList->setGraphicsDescriptorSet(g_samplerDescriptorSet.get(), 1);
    commandList->setFramebuffer(framebuffer);
    commandList->setViewports(RenderViewport(0.0f, 0.0f, float(width), float(height)));
    commandList->setScissors(RenderRect(0, 0, int32_t(width), int32_t(height)));
    commandList->setPipeline(pipeline);
    commandList->setGraphicsPushConstants(0, constants, 0, sizeof(constants));
    plume::Deko3DBindFragmentTextures(commandList, 0, &bound, 1);
    commandList->drawInstanced(3, 1, 0, 0);

    BindSceneTables(commandList);
    RestoreStateAfterOwnPass();
}

static bool HalfLayersOpen(GuestSurface* scene, GuestSurface* depth)
{
    auto& h = g_halfLayers;
    const uint32_t width = scene_rules::Half(scene->width), height = scene_rules::Half(scene->height);
    if (!HalfLayersMakePasses(scene->format) || !HalfLayersMakeTargets(width, height, scene->format))
        return false;

    // The scene's depth is sampled (it is no attachment of the passes from here to the end): decompressed, if it is not yet.
    PrepassClose(PREPASS_CLOSE_READ);
    RenderCommandList* const commandList = g_commandLists[g_frame].get();
    const RenderTextureLayout depthLayout = depth->layout;
    const bool moves = depthLayout != RenderTextureLayout::DEPTH_READ && depthLayout != RenderTextureLayout::SHADER_READ;
    if (moves)
    {
        SceneNoteDepthBound(depth->texture);
        commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(depth->texture, RenderTextureLayout::SHADER_READ));
    }
    HalfLayersMove(RenderTextureLayout::COLOR_WRITE);

    if (g_passProfilerEnabled)
    {
        PassProfilerPass pass{};
        pass.width = width;
        pass.height = height;
        pass.samples = 1;
        pass.colorFormat = scene->format;
        pass.depthFormat = RenderFormat::D32_FLOAT;
        PassProfilerOpen(pass);
    }

    SceneNoteDepthBound(h.targets.depth.get());
    HalfLayersPass(h.targets.depthOnly.get(), h.depthPipeline.get(), depth->descriptorIndex, width, height, scene->width, scene->height);
    if (moves)
        commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(depth->texture, depthLayout));

    commandList->setFramebuffer(h.targets.framebuffer.get());
    commandList->clearColor(0, RenderColor(0.0f, 0.0f, 0.0f, 1.0f));

    h.scene = scene;
    h.sceneDepth = depth;
    h.bound = g_framebuffer;
    g_halfLayersScene = scene->texture;
    g_sceneCounters.halfLayerPasses++;
    return true;
}

static void HalfLayersClose()
{
    auto& h = g_halfLayers;
    if (h.scene == nullptr)
        return;

    GuestSurface* const scene = std::exchange(h.scene, nullptr);
    h.sceneDepth = nullptr;
    h.draws = false;
    g_halfLayersScene = nullptr;

    // The scene without a depth buffer (SetFramebuffer's key for that).
    auto& framebuffer = scene->framebuffers[scene->texture];
    if (framebuffer == nullptr)
    {
        const RenderTexture* color = scene->texture;
        RenderFramebufferDesc desc;
        desc.colorAttachments = &color;
        desc.colorAttachmentsCount = 1;
        framebuffer = g_device->createFramebuffer(desc);
    }

    HalfLayersMove(RenderTextureLayout::SHADER_READ);
    if (g_passProfilerEnabled)
        PassProfilerFramebuffer(scene, nullptr);
    if (framebuffer != nullptr)
    {
        HalfLayersPass(framebuffer.get(), h.overPipeline.get(), h.slot, scene->width, scene->height, scene->width, scene->height);
    }
    if (g_framebuffer != nullptr)
        g_commandLists[g_frame]->setFramebuffer(g_framebuffer);
    SceneNoteDepthBound(nullptr);
}

static RenderPipeline* HalfLayerPipeline(const RenderPipeline* pipeline)
{
    const auto found = g_halfLayerPipelines.find(pipeline);
    if (found != g_halfLayerPipelines.end())
        return found->second.get();

    PipelineState state;
    if (!FindBoundPipelineState(pipeline, state))
        return nullptr;

    state.srcBlendAlpha = RenderBlend::ZERO;
    state.destBlendAlpha = state.destBlend == RenderBlend::ONE ? RenderBlend::ONE : RenderBlend::INV_SRC_ALPHA;
    state.blendOpAlpha = RenderBlendOperation::ADD;
    state.colorWriteEnable = uint32_t(RenderColorWriteEnable::ALL);

    auto made = CreateGraphicsPipeline(state);
    if (made != nullptr && !plume::Deko3DPipelineValid(made.get()))
        made = nullptr;
    return g_halfLayerPipelines.emplace(pipeline, std::move(made)).first->second.get();
}

static bool IsHalfSizeLayer(const GuestSurface* renderTarget, const GuestSurface* depthStencil)
{
    const auto& state = g_pipelineState;
    if (!SceneShaderListed(g_scene.halfSizeLayers, state.pixelShader) || renderTarget == nullptr || depthStencil == nullptr)
        return false;

    scene_rules::LayerDraw draw{};
    draw.listed = true;
    draw.adds = state.alphaBlendEnable && state.blendOp == RenderBlendOperation::ADD && !state.enableAlphaToCoverage &&
        (state.srcBlend == RenderBlend::ONE || state.srcBlend == RenderBlend::SRC_COLOR || state.srcBlend == RenderBlend::INV_SRC_COLOR ||
        state.srcBlend == RenderBlend::SRC_ALPHA || state.srcBlend == RenderBlend::INV_SRC_ALPHA);
    draw.keepsOrCovers = state.destBlend == RenderBlend::ONE || state.destBlend == RenderBlend::INV_SRC_ALPHA;
    draw.writesColor = (state.colorWriteEnable & 0x7) == 0x7;
    draw.triangles = state.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_LIST ||
        state.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_STRIP || state.primitiveTopology == RenderPrimitiveTopology::TRIANGLE_FAN;
    draw.testsDepth = state.zEnable && depthStencil->width == renderTarget->width && depthStencil->height == renderTarget->height &&
        depthStencil->sampleCount == RenderSampleCount::COUNT_1;
    draw.writesDepth = state.zWriteEnable;
    draw.plainTarget = renderTarget->sampleCount == RenderSampleCount::COUNT_1 && renderTarget->width >= 640 && renderTarget->height >= 360 &&
        (renderTarget->format == RenderFormat::R16G16B16A16_FLOAT || renderTarget->format == RenderFormat::R8G8B8A8_UNORM);
    return scene_rules::HalfSizeLayer(draw);
}

// In the draw's flush, the game's targets bound and its barriers recorded, before its viewport.
static void HalfLayersBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& h = g_halfLayers;
    h.draws = false;

    const bool layer = !h.failed && !g_coverageFixup.pending && IsHalfSizeLayer(renderTarget, depthStencil);
    if (h.scene != nullptr && (!layer || renderTarget != h.scene || depthStencil != h.sceneDepth))
        HalfLayersClose();
    if (!layer)
        return;

    h.gate.Layer(g_sceneFrame, g_scene.halfSizeLayersFrom);
    if (h.scene == nullptr && !h.gate.MayOpen())
        return;

    // (Found again at the draw's own bind; g_dirtyStates.pipelineState: none is bound for this state yet.)
    const RenderPipeline* const own = g_dirtyStates.pipelineState ? CreateGraphicsPipelineInRenderThread(g_pipelineState) : g_boundScenePipeline;
    RenderPipeline* const pipeline = own != nullptr ? HalfLayerPipeline(own) : nullptr;
    if (pipeline == nullptr)
    {
        HalfLayersClose();
        return;
    }

    RenderCommandList* const commandList = g_commandLists[g_frame].get();
    if (h.scene == nullptr)
    {
        if (!HalfLayersOpen(renderTarget, depthStencil))
        {
            // Whatever was bound on the way is not the game's.
            if (g_framebuffer != nullptr)
                commandList->setFramebuffer(g_framebuffer);
            return;
        }
        h.gate.Opened();
    }
    else if (h.bound != g_framebuffer)
    {
        // The same targets in another framebuffer of the game's (its depth read-only): bound over the small one.
        commandList->setFramebuffer(h.targets.framebuffer.get());
        h.bound = g_framebuffer;
        g_dirtyStates.viewport = true;
        g_dirtyStates.scissorRect = true;
    }

    if (g_dirtyStates.viewport || g_dirtyStates.scissorRect)
    {
        const float x = float(h.targets.width) / float(renderTarget->width), y = float(h.targets.height) / float(renderTarget->height);
        RenderViewport viewport = g_viewport;
        if (viewport.minDepth > viewport.maxDepth)
            std::swap(viewport.minDepth, viewport.maxDepth);
        const RenderRect scissor = g_scissorTestEnable ? g_scissorRect : RenderRect(viewport.x, viewport.y, viewport.x + viewport.width,
            viewport.y + viewport.height);

        commandList->setViewports(RenderViewport(viewport.x * x, viewport.y * y, viewport.width * x, viewport.height * y, viewport.minDepth,
            viewport.maxDepth));
        // Every small pixel it touches.
        commandList->setScissors(RenderRect(int32_t(std::floor(float(scissor.left) * x)), int32_t(std::floor(float(scissor.top) * y)),
            std::min(int32_t(h.targets.width), int32_t(std::ceil(float(scissor.right) * x))),
            std::min(int32_t(h.targets.height), int32_t(std::ceil(float(scissor.bottom) * y)))));
        g_dirtyStates.viewport = false;
        g_dirtyStates.scissorRect = false;
    }

    h.pipeline = pipeline;
    h.draws = true;
    g_sceneCounters.halfLayerDraws++;
}
