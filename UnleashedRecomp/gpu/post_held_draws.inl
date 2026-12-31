// Full-screen draws at the frame's end that are kept with all they need, to be recorded at another time than the game sends them.
// Part of video.cpp (Switch only).

// One full-screen DrawPrimitiveUP into a target without a depth buffer, as it was sent.
struct HeldDraw
{
    PipelineState state;
    SharedConstants shared;
    uint32_t vertexConstants[std::size(g_vertexShaderConstants)];
    uint32_t pixelConstants[std::size(g_pixelShaderConstants)];
    RenderViewport viewport;
    bool scissorTest = false;
    RenderRect scissor;
    // Guest data (big-endian), as in the command.
    uint8_t vertices[256];
    uint32_t vertexCount = 0;
    uint32_t vertexStride = 0;
    uint32_t primitiveType = 0;
    // What the target's edge pixels got first (FinishEdgePixels), and the texture that holds them for Mode::COPY.
    PendingEdgePixels edges;
    const GuestTexture* edgeSource = nullptr;
    // The images its shaders can read, the edges' one included.
    const RenderTexture* inputs[17];
    uint32_t inputCount = 0;
};

// The texture slots a draw with this shader reads; for one of the port's own, those of the game's that it is drawn in place of.
static uint32_t HeldSlotsRead(const GuestShader* shader)
{
    if (shader != nullptr && shader->shaderCacheEntry == nullptr)
    {
        const XXH64_hash_t hash = GameShaderHash(shader);
        const ShaderCacheEntry* const entry = hash != 0 ? FindShaderCacheEntry(hash) : nullptr;
        if (entry != nullptr)
            return entry->textureSlotsRead & 0xFFFF;
    }
    return TextureSlotsRead(shader);
}

static uint32_t HeldSlotsRead()
{
    return HeldSlotsRead(g_pipelineState.vertexShader) | HeldSlotsRead(g_pipelineState.pixelShader);
}

// Keeps the draw being recorded (g_currentDrawVertices) with the state as it is. False: it is not of the kind that can be kept.
static bool KeepDraw(HeldDraw& held)
{
    const CurrentDrawVertices& vertices = g_currentDrawVertices;
    const size_t bytes = size_t(vertices.count) * vertices.stride;
    if (vertices.data == nullptr || bytes == 0 || bytes > sizeof(held.vertices) || g_pipelineState.instancing)
        return false;

    held.state = g_pipelineState;
    held.shared = g_sharedConstants;
    memcpy(held.vertexConstants, g_vertexShaderConstants, sizeof(held.vertexConstants));
    memcpy(held.pixelConstants, g_pixelShaderConstants, sizeof(held.pixelConstants));
    held.viewport = g_viewport;
    held.scissorTest = g_scissorTestEnable;
    held.scissor = g_scissorRect;
    memcpy(held.vertices, vertices.data, bytes);
    held.vertexCount = vertices.count;
    held.vertexStride = vertices.stride;
    held.primitiveType = vertices.primitiveType;
    held.edges = {};
    held.edgeSource = nullptr;

    held.inputCount = 0;
    const uint32_t slots = HeldSlotsRead();
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        const GuestTexture* const texture = g_textures[i];
        if ((slots & (1u << i)) == 0 || texture == nullptr)
            continue;
        // (A multisampled surface's resolve is read itself, and gets its copy at a time of its own.)
        if (texture->recreatedCubeMapTexture != nullptr ||
            (texture->sourceSurface != nullptr && texture->sourceSurface->sampleCount != RenderSampleCount::COUNT_1))
        {
            return false;
        }
        held.inputs[held.inputCount++] = texture->sourceSurface != nullptr ? texture->sourceSurface->texture : texture->texture;
    }
    return true;
}

static bool HeldDrawReads(const HeldDraw& held, const RenderTexture* image)
{
    return image != nullptr && std::find(held.inputs, held.inputs + held.inputCount, image) != held.inputs + held.inputCount;
}

// The game's state while the port records draws of its own with the game's shaders.
struct DrawStateKeeper
{
    PipelineState state = g_pipelineState;
    SharedConstants shared = g_sharedConstants;
    uint32_t vertexConstants[std::size(g_vertexShaderConstants)];
    uint32_t pixelConstants[std::size(g_pixelShaderConstants)];
    GuestTexture* textures[std::size(g_textures)];
    RenderViewport viewport = g_viewport;
    bool scissorTest = g_scissorTestEnable;
    RenderRect scissor = g_scissorRect;
    GuestSurface* renderTarget = g_renderTarget;
    GuestSurface* depthStencil = g_depthStencil;
    RenderVertexBufferView vertexBuffer = g_vertexBufferViews[0];
    RenderInputSlot inputSlot = g_inputSlots[0];
    GuestBuffer* vertexStream = g_vertexStreamBuffers[0];
    RenderIndexBufferView indexBuffer = g_indexBufferView;
    CurrentDrawVertices vertices = g_currentDrawVertices;
    PendingEdgePixels edges = g_pendingEdgePixels;
    LeanStream* leanDraw = std::exchange(g_leanDraw, nullptr);
    bool temporalLive = g_temporal.live;
    bool temporalShifted = g_temporal.shifted;
    DrawNow drawNow = g_drawNow;

    DrawStateKeeper()
    {
        memcpy(vertexConstants, g_vertexShaderConstants, sizeof(vertexConstants));
        memcpy(pixelConstants, g_pixelShaderConstants, sizeof(pixelConstants));
        std::copy_n(g_textures, std::size(g_textures), textures);
        // No slot, no resolve and no shift of the picture has to do with the draws: their words name what they read.
        std::fill_n(g_textures, std::size(g_textures), nullptr);
        g_currentDrawVertices = {};
        g_pendingEdgePixels.mode = PendingEdgePixels::Mode::NONE;
        g_temporal.live = false;
        g_temporal.shifted = false;
    }

    ~DrawStateKeeper()
    {
        g_pipelineState = state;
        g_sharedConstants = shared;
        memcpy(g_vertexShaderConstants, vertexConstants, sizeof(vertexConstants));
        memcpy(g_pixelShaderConstants, pixelConstants, sizeof(pixelConstants));
        std::copy_n(textures, std::size(g_textures), g_textures);
        g_viewport = viewport;
        g_scissorTestEnable = scissorTest;
        g_scissorRect = scissor;
        g_renderTarget = renderTarget;
        g_depthStencil = depthStencil;
        g_vertexBufferViews[0] = vertexBuffer;
        g_inputSlots[0] = inputSlot;
        g_vertexStreamBuffers[0] = vertexStream;
        g_indexBufferView = indexBuffer;
        g_currentDrawVertices = vertices;
        g_pendingEdgePixels = edges;
        g_leanDraw = leanDraw;
        g_temporal.live = temporalLive;
        g_temporal.shifted = temporalShifted;
        g_drawNow = drawNow;
        AllStateIsNew();
    }

