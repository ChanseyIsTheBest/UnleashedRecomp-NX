// Part of video.cpp. SwitchCheckDrawState: whether each draw finds the state that it was given. A draw that is left out on the render thread
// (draw_bounds.inl, IsNoOpDraw) has had its commands processed: what they set is in the variables below, and marked as new until a draw binds it.
// So the one thing that could go wrong is a value that differs from what is bound without being marked: the next draw would be made with the
// old one. Here a copy of all that a flush binds is kept, and before the next flush everything that is not marked has to be as it was bound.
// Draws are left out as ever meanwhile. A few ms a frame: for a test.

struct DrawStateCheck
{
    enum Kind : uint32_t
    {
        PIPELINE,
        VERTEX_CONSTANTS,
        PIXEL_CONSTANTS,
        SHARED_CONSTANTS,
        DARK_LIGHTS,
        STREAMS,
        INDICES,
        VIEWPORT,
        SCISSOR,
        DEPTH_BIAS,
        TARGETS,
        KINDS
    };
    static constexpr const char* NAMES[KINDS] = { "pipeline state", "vertex constants", "pixel constants", "textures, samplers and booleans", "dark lights",
        "vertex streams", "index buffer", "viewport", "scissor", "depth bias", "targets" };

    // As the last flush left it bound.
    PipelineState pipeline;
    uint32_t vertex[std::size(g_vertexShaderConstants)], pixel[std::size(g_pixelShaderConstants)];
    SharedConstants shared;
    RenderVertexBufferView views[std::size(g_vertexBufferViews)];
    RenderInputSlot slots[std::size(g_inputSlots)];
    RenderIndexBufferView indices{ {}, 0, RenderFormat::R16_UINT };
    RenderViewport viewport;
    RenderRect scissor;
    bool scissorTest = false;
    int32_t depthBias = 0;
    float slopeScaledDepthBias = 0.0f;
    const GuestSurface* color = nullptr;
    const GuestSurface* depth = nullptr;

    bool known = false;
    uint32_t left = 0; // draws left out since the last one that was made
    uint64_t draws = 0, drawsAfterLeft = 0;
    uint64_t velocity = 0, velocityAfterLeft = 0; // of them the velocity map's (FxVelocityMap, FxVelocityMapQuickStep)
    uint64_t faults[KINDS]{}, faultsAfterLeft[KINDS]{};
};
static std::unique_ptr<DrawStateCheck> g_drawStateCheck;

static void DrawStateLeft()
{
    if (g_drawStateCheck != nullptr)
        g_drawStateCheck->left++;
}

// The constants' 64-byte groups that are not marked: they are the GPU's (`held`). After a flush those are taken over, before one compared.
static bool DrawStateGroups(uint32_t block, uint32_t* held, const uint32_t* now, size_t words, bool marked, bool take)
{
    static constexpr size_t GROUP = deko3d_port::PushedConstants::GROUP_BYTES / sizeof(uint32_t);
    const uint64_t waiting = g_pushedConstants.On() ? g_pushedConstants.Waiting(block) : marked ? ~0ull : 0;
    bool same = true;
    for (size_t at = 0; at < words; at += GROUP)
    {
        if ((waiting >> (at / GROUP) & 1) != 0)
            continue;
        if (take)
            memcpy(held + at, now + at, GROUP * sizeof(uint32_t));
        else
            same &= memcmp(held + at, now + at, GROUP * sizeof(uint32_t)) == 0;
    }
    return same;
}