    static void AllStateIsNew()
    {
        g_dirtyStates = DirtyStates(true);
        g_pushedConstants.Changed(0, 0, std::size(g_vertexShaderConstants));
        g_pushedConstants.Changed(1, 0, std::size(g_pixelShaderConstants));
#ifdef UNLEASHED_RECOMP_CONSTANTS_UBO
        g_constantsUboBinding.boundSet = nullptr;
#endif
    }
};

// Records a kept draw into `target` (a DrawStateKeeper has the game's state). The images it reads are as they were at its time.
// tileSize: this draw and those of its pass that follow go through the GPU's tiled caching, in tiles that large; 0: not.
static void RecordHeldDraw(const HeldDraw& held, GuestSurface* target, uint32_t tileSize = 0)
{
    g_pipelineState = held.state;
    g_sharedConstants = held.shared;
    memcpy(g_vertexShaderConstants, held.vertexConstants, sizeof(held.vertexConstants));
    memcpy(g_pixelShaderConstants, held.pixelConstants, sizeof(held.pixelConstants));
    g_viewport = held.viewport;
    g_scissorTestEnable = held.scissorTest;
    g_scissorRect = held.scissor;
    g_renderTarget = target;
    g_depthStencil = nullptr;
    g_pendingEdgePixels = held.edges;
    g_currentDrawVertices = { held.vertices, held.vertexCount, held.vertexStride, held.primitiveType };
    DrawStateKeeper::AllStateIsNew();
    FrameLogDraw("held", held.vertexCount, nullptr);

    // As ProcDrawPrimitiveUP.
    auto allocation = g_uploadAllocators[g_frame].allocate<true>(reinterpret_cast<const uint32_t*>(held.vertices), held.vertexCount * held.vertexStride, 0x4);
    g_vertexStreamBuffers[0] = nullptr;
    g_vertexBufferViews[0].size = held.vertexCount * held.vertexStride;
    g_vertexBufferViews[0].buffer = allocation.buffer->at(allocation.offset);
    g_inputSlots[0].stride = held.vertexStride;

    uint32_t indexCount = 0;
    if (held.primitiveType == D3DPT_QUADLIST)
        indexCount = g_quadIndexData.prepare(held.vertexCount);
    else if (!g_capabilities.triangleFan && held.primitiveType == D3DPT_TRIANGLEFAN)
        indexCount = g_triangleFanIndexData.prepare(held.vertexCount);

    FlushRenderStateForRenderThread();
    PassProfilerCountDraw();
    if (tileSize != 0)
        plume::Deko3DTileThisPass(g_commandLists[g_frame].get(), tileSize);
    if (indexCount != 0)
        g_commandLists[g_frame]->drawIndexedInstanced(indexCount, 1, 0, 0, 0);
    else
        g_commandLists[g_frame]->drawInstanced(held.vertexCount, 1, 0, 0);
}

// ---- SwitchPostLastCopy ----------------------------------------------------------------------------------------------------------------
// The game makes its picture in a target of its own, resolves it, and copies the resolve onto the back buffer, texel for texel; the
// interface is drawn over that. Here that target has the swap chain's image in place of its own from the last draw on that
// writes all of it, so that the picture is where it belongs when the copy comes, and the copy is left out.
//
// It starts at that draw only when everything known then allows it (LastCopyMayStart), and which draw it is comes from the frames
// before: the same number of whole overwrites of that target before the copy. When the frame goes on in another way, the target gets
// its own image back with the picture copied into it (GiveBackLastCopy), and nothing of it is seen: one copy as before.
//
// After the copy the interface changes the image, and the target's picture is nowhere. Mostly nobody asks: the next frame writes the
// target anew, and the game resolves it again before it reads the resolve; both are seen in the commands ahead (ScanTextureFuture).
// Before anything else happens to it, or to what the picture was made of, the picture is made again: the kept draws since
// the overwrite, into the target's own image, from the same images with the same constants (RemakeLastCopy). A pause menu's
// background, a fade from the last picture or a frame without a scene thus read what they always did.
struct LastCopy
{
    enum class State
    {
        NONE,     // The target has its own image and its picture in it.
        ATTACHED, // It has the swap chain's image, the picture so far in it.
        LOST      // It has its own image, and the picture is not in it: `draws` make it.
    };
    State state = State::NONE;
    bool busy = false; // Records draws of its own.

    // The target whose resolve the game copied last, and the whole overwrites of it before that copy in the last frame (0: not known).
    GuestSurface* surface = nullptr;
    uint32_t learned = 0;

    // This frame.
    uint32_t overwrites = 0;
    bool copySeen = false;
    bool backBufferUsed = false;

    // The target's own image while it has the other one.
    RenderTexture* ownImage = nullptr;
    RenderTextureLayout ownLayout = RenderTextureLayout::UNKNOWN;
    uint32_t ownDescriptor = 0;

    // The draws into the target since the overwrite, while they can make the picture again.
    HeldDraw draws[3];
    uint32_t drawCount = 0;
    bool remakeable = false;
    const char* cause = nullptr; // Why not (LastCopyCannotBeMadeAgain).
    bool drawDue = false;        // The draw being recorded is to be kept.
    PendingEdgePixels edges;
    const GuestTexture* edgeSource = nullptr;
    const GuestTexture* pendingBefore = nullptr; // The only texture linked to the target when the draw came.

    // Pictures made again or copied back weigh this down; no start while it is high.
    uint32_t debt = 0;

    // The swap chain's images as the target's: what samples them. And the depth buffers bound with them.
    struct SwapImage
    {
        const RenderTexture* image = nullptr;
        std::unique_ptr<RenderTextureView> view;
        uint32_t descriptor = 0;
    };
    SwapImage swapImages[8]; // (The swap chain's, and the two that SwitchFrameGeneration has in their place.)
    GuestSurface* depthBuffers[4]{};

    // Since the last report.
    uint32_t leftOut = 0, givenBack = 0, remade = 0, proven = 0, notReady = 0, depthDraws = 0;
};
static LastCopy g_lastCopy;

static constexpr uint32_t LAST_COPY_DEBT_REMADE = 60, LAST_COPY_DEBT_GIVEN_BACK = 20, LAST_COPY_DEBT_LIMIT = 120;

// Why the copy is made, once a reason.
static bool LastCopyStays(const char* reason)
{
    static const char* s_said[24];
    for (const char*& said : s_said)
    {
        if (said == reason)
            break;
        if (said == nullptr)
        {
            said = reason;
            fprintf(stderr, "[post] the last copy is made: %s\n", reason);
            break;
        }
    }
    return false;
}

// The target has the swap chain's image, and from here on the kept draws would not make its picture again: the game's copy cannot be left
// out in this frame. What did it is told once for each cause and pair of shaders. `written`: an image the picture is made of, if that
// is what changes; `depthStencil`: what the draw being recorded is tested against; `draw`: whether it is a draw that did it.
static void LastCopyCannotBeMadeAgain(const char* cause, const GuestSurface* written, const GuestSurface* depthStencil, bool draw)
{
    auto& last = g_lastCopy;
    if (last.remakeable)
        last.cause = cause;
    last.remakeable = false;

    struct Told
    {
        const char* cause;
        const GuestShader* vertexShader;
        const GuestShader* pixelShader;
    };
    static Told s_told[16];
    static uint32_t s_toldCount = 0;
    const auto& state = g_pipelineState;
    const Told now = { cause, draw ? state.vertexShader : nullptr, draw ? state.pixelShader : nullptr };
    if (s_toldCount == std::size(s_told) || std::any_of(s_told, s_told + s_toldCount, [&](const Told& told)
        { return told.cause == now.cause && told.vertexShader == now.vertexShader && told.pixelShader == now.pixelShader; }))
    {
        return;
    }
    s_told[s_toldCount++] = now;

    const GuestSurface* const target = last.surface;
    fprintf(stderr, "[post] the last copy's picture could not be made again: %s; the picture is target %06X %ux%u format %u, %u draws kept\n", cause,
        FrameLogId(target), target->width, target->height, uint32_t(target->format), last.drawCount);
    if (written != nullptr)
    {
        fprintf(stderr, "[post]   written: surface %06X %ux%u format %u\n", FrameLogId(written), written->width, written->height,
            uint32_t(written->format));
    }
    if (draw)
    {
        fprintf(stderr, "[post]   by the draw: %s %u vs %016llX ps %016llX into %06X mask %X blend %u %u/%u/%u z %u func %u write %u alpha test %u\n",
            g_drawNow.kind, g_drawNow.count, (unsigned long long)DrawProfilerShaderId(state.vertexShader),
            (unsigned long long)DrawProfilerShaderId(state.pixelShader), FrameLogId(g_renderTarget), state.colorWriteEnable,
            uint32_t(state.alphaBlendEnable), uint32_t(state.srcBlend), uint32_t(state.destBlend), uint32_t(state.blendOp), uint32_t(state.zEnable),
            uint32_t(state.zFunc), uint32_t(state.zWriteEnable), uint32_t((state.specConstants & SPEC_CONSTANT_ALPHA_TEST) != 0));
    }
    if (draw && depthStencil != nullptr)
    {
        fprintf(stderr, "[post]   depth buffer: %06X %ux%u%s\n", FrameLogId(depthStencil), depthStencil->width, depthStencil->height,
            depthStencil != g_depthStencil ? " (in place of the one the game bound, which has the same values)" : "");
    }
}

static bool LastCopyHasSwapImage(const GuestSurface* surface)
{
    return g_lastCopy.state == LastCopy::State::ATTACHED && surface == g_lastCopy.surface;
}

// Slots that read the target through one of its resolves: its descriptor is another one now.
static void SetLastCopySlots()
{
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        if (g_textures[i] != nullptr && g_textures[i]->sourceSurface == g_lastCopy.surface)
            SetSurface(i, g_lastCopy.surface);
    }
}

// The target gets its own image back; the swap chain's is the back buffer's alone again.
static void TakeSwapImageBack()
{
    auto& last = g_lastCopy;
    GuestSurface* const surface = last.surface;
    g_backBuffer->layout = surface->layout;
    surface->texture = std::exchange(last.ownImage, nullptr);
    surface->layout = last.ownLayout;
    surface->descriptorIndex = last.ownDescriptor;
    SetLastCopySlots();
    g_dirtyStates.renderTargetAndDepthStencil = true;
}

// ATTACHED: the picture goes into the target's own image after all, by a copy like the one left out.
static void GiveBackLastCopy()
{
    auto& last = g_lastCopy;
    if (last.state != LastCopy::State::ATTACHED)
        return;

    GuestSurface* const surface = last.surface;
    const uint32_t picture = surface->descriptorIndex;
    TakeSwapImageBack();
    last.state = LastCopy::State::NONE;
    last.debt += LAST_COPY_DEBT_GIVEN_BACK;
    last.givenBack++;
    if (!g_commandListOpen)
        return; // (Never: the frame's end gives it back.)

    PrepassClose(PREPASS_CLOSE_STATE);
    HalfLayersClose();
    AddBarrier(g_backBuffer, RenderTextureLayout::SHADER_READ);
    AddBarrier(surface, RenderTextureLayout::COLOR_WRITE);
    FlushBarriers();
    SetFramebuffer(surface, nullptr, true);

    auto& pipeline = g_edgeCopyPipelines[surface->format]; // (A plain copy: FinishEdgePixels makes it the same way.)
    if (pipeline == nullptr)
    {
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_pipelineLayout.get();
        desc.vertexShader = g_copyShader.get();
        desc.pixelShader = g_copyColorShader.get();
        desc.renderTargetFormat[0] = surface->format;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        desc.renderTargetCount = 1;
        pipeline = g_device->createGraphicsPipeline(desc);
    }

    auto& commandList = g_commandLists[g_frame];
    commandList->setPipeline(pipeline.get());
    commandList->setViewports(RenderViewport(0.0f, 0.0f, float(surface->width), float(surface->height), 0.0f, 1.0f));
    commandList->setScissors(RenderRect(0, 0, surface->width, surface->height));
    commandList->setGraphicsPushConstants(0, &picture, 0, sizeof(uint32_t));
    commandList->drawInstanced(g_singleCopyTriangle ? 3 : 6, 1, 0, 0);
    RestoreStateAfterOwnPass();
    if (!surface->destinationTextures.empty())
        AddBarrier(surface, RenderTextureLayout::SHADER_READ);
}