// First thing in a draw's flush.
static void DrawStateBeforeFlush()
{
    if (g_drawStateCheck == nullptr)
        return;
    auto& check = *g_drawStateCheck;
    const uint32_t left = std::exchange(check.left, 0);
    if (!check.known)
        return;
    check.draws++;
    check.drawsAfterLeft += left != 0;
    if (const auto* const shader = g_pipelineState.vertexShader; shader != nullptr && shader->shaderCacheEntry != nullptr &&
        (shader->shaderCacheEntry->hash == 0x4620B236DC38100C || shader->shaderCacheEntry->hash == 0x99DC3F27E402700D))
    {
        check.velocity++;
        check.velocityAfterLeft += left != 0;
    }

    const auto expect = [&](DrawStateCheck::Kind kind, bool right)
    {
        if (right)
            return;
        check.faults[kind]++;
        check.faultsAfterLeft[kind] += left != 0;
        static uint32_t s_said[DrawStateCheck::KINDS];
        if (s_said[kind]++ < 4)
        {
            fprintf(stderr, "[draw state] WRONG: %s changed without being marked, %u draws left out before this one, pixel shader %016llX\n", DrawStateCheck::NAMES[kind], left,
                (unsigned long long)(g_pipelineState.pixelShader != nullptr && g_pipelineState.pixelShader->shaderCacheEntry != nullptr ? g_pipelineState.pixelShader->shaderCacheEntry->hash : 0));
        }
    };
    const auto& dirty = g_dirtyStates;
    expect(DrawStateCheck::PIPELINE, dirty.pipelineState || memcmp(&check.pipeline, &g_pipelineState, sizeof(PipelineState)) == 0);
    expect(DrawStateCheck::VERTEX_CONSTANTS, DrawStateGroups(0, check.vertex, g_vertexShaderConstants, std::size(check.vertex), dirty.vertexShaderConstants, false));
    expect(DrawStateCheck::PIXEL_CONSTANTS, DrawStateGroups(1, check.pixel, g_pixelShaderConstants, std::size(check.pixel), dirty.pixelShaderConstants, false));
    expect(DrawStateCheck::SHARED_CONSTANTS, dirty.sharedConstants || memcmp(&check.shared, &g_sharedConstants, sizeof(SharedConstants)) == 0);
#ifdef UNLEASHED_RECOMP_SHADER_SPECIALIZATION
    expect(DrawStateCheck::DARK_LIGHTS, dirty.pixelShaderConstants || !g_darkLights || g_darkLightBits == DarkLightBits());
#endif
    bool streams = true;
    for (uint32_t i = 0; i < std::size(g_vertexBufferViews); i++)
    {
        const auto& a = check.views[i];
        const auto& b = g_vertexBufferViews[i];
        streams &= (i >= dirty.vertexStreamFirst && i <= dirty.vertexStreamLast) || (a.buffer.ref == b.buffer.ref && a.buffer.offset == b.buffer.offset && a.size == b.size &&
            check.slots[i].stride == g_inputSlots[i].stride);
    }
    expect(DrawStateCheck::STREAMS, streams);
    expect(DrawStateCheck::INDICES, dirty.indices || (check.indices.buffer.ref == g_indexBufferView.buffer.ref && check.indices.buffer.offset == g_indexBufferView.buffer.offset &&
        check.indices.size == g_indexBufferView.size && check.indices.format == g_indexBufferView.format));
    expect(DrawStateCheck::VIEWPORT, dirty.viewport || memcmp(&check.viewport, &g_viewport, sizeof(g_viewport)) == 0);
    expect(DrawStateCheck::SCISSOR, dirty.scissorRect || (check.scissorTest == g_scissorTestEnable && (!g_scissorTestEnable || memcmp(&check.scissor, &g_scissorRect, sizeof(g_scissorRect)) == 0)));
    expect(DrawStateCheck::DEPTH_BIAS, dirty.depthBias || (check.depthBias == g_depthBias && check.slopeScaledDepthBias == g_slopeScaledDepthBias));
    expect(DrawStateCheck::TARGETS, dirty.renderTargetAndDepthStencil || (check.color == (g_pipelineState.colorWriteEnable ? g_renderTarget : nullptr) &&
        check.depth == (g_pipelineState.zEnable ? g_depthStencil : nullptr)));
}

// Last thing in it: all is bound but what is still marked (pixel constants of a draw without a pixel shader, groups that no shader reads).
static void DrawStateAfterFlush()
{
    if (g_drawStateCheck == nullptr)
        return;
    auto& check = *g_drawStateCheck;
    memcpy(&check.pipeline, &g_pipelineState, sizeof(PipelineState));
    DrawStateGroups(0, check.vertex, g_vertexShaderConstants, std::size(check.vertex), false, true);
    DrawStateGroups(1, check.pixel, g_pixelShaderConstants, std::size(check.pixel), g_dirtyStates.pixelShaderConstants, true);
    check.shared = g_sharedConstants;
    std::copy(std::begin(g_vertexBufferViews), std::end(g_vertexBufferViews), check.views);
    std::copy(std::begin(g_inputSlots), std::end(g_inputSlots), check.slots);
    check.indices = g_indexBufferView;
    check.viewport = g_viewport;
    check.scissor = g_scissorRect;
    check.scissorTest = g_scissorTestEnable;
    check.depthBias = g_depthBias;
    check.slopeScaledDepthBias = g_slopeScaledDepthBias;
    check.color = g_pipelineState.colorWriteEnable ? g_renderTarget : nullptr;
    check.depth = g_pipelineState.zEnable ? g_depthStencil : nullptr;
    check.known = true;
}

// A new frame: on and off with the key.
static void DrawStateBeginFrame()
{
    if (g_scene.checkDrawState != (g_drawStateCheck != nullptr))
        g_drawStateCheck = g_scene.checkDrawState ? std::make_unique<DrawStateCheck>() : nullptr;
}

static void DrawStateReport(std::string& report)
{
    if (g_drawStateCheck == nullptr)
        return;
    auto& check = *g_drawStateCheck;
    uint64_t faults = 0;
    for (const uint64_t count : check.faults)
        faults += count;
    AppendFormat(report, "  draw state, CHECK: %s; %llu draws compared, %llu of them the first after draws that were left out; the velocity map's: %llu and %llu\n",
        faults == 0 ? "right" : "WRONG", (unsigned long long)check.draws, (unsigned long long)check.drawsAfterLeft, (unsigned long long)check.velocity,
        (unsigned long long)check.velocityAfterLeft);
    for (uint32_t i = 0; i < DrawStateCheck::KINDS; i++)
    {
        if (check.faults[i] != 0)
            AppendFormat(report, "    %s: %llu draws, %llu of them after draws that were left out\n", DrawStateCheck::NAMES[i], (unsigned long long)check.faults[i], (unsigned long long)check.faultsAfterLeft[i]);
        check.faults[i] = check.faultsAfterLeft[i] = 0;
    }
    check.draws = check.drawsAfterLeft = check.velocity = check.velocityAfterLeft = 0;
}