// LOST: the picture is made again in the target's own image.
static void RemakeLastCopy(const char* reason)
{
    auto& last = g_lastCopy;
    if (last.state != LastCopy::State::LOST)
        return;

    last.state = LastCopy::State::NONE;
    last.debt += LAST_COPY_DEBT_REMADE;
    last.remade++;
    LastCopyStays(reason);
    if (!g_commandListOpen)
    {
        fprintf(stderr, "[post] the last picture could not be made again: no command list is open\n");
        return;
    }

    GuestSurface* const surface = last.surface;
    PrepassClose(PREPASS_CLOSE_STATE);
    HalfLayersClose();
    FlushBarriers();

    last.busy = true;
    auto links = std::move(surface->destinationTextures); // They read what is made here.
    surface->destinationTextures.clear();
    {
        const DrawStateKeeper keeper;
        for (uint32_t i = 0; i < last.drawCount; i++)
        {
            HeldDraw& draw = last.draws[i];
            if (draw.edges.mode == PendingEdgePixels::Mode::COPY)
            {
                // The image with the old edges is that texture's now, whose own view may swap channels.
                RenderTextureViewDesc viewDesc;
                viewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
                viewDesc.format = surface->format;
                viewDesc.mipLevels = 1;
                auto view = draw.edgeSource->texture->createTextureView(viewDesc);
                draw.edges.sourceDescriptor = g_textureDescriptorAllocator.allocate();
                SetTextureDescriptor(g_textureDescriptorSet, draw.edges.sourceDescriptor, draw.edgeSource->texture, surface->width, surface->height,
                    RenderTextureLayout::SHADER_READ, view.get(), 1);
                g_handOverViews[g_frame].push_back(std::move(view));
                g_handOverDescriptors[g_frame].push_back(draw.edges.sourceDescriptor);
            }
            RecordHeldDraw(draw, surface);
        }
    }
    surface->destinationTextures = std::move(links);
    last.busy = false;
    if (!surface->destinationTextures.empty())
        AddBarrier(surface, RenderTextureLayout::SHADER_READ);
}

// Whether the draw being recorded writes every pixel of its target, whatever was in it (as TryCoverageHandOver has it).
static bool OverwritesTarget(const GuestSurface* surface, EdgePixels& edges)
{
    const auto& state = g_pipelineState;
    const uint32_t channels = FormatChannelMask(surface->format);
    if (g_currentDrawVertices.data == nullptr || g_coverageFixup.pending || channels == 0 || (state.colorWriteEnable & channels) != channels ||
        (state.alphaBlendEnable && !BlendIgnoresDestination(state, surface->format)) || state.sampleCount != RenderSampleCount::COUNT_1 ||
        surface->sampleCount != RenderSampleCount::COUNT_1)
    {
        return false;
    }

    PipelineState sanitized = state;
    SanitizePipelineState(sanitized);
    return IsExactFullScreenDraw(sanitized, surface, edges);
}

// Whether every resolve of `surface` that waits is written again, or gone, before anything reads it: none of them is linked any more then.
static bool ResolvesAreForgotten(GuestSurface* surface)
{
    for (const GuestTexture* texture : surface->destinationTextures)
    {
        // (All that is left to wait for in this frame: to make the picture again costs more.)
        if (ScanTextureFuture(texture, g_deadCopyWaitBudgetUs) != TextureFuture::DEAD)
            return false;
    }

    for (GuestTexture* texture : surface->destinationTextures)
    {
        FrameLogDeadCopy(surface, texture);
        texture->sourceSurface = nullptr;
        texture->pendingCarried = false;
    }
    surface->destinationTextures.clear();
    return true;
}

// Edge pixels whose centres lie on the left or the top edge of the quad: the GPU's fill rule gives them to it. (Others keep what was there,
// which the target's own image, left behind, would not have.)
static bool EdgesAreCovered(const EdgePixels& edges, const GuestSurface* surface)
{
    return std::all_of(edges.rects, edges.rects + edges.count, [=](const RenderRect& rect)
        {
            // (The first column, and the first row beside it: GetFullScreenCoverage.)
            return rect.top == 0 && ((rect.left == 0 && rect.right == 1) || (rect.bottom == 1 && surface->height > 1));
        });
}

// LOST, before the target is written anew: by a clear, or by a draw that may leave the pixels `edges` as they are, which must be none of the picture's.
static bool LastCopyIsForgotten(const EdgePixels* edges)
{
    if ((edges != nullptr && !EdgesAreCovered(*edges, g_lastCopy.surface)) || !ResolvesAreForgotten(g_lastCopy.surface))
        return false;
    g_lastCopy.state = LastCopy::State::NONE;
    g_lastCopy.proven++;
    return true;
}

// Before something changes or goes: is the picture made of it?
template<typename Uses>
static void LastCopyBeforeChange(Uses&& uses, const char* cause, const GuestSurface* written, bool draw)
{
    auto& last = g_lastCopy;
    if (last.state == LastCopy::State::NONE || !last.remakeable || std::none_of(last.draws, last.draws + last.drawCount, uses))
        return;
    if (last.state == LastCopy::State::LOST)
        RemakeLastCopy("what it was made of is written before the picture is known to be done with");
    else
        LastCopyCannotBeMadeAgain(cause, written, nullptr, draw);
}

static void LastCopyBeforeWrite(const RenderTexture* image, const char* cause, const GuestSurface* written, bool byDraw)
{
    LastCopyBeforeChange([=](const HeldDraw& draw) { return HeldDrawReads(draw, image); }, cause, written, byDraw);
}

// The same for a surface about to be written: its image, and those of its resolves, which are copied or change hands first.
static void LastCopyBeforeWrite(const GuestSurface* surface, const char* cause, bool byDraw)
{
    if (g_lastCopy.state == LastCopy::State::NONE || surface == nullptr)
        return;
    LastCopyBeforeWrite(surface->texture, cause, surface, byDraw);
    for (const GuestTexture* texture : surface->destinationTextures)
        LastCopyBeforeWrite(texture->texture, cause, surface, byDraw);
}

// The target bound with the swap chain's image beside a depth buffer: that one keeps a framebuffer of the two.
static void NoteLastCopyDepthBuffer(GuestSurface* depthStencil)
{
    auto& last = g_lastCopy;
    if (last.state != LastCopy::State::ATTACHED || depthStencil == nullptr || g_renderTarget != last.surface)
        return;
    for (GuestSurface*& known : last.depthBuffers)
    {
        if (known == nullptr)
            known = depthStencil;
        if (known == depthStencil)
            return;
    }
    GiveBackLastCopy();
}

// First thing at every draw (FlushRenderStateForRenderThread), before any resolve or barrier of it.
static void LastCopyBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& last = g_lastCopy;
    if (last.busy)
        return;

    if (std::exchange(last.drawDue, false)) // (Its state is gone: it is not told which.)
        LastCopyCannotBeMadeAgain("the draw before went into it and is of a kind that is not kept", nullptr, nullptr, false);

    if (last.state == LastCopy::State::LOST)
    {
        uint32_t bound = 0;
        for (const GuestTexture* texture : last.surface->destinationTextures)
        {
            for (uint32_t i = 0; i < std::size(g_textures); i++)
                bound |= uint32_t(g_textures[i] == texture) << i;
        }
        if (bound != 0 && (bound & HeldSlotsRead()) != 0)
            RemakeLastCopy("the picture is read after the interface is drawn");

        EdgePixels edges;
        if (last.state == LastCopy::State::LOST && renderTarget == last.surface &&
            !(OverwritesTarget(renderTarget, edges) && LastCopyIsForgotten(&edges)))
        {
            RemakeLastCopy("the target is drawn into, or its resolve is not known to be done with");
        }
    }

    LastCopyBeforeWrite(renderTarget, "a picture it is made of is drawn into", true);
    LastCopyBeforeWrite(depthStencil, "a depth buffer it is made of is bound again", true);
    NoteLastCopyDepthBuffer(depthStencil);

    if (renderTarget == g_backBuffer)
    {
        GiveBackLastCopy(); // (Not the game's copy: that was left out before it came here.)
        last.backBufferUsed = true;
    }
    last.pendingBefore = renderTarget != nullptr && renderTarget == last.surface && renderTarget->destinationTextures.size() == 1 ?
        *renderTarget->destinationTextures.begin() : nullptr;
}

static bool LastCopyMayStart(const GuestSurface* surface, const EdgePixels& edges)
{
    auto& last = g_lastCopy;
    if (!g_post.lastCopy || last.learned == 0 || last.overwrites != last.learned)
        return false;
    if (last.debt >= LAST_COPY_DEBT_LIMIT)
        return LastCopyStays("it was needed after all too often of late (it is tried again)");
    if (last.backBufferUsed)
        return LastCopyStays("the back buffer is used before the picture is done");
    // Brightness, colour correction, a frame dump, SMAA or CMAA2 at the end, or a picture of another size: a texture stands in.
    if (!g_swapChainValid || g_backBuffer->texture != OutputTexture())
        return LastCopyStays("the back buffer is not the swap chain's image");
    if (g_sceneCopyIsFiltered || g_temporal.live)
        return LastCopyStays("the anti-aliasing or the upscaling takes the copy's place");
    if (surface->width != g_backBuffer->width || surface->height != g_backBuffer->height || surface->width != g_swapChain->getWidth() ||
        surface->height != g_swapChain->getHeight() || surface->format != BACKBUFFER_FORMAT)
    {
        return LastCopyStays("the picture has another size or format than the back buffer");
    }
    if (!g_keepResolvesPending || !g_lazyResolves || !CanKeepResolvePending(surface) || !surface->destinationTextures.empty())
        return LastCopyStays("the target's resolves do not wait");
    if (g_waitingGlow.waits)
        return LastCopyStays("the last overwrite has the glow in it");
    if (!EdgesAreCovered(edges, surface))
        return LastCopyStays("the last overwrite may leave pixels at the right or the lower edge");
    // Edge pixels the draw may leave: their old contents are in the texture just handed over, or in the target's own image.
    if (edges.count != 0 && g_pendingEdgePixels.mode == PendingEdgePixels::Mode::COPY && last.pendingBefore == nullptr)
        return LastCopyStays("the old edge pixels are not to be found");
    return true;
}

// Just before the draw's own barriers, its target's resolves made: a whole overwrite is counted, and the last one is where it starts.
static void LastCopyAtDraw(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& last = g_lastCopy;
    if (last.busy || renderTarget == nullptr || renderTarget != last.surface || (!g_post.lastCopy && last.state == LastCopy::State::NONE))
        return;

    EdgePixels edges;
    edges.count = 0;
    if (depthStencil == nullptr && OverwritesTarget(renderTarget, edges))
    {
        last.overwrites++;
        if (last.state == LastCopy::State::ATTACHED)
        {
            // Another one than the last frame's last: the picture starts anew. (Its old edge pixels are in the image itself.)
            last.drawCount = 0;
            last.remakeable = true;
            if (edges.count != 0)
                LastCopyCannotBeMadeAgain("it is written anew except for old edge pixels", nullptr, nullptr, true);
        }
        else if (LastCopyMayStart(renderTarget, edges))
        {
            LastCopy::SwapImage* swapImage = nullptr;
            for (auto& entry : last.swapImages)
            {
                if (entry.image == g_backBuffer->texture || entry.image == nullptr)
                {
                    swapImage = &entry;
                    break;
                }
            }
            if (swapImage == nullptr)
            {
                LastCopyStays("the swap chain has too many images");
                return;
            }
            if (swapImage->image == nullptr)
            {
                RenderTextureViewDesc viewDesc;
                viewDesc.dimension = RenderTextureViewDimension::TEXTURE_2D;
                viewDesc.format = BACKBUFFER_FORMAT;
                viewDesc.mipLevels = 1;
                swapImage->view = g_backBuffer->texture->createTextureView(viewDesc);
                swapImage->descriptor = g_textureDescriptorAllocator.allocate();
                SetTextureDescriptor(g_textureDescriptorSet, swapImage->descriptor, g_backBuffer->texture, renderTarget->width, renderTarget->height,
                    RenderTextureLayout::SHADER_READ, swapImage->view.get(), 1);
                swapImage->image = g_backBuffer->texture;
            }

            last.edges = g_pendingEdgePixels;
            last.edgeSource = last.pendingBefore;
            if (edges.count != 0 && g_pendingEdgePixels.mode == PendingEdgePixels::Mode::NONE)
            {
                // Its own image has them, and still has when the picture is made again.
                AddBarrier(renderTarget, RenderTextureLayout::SHADER_READ);
                g_pendingEdgePixels.mode = PendingEdgePixels::Mode::COPY;
                g_pendingEdgePixels.edges = edges;
                g_pendingEdgePixels.sourceDescriptor = renderTarget->descriptorIndex;
                g_pendingEdgePixels.format = renderTarget->format;
            }

            last.ownImage = renderTarget->texture;
            last.ownLayout = renderTarget->layout;
            last.ownDescriptor = renderTarget->descriptorIndex;
            renderTarget->texture = g_backBuffer->texture;
            renderTarget->layout = g_backBuffer->layout;
            renderTarget->descriptorIndex = swapImage->descriptor;
            g_dirtyStates.renderTargetAndDepthStencil = true;
            last.state = LastCopy::State::ATTACHED;
            last.drawCount = 0;
            last.remakeable = true;
            last.drawDue = true;
            return;
        }
        else if (last.learned != 0 && last.overwrites == last.learned)
        {
            last.notReady++;
        }
    }

    // The game draws a few things over the finished picture that its post-processing is not to touch, tested against the scene's depth. They
    // are part of the picture (they land in the swap chain's image, where the interface goes over them), and of nothing that is kept: the next
    // frame clears that depth buffer before anything shows whether the picture is still wanted. So the copy is not left out in such
    // a frame, though nobody may ever read the picture again: that cannot be known when the copy comes.
    if (depthStencil != nullptr && last.learned != 0 && last.overwrites >= last.learned)
        last.depthDraws++;

    if (last.state == LastCopy::State::ATTACHED)
    {
        last.edges.mode = PendingEdgePixels::Mode::NONE;
        last.edgeSource = nullptr;
        last.drawDue = true;
        if (depthStencil != nullptr)
            LastCopyCannotBeMadeAgain("a draw tested against a depth buffer goes into the finished picture", nullptr, depthStencil, true);
        else if (g_coverageFixup.pending || g_waitingGlow.waits)
            LastCopyCannotBeMadeAgain("a draw with a fix-up or the glow in it goes into the finished picture", nullptr, nullptr, true);
        else if (g_currentDrawVertices.data == nullptr)
            LastCopyCannotBeMadeAgain("a draw from the game's own vertex buffers goes into the finished picture", nullptr, nullptr, true);
    }
}

// A DrawPrimitiveUP is about to be drawn, its state flushed: kept if it is one of the picture's.
static void LastCopyKeepDraw()
{
    auto& last = g_lastCopy;
    if (last.busy || !std::exchange(last.drawDue, false) || !last.remakeable)
        return;

    if (last.drawCount == std::size(last.draws) || !KeepDraw(last.draws[last.drawCount]))
    {
        LastCopyCannotBeMadeAgain(last.drawCount == std::size(last.draws) ? "more draws go into the finished picture than are kept" :
            "a draw into the finished picture has a state that is not kept", nullptr, nullptr, true);
        return;
    }

    HeldDraw& draw = last.draws[last.drawCount++];
    draw.edges = last.edges;
    if (draw.edges.mode == PendingEdgePixels::Mode::COPY)
    {
        draw.edgeSource = last.edgeSource;
        draw.inputs[draw.inputCount++] = last.edgeSource->texture;
    }
    // (A picture that reads itself is made of what is lost.)
    if (HeldDrawReads(draw, last.surface->texture))
        LastCopyCannotBeMadeAgain("a draw into the finished picture reads it", nullptr, nullptr, true);
}

// The same for a draw recorded from what was kept of it.
static void LastCopyKeepHeldDraw(const HeldDraw& held)
{
    auto& last = g_lastCopy;
    if (!std::exchange(last.drawDue, false) || !last.remakeable)
        return;
    if (last.drawCount == std::size(last.draws) || last.edges.mode == PendingEdgePixels::Mode::COPY)
    {
        LastCopyCannotBeMadeAgain("the held tone map goes into the finished picture and cannot be kept for it", nullptr, nullptr, false);
        return;
    }
    last.draws[last.drawCount] = held;
    last.draws[last.drawCount++].edges = last.edges;
}

// The target whose whole picture the draw being recorded copies as it is over the whole back buffer; null for any other draw.
static GuestSurface* LastCopySource()
{
    const auto& state = g_pipelineState;
    const GuestShader* const vertexShader = state.vertexShader;
    const GuestShader* const pixelShader = state.pixelShader;
    constexpr uint32_t PASS_THROUGH = SHADER_FLAG_POSITION_PASS_THROUGH | SHADER_FLAG_TEXCOORD_PASS_THROUGH;
    if (pixelShader == nullptr || pixelShader->shaderCacheEntry == nullptr || (pixelShader->shaderCacheEntry->flags & SHADER_FLAG_PIXEL_COPY) == 0 ||
        vertexShader == nullptr || vertexShader->shaderCacheEntry == nullptr || (vertexShader->shaderCacheEntry->flags & PASS_THROUGH) != PASS_THROUGH ||
        state.alphaBlendEnable || state.colorWriteEnable != uint32_t(RenderColorWriteEnable::ALL) || state.enableAlphaToCoverage ||
        (state.specConstants & (SPEC_CONSTANT_ALPHA_TEST | SPEC_CONSTANT_ALPHA_TO_COVERAGE)) != 0 ||
        state.sampleCount != RenderSampleCount::COUNT_1 || (state.zEnable && g_depthStencil != nullptr))
    {
        return nullptr;
    }

    const uint32_t slot = (pixelShader->shaderCacheEntry->flags >> SHADER_FLAG_COPY_SLOT_SHIFT) & SHADER_FLAG_COPY_SLOT_MASK;
    const GuestTexture* const texture = slot < std::size(g_textures) ? g_textures[slot] : nullptr;
    GuestSurface* const source = texture != nullptr ? texture->sourceSurface : nullptr;
    if (source == nullptr || source == g_backBuffer || source->sampleCount != RenderSampleCount::COUNT_1 || source->format != BACKBUFFER_FORMAT ||
        source->width != g_backBuffer->width || source->height != g_backBuffer->height ||
        g_sharedConstants.texture2DIndices[slot] != source->descriptorIndex)
    {
        return nullptr;
    }

    // A filtering sampler gives the texel itself only in its middle: its weights are in 1/256.
    const RenderSamplerDesc& sampler = g_samplerDescs[slot];
    const bool nearest = sampler.minFilter == RenderFilter::NEAREST && sampler.magFilter == RenderFilter::NEAREST && !sampler.anisotropyEnabled;
    EdgePixels edges;
    if (!MapsOwnTexels(g_currentDrawVertices.data, g_currentDrawVertices.count, g_currentDrawVertices.stride, g_backBuffer, source,
            nearest ? 1.0 / 64.0 : 1.0 / 1024.0) ||
        !GetFullScreenCoverage(g_backBuffer, edges))
    {
        LastCopyStays("it does not take each pixel from its own texel");
        return nullptr;
    }
    return source;
}

// The game's draw into the back buffer that comes: whether it is the copy, and left out.
static bool LastCopyIsLeftOut()
{
    auto& last = g_lastCopy;
    if ((!g_post.lastCopy && last.state != LastCopy::State::ATTACHED) || g_renderTarget != g_backBuffer || last.copySeen)
        return false;

    GuestSurface* const source = LastCopySource();
    if (source == nullptr)
        return false; // (LastCopyBeforeDraw gives the picture back.)

    last.copySeen = true;
    if (last.state == LastCopy::State::LOST)
        return false; // Drawn: it reads the picture, which is made again for it.

    if (last.surface != source)
    {
        GiveBackLastCopy();
        last.surface = source;
        last.learned = last.overwrites = 0;
        return false;
    }

    last.learned = last.overwrites;
    if (last.state != LastCopy::State::ATTACHED)
        return false;

    if (std::exchange(last.drawDue, false))
        LastCopyCannotBeMadeAgain("the draw before went into it and is of a kind that is not kept", nullptr, nullptr, false);
    last.backBufferUsed = true;
    if (last.remakeable && last.drawCount != 0)
    {
        TakeSwapImageBack();
        last.state = LastCopy::State::LOST;
        last.leftOut++;
    }
    else
    {
        // The picture could not be made again: it is copied the other way, which costs what the game's copy does.
        LastCopyStays(!last.remakeable && last.cause != nullptr ? last.cause : "no draw of the picture is kept");
        GiveBackLastCopy();
    }
    return true;
}

// ---- The other commands.

static void LastCopyBeforeClear(uint32_t flags)
{
    auto& last = g_lastCopy;
    if (g_renderTarget == g_backBuffer)
    {
        GiveBackLastCopy();
        last.backBufferUsed = true;
    }
    if (last.state == LastCopy::State::NONE)
        return;

    if ((flags & D3DCLEAR_TARGET) != 0)
    {
        if (last.state == LastCopy::State::LOST && g_renderTarget == last.surface && !LastCopyIsForgotten(nullptr))
            RemakeLastCopy("the target is cleared, and its resolve is not known to be done with");
        if (last.state == LastCopy::State::ATTACHED && g_renderTarget == last.surface)
            LastCopyCannotBeMadeAgain("it is cleared", nullptr, nullptr, false);
    }
    // Whatever is cleared, both are bound for it: an image the kept draws read could not be read as it is any more.
    LastCopyBeforeWrite(g_renderTarget, "a picture it is made of is cleared, or bound for a clear", false);
    LastCopyBeforeWrite(g_depthStencil, "a depth buffer it is made of is cleared, or bound for a clear", false);
    NoteLastCopyDepthBuffer(g_depthStencil);
}

static void LastCopyBeforeResolve(const GuestSurface* surface)
{
    if (surface == g_backBuffer)
        GiveBackLastCopy();
    else if (surface == g_lastCopy.surface)
        RemakeLastCopy("the target is resolved again");
}

static void LastCopyBeforeUpdate(const GuestTexture* texture)
{
    if (g_lastCopy.state == LastCopy::State::NONE)
        return;
    if (texture->sourceSurface == g_lastCopy.surface)
        RemakeLastCopy("its resolve gets an update");
    // (Its source's waiting resolves may all be copied first.)
    LastCopyBeforeWrite(texture->sourceSurface, "a resolve of a picture it is made of gets an update", false);
    LastCopyBeforeWrite(texture->texture, "a texture it is made of gets an update", nullptr, false);
}

static void LastCopyBeforeDestruct(const GuestResource* resource)
{
    auto& last = g_lastCopy;
    switch (resource->type)
    {
    case ResourceType::Texture:
    case ResourceType::VolumeTexture:
        LastCopyBeforeWrite(static_cast<const GuestTexture*>(resource)->texture, "a texture it is made of goes", nullptr, false);
        break;

    case ResourceType::RenderTarget:
    case ResourceType::DepthStencil:
    {
        auto const surface = static_cast<const GuestSurface*>(resource);
        std::replace(std::begin(last.depthBuffers), std::end(last.depthBuffers), const_cast<GuestSurface*>(surface), static_cast<GuestSurface*>(nullptr));
        if (surface == last.surface)
        {
            GiveBackLastCopy();
            if (surface->destinationTextures.empty())
                last.state = LastCopy::State::NONE;
            RemakeLastCopy("the target goes");
            last.surface = nullptr;
            last.learned = 0;
        }
        LastCopyBeforeWrite(surface, "a surface it is made of goes", false);
        break;
    }

    default: // Shaders, vertex declarations.
        LastCopyBeforeChange([=](const HeldDraw& draw) { return draw.state.vertexShader == resource || draw.state.pixelShader == resource ||
            draw.state.vertexDeclaration == resource; }, "a shader or a vertex declaration it is made with goes", nullptr, false);
        break;
    }
}

// The frame's end, or something of the port's own drawn over the picture.
static void LastCopyBeforeOverlay()
{
    GiveBackLastCopy();
    g_lastCopy.backBufferUsed = true;
    if (!g_keepResolvesPending)
        RemakeLastCopy("the target's resolves do not wait");
}

static void LastCopyBeginFrame()
{
    auto& last = g_lastCopy;
    if (!last.copySeen)
        last.learned = 0;
    last.overwrites = 0;
    last.copySeen = false;
    last.backBufferUsed = false;
    last.drawDue = false;
    last.debt -= std::min(last.debt, 1u);
}

// The swap chain's images are about to go (the GPU is done with them).
static void LastCopyForgetSwapImages()
{
    deko3d_port::smooth::ForgetTargets();

    auto& last = g_lastCopy;
    for (auto& entry : last.swapImages)
    {
        if (entry.image == nullptr)
            continue;
        if (last.surface != nullptr)
            last.surface->framebuffers.erase(entry.image);
        for (GuestSurface* depthBuffer : last.depthBuffers)
        {
            if (depthBuffer != nullptr)
            {
                depthBuffer->framebuffers.erase(entry.image);
                depthBuffer->framebuffers.erase(reinterpret_cast<const RenderTexture*>(reinterpret_cast<uintptr_t>(entry.image) | 1));
            }
        }
        g_textureDescriptorAllocator.free(entry.descriptor);
        entry = {};
    }
    std::fill(std::begin(last.depthBuffers), std::end(last.depthBuffers), nullptr);
}

static void LastCopyReport(std::string& report, double frames)
{
    auto& last = g_lastCopy;
    if (last.leftOut + last.givenBack + last.remade + last.notReady + last.depthDraws != 0)
    {
        AppendFormat(report, "  per frame (last copy): %.2f left out (%.2f known to be done with), %.2f copied back, %.2f pictures made again, "
            "%.2f not begun; %.2f draws with a depth buffer into the finished picture\n", double(last.leftOut) / frames,
            double(last.proven) / frames, double(last.givenBack) / frames, double(last.remade) / frames,
            double(last.notReady) / frames, double(last.depthDraws) / frames);
    }
    last.leftOut = last.givenBack = last.remade = last.proven = last.notReady = last.depthDraws = 0;
}

// ---- SwitchPostToneMapTiles ------------------------------------------------------------------------------------------------------------
// The game writes its tone-mapped picture into a target, makes the glow in seven small passes, which read other pictures, and blends the
// glow (and the depth of field's alpha, SwitchPostMergeGlow) over the first. Here the first draw is held until something needs it, which
// is that blend: the two then follow one another in one pass, tile by tile, so that the picture goes through memory once in place of three
// times. The GPU keeps the order of a pixel's draws in tiles too: the same bits.
//
// It is recorded before anything else happens to the target or reads a resolve of it (which only links the two), and before anything it
// reads changes. A blend whose target still has a resolve to be copied first is not drawn in tiles: the copy comes between.
struct HeldToneMap
{
    GuestSurface* target = nullptr; // null: none waits
    HeldDraw draw;
    uint32_t held = 0, tiled = 0; // since the last report
};
static HeldToneMap g_heldToneMap;

static constexpr XXH64_hash_t TONE_MAP_SHADER = 0x132D2F2079D74CB3;

static bool HoldsToneMap()
{
    auto& tone = g_heldToneMap;
    if (!g_post.toneMapHeld || tone.target != nullptr || GameShaderHash(g_pipelineState.pixelShader) != TONE_MAP_SHADER)
        return false;

    GuestSurface* const target = g_renderTarget;
    EdgePixels edges;
    if (target == nullptr || target == g_backBuffer || target->format != RenderFormat::R8G8B8A8_UNORM || !g_lazyResolves ||
        (g_pipelineState.zEnable && g_depthStencil != nullptr) || LastCopyHasSwapImage(target) || g_temporal.live ||
        (g_deferredClear.pending && g_deferredClear.surface == target) || !OverwritesTarget(target, edges))
    {
        return false;
    }
    const bool lost = g_lastCopy.state == LastCopy::State::LOST && target == g_lastCopy.surface;
    if (!(lost ? LastCopyIsForgotten(&edges) : ResolvesAreForgotten(target)) || !KeepDraw(tone.draw))
        return false;
    // (A resolve of the target itself among what it reads: gone with the lines above, or none of its business.)
    if (HeldDrawReads(tone.draw, target->texture))
        return false;
    // Nor one that reads the picture whose copy is or may be left out: that is made again at the draw that reads it, which sees it by the slots,
    // and a held draw is recorded with none.
    if (g_lastCopy.state != LastCopy::State::NONE && HeldDrawReads(tone.draw, g_lastCopy.surface->texture))
        return false;

    tone.target = target;
    tone.held++;
    return true;
}

static void RecordToneMap(uint32_t tileSize = 0)
{
    auto& tone = g_heldToneMap;
    GuestSurface* const target = std::exchange(tone.target, nullptr);
    if (target == nullptr)
        return;

    PrepassClose(PREPASS_CLOSE_STATE);
    HalfLayersClose();
    auto links = std::move(target->destinationTextures); // Resolves of what is drawn here.
    target->destinationTextures.clear();
    {
        const DrawStateKeeper keeper;
        RecordHeldDraw(tone.draw, target, tileSize);
        LastCopyKeepHeldDraw(tone.draw);
    }
    target->destinationTextures = std::move(links);
    for (uint32_t i = 0; i < std::size(g_textures); i++)
    {
        if (g_textures[i] != nullptr && g_textures[i]->sourceSurface == target)
            SetSurface(i, target); // (Its image may be another one: SwitchPostLastCopy.)
    }
    tone.tiled += tileSize != 0;
}

// First thing at every draw, as LastCopyBeforeDraw.
static void ToneMapBeforeDraw(GuestSurface* renderTarget, GuestSurface* depthStencil)
{
    auto& tone = g_heldToneMap;
    GuestSurface* const target = tone.target;
    if (target == nullptr)
        return;

    if (renderTarget == target)
    {
        const bool alone = depthStencil == nullptr && ResolvesAreForgotten(target);
        RecordToneMap(!alone ? 0 : g_post.toneMapTiles64 ? 64 : g_post.toneMapTiles128 ? 128 : 0);
        return;
    }

    uint32_t bound = 0;
    for (const GuestTexture* texture : target->destinationTextures)
    {
        for (uint32_t i = 0; i < std::size(g_textures); i++)
            bound |= uint32_t(g_textures[i] == texture) << i;
    }
    bool due = bound != 0 && (bound & HeldSlotsRead()) != 0;
    for (const GuestSurface* surface : { renderTarget, depthStencil })
    {
        if (surface == nullptr)
            continue;
        due |= HeldDrawReads(tone.draw, surface->texture);
        for (const GuestTexture* texture : surface->destinationTextures)
            due |= HeldDrawReads(tone.draw, texture->texture);
    }
    if (due)
        RecordToneMap();
}

// ---- Both: the other commands.

static void HeldDrawsBeforeClear(uint32_t flags)
{
    // (A clear between the two is rare: whatever it clears.)
    RecordToneMap();
    LastCopyBeforeClear(flags);
}

static void HeldDrawsBeforeResolve(const GuestSurface* surface)
{
    if (surface == g_backBuffer)
        RecordToneMap();
    LastCopyBeforeResolve(surface);
}

static void HeldDrawsBeforeUpdate(const GuestTexture* texture)
{
    RecordToneMap(); // (Hardly ever between the two; its waiting resolves may all be copied first.)
    LastCopyBeforeUpdate(texture);
}

static void HeldDrawsBeforeDestruct(const GuestResource* resource)
{
    RecordToneMap(); // (Hardly ever between the two.)
    LastCopyBeforeDestruct(resource);
}

static void HeldDrawsBeforeOverlay()
{
    RecordToneMap();
    LastCopyBeforeOverlay();
}

static void HeldDrawsReport(std::string& report, double frames)
{
    auto& tone = g_heldToneMap;
    if (tone.held != 0)
        AppendFormat(report, "  per frame (tone map): %.2f held, %.2f of them drawn in tiles with the next\n", double(tone.held) / frames, double(tone.tiled) / frames);
    tone.held = tone.tiled = 0;
    LastCopyReport(report, frames);
}
