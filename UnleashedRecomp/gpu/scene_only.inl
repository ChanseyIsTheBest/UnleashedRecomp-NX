// SwitchLsfgSceneOnly: frame generation for the scene alone. A part of video.cpp; its state and what the rest calls stand in frame_generation.inl.
//
// The scene's copy into the back buffer, the game's last draw of the scene, goes into the generator's picture as before. From there on the back
// buffer is a second picture, which begins as the first one, and the interface (the game's draws after the copy, the port's ImGui ones) is drawn into
// that: its colours are the game's own picture, draw by draw. Its alpha, which nothing shows, holds how much of the scene each pixel still has: 1 at
// first, and each draw's blend factors for the alpha are replaced by what the draw leaves of what is below it (InterfaceLayer). LSFG's thread shows
// the first picture with the second one in the interface's rectangles, which are the same bytes as without all this; and over a generated picture G
// it lays, there, G * alpha + (second - first * alpha): sharp, in its place, and the same bytes where G is the scene (shader/deko3d/lsfg_ui_ps.glsl).
//
// The rectangles are known when the last draw is recorded, and the second picture's beginning is one pass before the first: that pass takes them
// from memory which is written before the list is submitted (ui_rects_vs.glsl). A draw whose place is not known takes the whole screen.
//
// With the brightness pass (a brightness other than 0.5, or the Xbox's colours) the interface is drawn on in the intermediary texture; the scene goes
// through that pass at its copy, the interface's rectangles at the frame's end.
//
// What cannot be laid over (LayerOf's reasons, a clear, a read of the back buffer) is drawn all the same, and right; the frame's whole picture
// then goes into the generator's at its end, as with the option off, and the next second's frames are drawn that way from the start.

namespace scene_only
{
    constexpr uint32_t LEAST_DRAWS = 2; // With a depth buffer: a frame with fewer has no scene. (The logos have none, the title's stars 7 or 8.)
    constexpr uint32_t LEAST_DRAWS_LOADING = 16; // While a loading screen is up: it draws a small Sonic of its own, 5. (The world map behind the last of one: 25.)
    constexpr uint32_t FRAMES_AS_BEFORE = 60; // After something that cannot be laid over.
    constexpr uint32_t FRAMES_AFTER_MOVIE = 3; // A movie drawn over a finished scene: the next frames expect it.
    constexpr float WHOLE_SHARE = 0.7f; // Of the screen: from here on one rectangle, and the real picture in one piece.
    constexpr int32_t MARGIN = 2; // Pixels around a draw's vertices (the half-pixel offset, the rasteriser's rounding).

    // The frame's draws with a depth buffer so far. (The profiler's report sets the counters back.)
    static uint64_t DepthDraws()
    {
        return g_sceneCounters.depthDrawsWithZcull + g_sceneCounters.depthDrawsWithoutZcull;
    }
    static uint64_t DepthDrawsOfFrame()
    {
        const uint64_t now = DepthDraws(), before = g_sceneOnly.depthDraws;
        return now >= before ? now - before : now;
    }

    static const DkImage* ImageOf(const std::unique_ptr<RenderTexture>& texture)
    {
        return texture != nullptr ? &static_cast<const plume::Deko3DTexture*>(texture.get())->image : nullptr;
    }

    static bool MakeTextures(std::unique_ptr<RenderTexture> (&textures)[2], uint32_t width, uint32_t height)
    {
        for (auto& texture : textures)
        {
            texture = g_device->createTexture(RenderTextureDesc::Texture2D(width, height, 1, BACKBUFFER_FORMAT,
                RenderTextureFlag::RENDER_TARGET | RenderTextureFlag::NO_COMPRESSION));
            if (texture == nullptr || !static_cast<plume::Deko3DTexture*>(texture.get())->valid)
            {
                textures[0].reset();
                textures[1].reset();
                return false;
            }
        }
        return true;
    }

    static RenderFramebuffer* FramebufferOf(RenderTexture* texture)
    {
        auto& framebuffer = g_backBuffer->framebuffers[texture];
        if (framebuffer == nullptr)
        {
            const RenderTexture* colour = texture;
            framebuffer = g_device->createFramebuffer(RenderFramebufferDesc(&colour, 1, nullptr));
        }
        return framebuffer.get();
    }

    static std::unique_ptr<RenderPipeline> MakePass(const RenderShader* vertexShader, const RenderShader* pixelShader, uint8_t mask)
    {
        const RenderInputElement corners("CORNERS", 0, 0, RenderFormat::R32G32B32A32_FLOAT, 0, 0);
        const RenderInputSlot slot(0, sizeof(float) * 4, RenderInputSlotClassification::PER_INSTANCE_DATA);
        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = g_imPipelineLayout.get();
        desc.vertexShader = vertexShader;
        desc.pixelShader = pixelShader;
        desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_STRIP;
        desc.cullMode = RenderCullMode::NONE;
        desc.renderTargetCount = 1;
        desc.renderTargetFormat[0] = BACKBUFFER_FORMAT;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        desc.renderTargetBlend[0].renderTargetWriteMask = mask;
        desc.inputElements = &corners;
        desc.inputElementsCount = 1;
        desc.inputSlots = &slot;
        desc.inputSlotsCount = 1;
        auto pipeline = g_device->createGraphicsPipeline(desc);
        return pipeline != nullptr && plume::Deko3DPipelineValid(pipeline.get()) ? std::move(pipeline) : nullptr;
    }

    // Everything that is kept from frame to frame, but for the textures.
    static bool MakePasses()
    {
        auto& s = g_sceneOnly;
        if (s.start != nullptr && s.startAlpha != nullptr)
            return true;
        const auto vertexShader = g_device->createShader(g_ui_rects_vs, sizeof(g_ui_rects_vs), "main", RenderShaderFormat::DEKO3D);
        const auto pixelShader = g_device->createShader(g_ui_start_ps, sizeof(g_ui_start_ps), "main", RenderShaderFormat::DEKO3D);
        if (vertexShader == nullptr || pixelShader == nullptr)
            return false;
        s.start = MakePass(vertexShader.get(), pixelShader.get(), uint8_t(RenderColorWriteEnable::ALL));
        s.startAlpha = MakePass(vertexShader.get(), pixelShader.get(), uint8_t(RenderColorWriteEnable::ALPHA));
        CreateImGuiPipelines(s.imGui, s.imGuiAdditive, true);
        return s.start != nullptr && s.startAlpha != nullptr && s.imGui != nullptr && s.imGuiAdditive != nullptr;
    }

    static uint32_t Slot(uint32_t index)
    {
        auto& slot = g_sceneOnly.slots[index];
        if (slot == 0)
            slot = g_textureDescriptorAllocator.allocate();
        return slot;
    }

    static constexpr float EVERYWHERE[4] = { -1.0f, 1.0f, 1.0f, -1.0f };

    // The texture in `slot`, pixel by pixel, into `target` in `count` rectangles of clip space (four floats each, in upload memory).
    static void DrawRects(RenderTexture* target, uint32_t width, uint32_t height, const RenderPipeline* pipeline, uint32_t slot,
        const UploadAllocation& rects, uint32_t count)
    {
        auto& commandList = g_commandLists[g_frame];
        commandList->setGraphicsPipelineLayout(g_imPipelineLayout.get());
        commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
        commandList->setGraphicsDescriptorSet(g_samplerDescriptorSet.get(), 1);
        commandList->setFramebuffer(FramebufferOf(target));
        commandList->setViewports(RenderViewport(0.0f, 0.0f, float(width), float(height)));
        commandList->setScissors(RenderRect(0, 0, int32_t(width), int32_t(height)));
        commandList->setPipeline(pipeline);
        const RenderVertexBufferView view(rects.buffer->at(rects.offset), count * uint32_t(sizeof(float)) * 4);
        const RenderInputSlot input(0, sizeof(float) * 4, RenderInputSlotClassification::PER_INSTANCE_DATA);
        commandList->setVertexBuffers(0, &view, 1, &input);
        plume::Deko3DBindFragmentTextures(commandList.get(), 0, &slot, 1);
        commandList->drawInstanced(4, count, 0, 0);
        g_framebuffer = nullptr;
    }

    static void DrawEverywhere(RenderTexture* target, uint32_t width, uint32_t height, uint32_t slot)
    {
        const auto rects = g_uploadAllocators[g_frame].allocate<false>(EVERYWHERE, sizeof(EVERYWHERE), 16);
        DrawRects(target, width, height, g_sceneOnly.start.get(), slot, rects, 1);
    }

    // The brightness pass out of the intermediary texture, in these rectangles of `target`.
    static void DrawGamma(RenderTexture* target, const GammaPassConstants& constants, const RenderRect* rects, uint32_t count)
    {
        auto& commandList = g_commandLists[g_frame];
        commandList->setGraphicsPipelineLayout(g_pipelineLayout.get());
        commandList->setPipeline(g_gammaCorrectionPipeline.get());
        commandList->setGraphicsDescriptorSet(g_textureDescriptorSet.get(), 0);
        commandList->setGraphicsPushConstants(0, &constants, 0, sizeof(constants));
        commandList->setFramebuffer(FramebufferOf(target));
        commandList->setViewports(RenderViewport(0.0f, 0.0f, float(g_swapChain->getWidth()), float(g_swapChain->getHeight())));
        for (uint32_t i = 0; i < count; i++)
        {
            commandList->setScissors(rects[i]);
            commandList->drawInstanced(3, 1, 0, 0);
        }
        g_framebuffer = nullptr;
    }

    static void Barrier(RenderTexture* texture, RenderTextureLayout layout)
    {
        g_commandLists[g_frame]->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(texture, layout));
    }

    // Each reason once.
    static void Say(const char* what, const char* reason)
    {
        static const char* s_said[24];
        for (const char*& said : s_said)
        {
            if (said == reason)
                return;
            if (said == nullptr)
            {
                said = reason;
                fprintf(stderr, "[scene only] %s: %s\n", what, reason);
                return;
            }
        }
    }

    // Tests: more in the log.
    static bool Tells()
    {
        return Config::SwitchLsfgCheck > 0.0f || Config::SwitchLsfgDump > 0;
    }

    // ---- The interface's rectangles --------------------------------------------------------------------------------------------------------

    static bool Touch(const SceneOnly::Rect& a, const SceneOnly::Rect& b)
    {
        return a.left < b.right && b.left < a.right && a.top < b.bottom && b.top < a.bottom;
    }

    static SceneOnly::Rect Around(const SceneOnly::Rect& a, const SceneOnly::Rect& b)
    {
        return { std::min(a.left, b.left), std::min(a.top, b.top), std::max(a.right, b.right), std::max(a.bottom, b.bottom) };
    }

    static int64_t Area(const SceneOnly::Rect& r)
    {
        return int64_t(r.right - r.left) * (r.bottom - r.top);
    }

    static void AddWhole()
    {
        auto& s = g_sceneOnly;
        s.rects[0] = { 0, 0, int32_t(g_backBuffer->width), int32_t(g_backBuffer->height) };
        s.rectCount = 1;
        s.whole = true;
    }

    // None of them lies over another afterwards: over a generated picture each pixel is blended once.
    static void Add(SceneOnly::Rect rect)
    {
        auto& s = g_sceneOnly;
        if (s.whole)
            return;
        rect.left = std::max(rect.left, 0);
        rect.top = std::max(rect.top, 0);
        rect.right = std::min(rect.right, int32_t(g_backBuffer->width));
        rect.bottom = std::min(rect.bottom, int32_t(g_backBuffer->height));
        if (rect.left >= rect.right || rect.top >= rect.bottom)
            return;

        for (;;)
        {
            for (uint32_t i = 0; i < s.rectCount;)
            {
                const auto& other = s.rects[i];
                if (rect.left >= other.left && rect.right <= other.right && rect.top >= other.top && rect.bottom <= other.bottom)
                    return;
                if (Touch(rect, other))
                {
                    rect = Around(rect, other);
                    s.rects[i] = s.rects[--s.rectCount];
                    i = 0;
                }
                else
                {
                    i++;
                }
            }
            if (s.rectCount < SceneOnly::MOST_RECTS)
                break;

            // No room: it goes together with the one that grows least, and with what that touches then.
            uint32_t best = 0;
            int64_t least = std::numeric_limits<int64_t>::max();
            for (uint32_t i = 0; i < s.rectCount; i++)
            {
                const int64_t grows = Area(Around(rect, s.rects[i])) - Area(s.rects[i]);
                if (grows < least)
                {
                    least = grows;
                    best = i;
                }
            }
            rect = Around(rect, s.rects[best]);
            s.rects[best] = s.rects[--s.rectCount];
        }
        s.rects[s.rectCount++] = rect;
        if (float(Area(rect)) >= WHOLE_SHARE * float(g_backBuffer->width) * float(g_backBuffer->height))
            AddWhole();
    }

    static void AddFloats(float left, float top, float right, float bottom)
    {
        // (A NaN fails the comparison.)
        if (!(left >= -1.0e6f && top >= -1.0e6f && right <= 1.0e6f && bottom <= 1.0e6f))
            return AddWhole();
        Add({ int32_t(std::floor(left)) - MARGIN, int32_t(std::floor(top)) - MARGIN, int32_t(std::ceil(right)) + MARGIN, int32_t(std::ceil(bottom)) + MARGIN });
    }

    // Where the DrawPrimitiveUP being recorded puts its vertices, in pixels of its target. The vertex shaders whose position is known: the two of the
    // game's interface that the port has written anew (a place on the screen, csd_vs), and those that pass a place in clip space through.
    static bool BoundsOf(float (&bounds)[4])
    {
        const auto& draw = g_currentDrawVertices;
        const auto* const shader = g_pipelineState.vertexShader;
        const auto* const declaration = g_pipelineState.vertexDeclaration;
        if (draw.data == nullptr || draw.count == 0 || shader == nullptr || declaration == nullptr)
            return false;

        const bool onScreen = shader == g_sceneOnly.csdVertexShaders[0] || shader == g_sceneOnly.csdVertexShaders[1];
        if (!onScreen && shader != g_sceneOnly.movieVertexShader)
        {
            const auto* const entry = shader->shaderCacheEntry;
            // The game's text and its loading screen's: as the flag says, but with the vertex's own w.
            if (entry == nullptr || ((entry->flags & SHADER_FLAG_POSITION_PASS_THROUGH) == 0 && entry->hash != 0x7C34DB46DEEFB0C2 &&
                entry->hash != 0xA3FD368C62079765))
            {
                return false;
            }
        }

        const RenderInputElement* position = nullptr;
        for (uint32_t i = 0; i < declaration->inputElementCount && position == nullptr; i++)
        {
            if (declaration->inputElements[i].location == 0)
                position = &declaration->inputElements[i];
        }
        if (position == nullptr || position->slotIndex != 0)
            return false;
        const uint32_t components = position->format == RenderFormat::R32G32_FLOAT ? 2 : position->format == RenderFormat::R32G32B32_FLOAT ? 3 :
            position->format == RenderFormat::R32G32B32A32_FLOAT ? 4 : 0;
        if (components == 0 || position->alignedByteOffset + components * sizeof(float) > draw.stride)
            return false;

        float low[2] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
        float high[2] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
        bool finite = true;
        for (uint32_t i = 0; i < draw.count; i++)
        {
            uint32_t words[4];
            memcpy(words, draw.data + size_t(i) * draw.stride + position->alignedByteOffset, components * sizeof(uint32_t));
            float x = std::bit_cast<float>(ByteSwap(words[0])), y = std::bit_cast<float>(ByteSwap(words[1]));
            if (!onScreen && components == 4)
            {
                const float w = std::bit_cast<float>(ByteSwap(words[3]));
                if (!(w > 0.0f))
                    return false;
                x /= w;
                y /= w;
            }
            finite &= std::isfinite(x) && std::isfinite(y);
            low[0] = std::min(low[0], x);
            low[1] = std::min(low[1], y);
            high[0] = std::max(high[0], x);
            high[1] = std::max(high[1], y);
        }

        float scaleX = 0.5f * g_viewport.width, scaleY = -0.5f * g_viewport.height, x = g_viewport.x + scaleX, y = g_viewport.y - scaleY;
        if (onScreen)
        {
            // g_ViewportSize.zw, c180: what makes a place on the screen a share of the viewport.
            scaleX = std::bit_cast<float>(g_vertexShaderConstants[180 * 4 + 2]) * g_viewport.width;
            scaleY = std::bit_cast<float>(g_vertexShaderConstants[180 * 4 + 3]) * g_viewport.height;
            x = g_viewport.x;
            y = g_viewport.y;
            if (!(scaleX > 0.0f && scaleY > 0.0f))
                return false;
        }
        bounds[0] = x + low[0] * scaleX;
        bounds[1] = y + (onScreen ? low[1] : high[1]) * scaleY;
        bounds[2] = x + high[0] * scaleX;
        bounds[3] = y + (onScreen ? high[1] : low[1]) * scaleY;
        return finite && std::isfinite(bounds[0]) && std::isfinite(bounds[1]) && std::isfinite(bounds[2]) && std::isfinite(bounds[3]);
    }

    // ---- What a draw leaves of what is below it ----------------------------------------------------------------------------------------------

    static InterfaceLayer LayerOf(const PipelineState& state, const char*& reason)
    {
        const uint32_t colours = state.colorWriteEnable & 0x7;
        if (colours == 0)
            return InterfaceLayer::LeavesAll;
        if (colours != 0x7)
        {
            reason = "a draw into some of the colours alone";
            return InterfaceLayer::None;
        }
        if (!state.alphaBlendEnable)
            return InterfaceLayer::LeavesNothing;
        if (state.blendOp != RenderBlendOperation::ADD)
        {
            reason = "a blend that does not add";
            return InterfaceLayer::None;
        }
        switch (state.srcBlend)
        {
        case RenderBlend::ZERO:
        case RenderBlend::ONE:
        case RenderBlend::SRC_COLOR:
        case RenderBlend::INV_SRC_COLOR:
        case RenderBlend::SRC_ALPHA:
        case RenderBlend::INV_SRC_ALPHA:
            break;
        default:
            reason = "a blend whose source depends on what is below";
            return InterfaceLayer::None;
        }
        switch (state.destBlend)
        {
        case RenderBlend::ZERO:
            return InterfaceLayer::LeavesNothing;
        case RenderBlend::ONE:
            return InterfaceLayer::LeavesAll;
        case RenderBlend::SRC_ALPHA:
            return InterfaceLayer::LeavesAlpha;
        case RenderBlend::INV_SRC_ALPHA:
            return InterfaceLayer::LeavesOneMinusAlpha;
        default:
            reason = "a blend that multiplies each colour by its own";
            return InterfaceLayer::None;
        }
    }

    // ---- The test: the interface drawn twice (SwitchLsfgCheck) ---------------------------------------------------------------------------------

    // Every so many seconds a frame's interface is also drawn as it is with the option off, onto a copy of the scene. That picture, and the two that LSFG's
    // thread gets, are read back; what it shows of them must have the same colours.
    struct Check
    {
        bool on = false; // This frame.
        std::unique_ptr<RenderTexture> textures[2]; // The picture made the usual way; the same behind the brightness pass.
        uint32_t width = 0, height = 0;
        std::unique_ptr<RenderBuffer> buffer;
        uint32_t waitsFor = ~0u; // The frame slot whose fence says that it is written.
        SceneOnly::Rect rects[SceneOnly::MOST_RECTS];
        uint32_t rectCount = 0;
        uint32_t draws = 0;
        std::chrono::steady_clock::time_point next{};
        uint32_t checks = 0, different = 0;
        bool gamma = false;
    };
    static Check g_check;

    static uint32_t CheckRow()
    {
        return (g_check.width + 63) & ~63u;
    }

    static void CheckTake(uint32_t which, RenderTexture* texture, RenderTextureLayout after)
    {
        auto& commandList = g_commandLists[g_frame];
        commandList->barriers(RenderBarrierStage::COPY, RenderTextureBarrier(texture, RenderTextureLayout::COPY_SOURCE));
        commandList->copyTextureRegion(RenderTextureCopyLocation::PlacedFootprint(g_check.buffer.get(), BACKBUFFER_FORMAT, g_check.width, g_check.height, 1,
            CheckRow(), uint64_t(which) * CheckRow() * g_check.height * 4), RenderTextureCopyLocation::Subresource(texture));
        Barrier(texture, after);
    }

    // The frame that last used this slot is done.
    static void CheckReport()
    {
        auto& c = g_check;
        c.on = false;
        if (c.waitsFor != g_frame)
            return;
        c.waitsFor = ~0u;
        const uint64_t texels = uint64_t(CheckRow()) * c.height;
        const RenderRange everything(0, texels * 12);
        const auto* const usual = reinterpret_cast<const uint32_t*>(c.buffer->map(0, &everything));
        if (usual == nullptr)
            return;
        const uint32_t* const scene = usual + texels;
        const uint32_t* const interface = scene + texels;
        uint64_t others = 0, touched = 0, sum = 0;
        uint32_t most = 0;
        std::vector<uint8_t> inside(c.width);
        for (uint32_t y = 0; y < c.height; y++)
        {
            std::fill(inside.begin(), inside.end(), uint8_t(0));
            for (uint32_t r = 0; r < c.rectCount; r++)
            {
                if (int32_t(y) >= c.rects[r].top && int32_t(y) < c.rects[r].bottom)
                {
                    std::fill(inside.begin() + std::clamp<int32_t>(c.rects[r].left, 0, int32_t(c.width)),
                        inside.begin() + std::clamp<int32_t>(c.rects[r].right, 0, int32_t(c.width)), uint8_t(1));
                }
            }
            for (uint32_t x = 0; x < c.width; x++)
            {
                const size_t at = size_t(y) * CheckRow() + x;
                const uint32_t shown = inside[x] ? interface[at] : scene[at];
                touched += ((usual[at] ^ scene[at]) & 0xFFFFFF) != 0;
                sum += (shown & 0xFF) + (shown >> 8 & 0xFF) + (shown >> 16 & 0xFF);
                if (((shown ^ usual[at]) & 0xFFFFFF) == 0)
                    continue;
                others++;
                for (uint32_t bits = 0; bits < 24; bits += 8)
                    most = std::max(most, uint32_t(std::abs(int32_t(shown >> bits & 0xFF) - int32_t(usual[at] >> bits & 0xFF))));
            }
        }
        c.buffer->unmap(0, nullptr);
        c.checks++;
        c.different += others != 0;
        fprintf(stderr, "[scene only check] %sthe game's picture, with the interface apart and as usual%s: %llu texels differ, by %u at most; %u draws, %u rectangles, "
            "the interface changes %llu texels, mean level %.1f; %u checks, %u different\n", others != 0 ? "DIFFERENT: " : "", c.gamma ? " (brightness pass)" : "",
            (unsigned long long)others, most, c.draws, c.rectCount, (unsigned long long)touched, double(sum) / double(uint64_t(c.width) * c.height * 3), c.checks,
            c.different);
    }

    static void CheckBegin()
    {
        auto& c = g_check;
        const float seconds = Config::SwitchLsfgCheck;
        const auto now = std::chrono::steady_clock::now();
        if (!(seconds > 0.0f) || c.waitsFor != ~0u || now < c.next)
            return;
        c.next = now + std::chrono::milliseconds(int64_t(seconds * 1000.0f));
        if (c.textures[0] == nullptr || c.width != g_backBuffer->width || c.height != g_backBuffer->height)
        {
            if (c.textures[0] != nullptr)
                WaitForEarlierFrames();
            for (auto& texture : c.textures)
            {
                if (texture != nullptr)
                    g_backBuffer->framebuffers.erase(texture.get());
            }
            c.width = g_backBuffer->width;
            c.height = g_backBuffer->height;
            if (!MakeTextures(c.textures, c.width, c.height))
                return;
            c.buffer = g_device->createBuffer(RenderBufferDesc::ReadbackBuffer(uint64_t(CheckRow()) * c.height * 12));
            if (c.buffer == nullptr)
            {
                c.textures[0].reset();
                return;
            }
        }
        c.on = g_swapChain->getWidth() == c.width && g_swapChain->getHeight() == c.height;
        c.draws = 0;
    }

    // The scene is in `slot`, ready to be sampled.
    static void CheckScene(uint32_t slot)
    {
        CheckBegin();
        if (!g_check.on)
            return;
        Barrier(g_check.textures[0].get(), RenderTextureLayout::COLOR_WRITE);
        DrawEverywhere(g_check.textures[0].get(), g_check.width, g_check.height, slot);
    }

    // The draw just recorded once more, as it is with the option off.
    static void CheckDraw(uint32_t indexCount, uint32_t vertexCount)
    {
        auto& commandList = g_commandLists[g_frame];
        commandList->setFramebuffer(FramebufferOf(g_check.textures[0].get()));
        commandList->setPipeline(CreateGraphicsPipelineInRenderThread(LeanPipelineState()));
        if (indexCount != 0)
            commandList->drawIndexedInstanced(indexCount, 1, 0, 0, 0);
        else
            commandList->drawInstanced(vertexCount, 1, 0, 0);
        g_framebuffer = nullptr;
        g_dirtyStates.renderTargetAndDepthStencil = true;
        g_dirtyStates.pipelineState = true;
        g_check.draws++;
    }

    static void CheckEnd(RenderTexture* scene, RenderTexture* interface, const GammaPassConstants* gamma)
    {
        auto& c = g_check;
        if (!c.on)
            return;
        c.on = false;
        RenderTexture* usual = c.textures[0].get();
        c.gamma = gamma != nullptr;
        if (gamma != nullptr)
        {
            const uint32_t slot = Slot(4);
            SetTextureDescriptor(g_textureDescriptorSet, slot, usual, c.width, c.height, RenderTextureLayout::SHADER_READ);
            GammaPassConstants constants = *gamma;
            constants.textureDescriptorIndex = slot;
            const RenderRect everywhere(0, 0, int32_t(c.width), int32_t(c.height));
            Barrier(usual, RenderTextureLayout::SHADER_READ);
            usual = c.textures[1].get();
            Barrier(usual, RenderTextureLayout::COLOR_WRITE);
            DrawGamma(usual, constants, &everywhere, 1);
        }
        CheckTake(0, usual, RenderTextureLayout::SHADER_READ);
        CheckTake(1, scene, RenderTextureLayout::SHADER_READ);
        CheckTake(2, interface, RenderTextureLayout::SHADER_READ);
        std::copy(std::begin(g_sceneOnly.rects), std::end(g_sceneOnly.rects), std::begin(c.rects));
        c.rectCount = g_sceneOnly.rectCount;
        c.waitsFor = g_frame;
    }

    // ---- The log --------------------------------------------------------------------------------------------------------------------------------

    // Tests: each kind of draw of the interface's, once.
    static void Census(InterfaceLayer layer, bool known, const float (&bounds)[4], const char* reason)
    {
        static std::unordered_set<uint64_t> s_seen;
        const auto& state = g_pipelineState;
        const uint64_t shaders[2] = { DrawProfilerShaderId(state.vertexShader), DrawProfilerShaderId(state.pixelShader) };
        const uint32_t words[8] = { uint32_t(state.alphaBlendEnable), uint32_t(state.srcBlend), uint32_t(state.destBlend), uint32_t(state.blendOp), state.colorWriteEnable,
            uint32_t(known), uint32_t(g_depthStencil != nullptr && state.zEnable), g_currentDrawVertices.primitiveType };
        if (s_seen.size() >= 200 || !s_seen.insert(XXH3_64bits(shaders, sizeof(shaders)) ^ XXH3_64bits(words, sizeof(words))).second)
            return;
        fprintf(stderr, "[scene only] an interface draw: vs %016llX ps %016llX, blend %u %u/%u/%u, mask %X, depth buffer %u, primitive %u, %s%u vertices, leaves %u, "
            "place %s %.0f %.0f %.0f %.0f%s%s\n", (unsigned long long)shaders[0], (unsigned long long)shaders[1], words[0], words[1], words[2], words[3], words[4],
            words[6], words[7], g_currentDrawVertices.data != nullptr ? "" : "from buffers, ", g_currentDrawVertices.count, uint32_t(layer), known ? "known" : "NOT known",
            bounds[0], bounds[1], bounds[2], bounds[3], reason != nullptr ? ", cannot be laid over: " : "", reason != nullptr ? reason : "");
    }

    // What the frames were, every ten seconds, and with a test on each change.
    struct Tally
    {
        enum Kind { APART, NO_INTERFACE, AS_BEFORE, INTERFACE_ALONE, MOVIE, KINDS };
        uint32_t frames[KINDS]{};
        uint32_t whole = 0, most = 0;
        uint64_t rects = 0, draws = 0, pixels = 0, inputs = 0;
        std::chrono::steady_clock::time_point next{};
    };
    static Tally g_tally;

    static void Count(Tally::Kind kind, uint64_t depthDraws)
    {
        static constexpr const char* NAMES[] = { "a scene with its interface apart", "a scene without an interface", "as with the option off", "the interface alone", "a movie" };
        const auto& s = g_sceneOnly;
        auto& t = g_tally;
        const auto now = std::chrono::steady_clock::now();
        const double screen = std::max(1.0, double(g_backBuffer->width) * g_backBuffer->height);
        if (t.next.time_since_epoch().count() == 0)
            t.next = now + std::chrono::seconds(10);
        t.frames[kind]++;
        t.inputs += s.fedInput;
        if (kind == Tally::APART)
        {
            uint64_t pixels = 0;
            for (uint32_t i = 0; i < s.rectCount; i++)
                pixels += uint64_t(Area(s.rects[i]));
            t.whole += s.whole;
            t.rects += s.rectCount;
            t.draws += s.draws;
            t.pixels += pixels;
            t.most = std::max(t.most, uint32_t(double(pixels) * 100.0 / screen));
        }

        static int s_last = -1;
        static uint32_t s_changes;
        if (s_last != int(kind))
        {
            s_last = int(kind);
            if (Tells() && s_changes++ < 300)
                fprintf(stderr, "[scene only] from frame %llu: %s (%llu draws with a depth buffer, %u of the interface's, %u rectangles)\n",
                    (unsigned long long)FrameDumpNumber(), NAMES[kind], (unsigned long long)depthDraws, s.draws, s.rectCount);
        }
        if (now < t.next)
            return;
        const double apart = std::max(1u, t.frames[Tally::APART]);
        fprintf(stderr, "[scene only] 10 s: %u frames with the interface apart (%.0f draws, %.1f rectangles, %.1f %% of the screen, %u %% at most, %u whole), %u without one, "
            "%u as with the option off, %u of the interface alone, %u of a movie; %llu scenes taken at the generator's size\n", t.frames[Tally::APART], double(t.draws) / apart,
            double(t.rects) / apart, double(t.pixels) * 100.0 / apart / screen, t.most, t.whole, t.frames[Tally::NO_INTERFACE], t.frames[Tally::AS_BEFORE],
            t.frames[Tally::INTERFACE_ALONE], t.frames[Tally::MOVIE], (unsigned long long)t.inputs);
        t = {};
        t.next = now + std::chrono::seconds(10);
    }
}

// Its pictures go. The caller has the GPU and LSFG's thread done with them.
static void SceneOnlyForget()
{
    auto& s = g_sceneOnly;
    for (uint32_t i = 0; i < 2; i++)
    {
        s.pictures[i].reset();
        s.inputs[i].reset();
    }
    s.width = s.height = s.inputWidth = s.inputHeight = 0;
}

// Before a frame that goes to the generator, whose own pictures are there. False: the frame goes as with the option off.
static bool SceneOnlyPrepare(uint32_t width, uint32_t height)
{
    auto& s = g_sceneOnly;
    uint32_t inputWidth = 0, inputHeight = 0;
    lsfg_present::GeneratorSize(width, height, inputWidth, inputHeight);
    if (inputWidth == width && inputHeight == height)
        inputWidth = inputHeight = 0; // The game draws into the generator's input itself.
    if (s.width == width && s.height == height && s.inputWidth == inputWidth && s.inputHeight == inputHeight)
        return true;

    const auto now = std::chrono::steady_clock::now();
    if (s.refused || now < s.retry)
        return false;
    if (s.width != 0)
    {
        FrameGenerationDrain();
        Video::WaitForGPU();
        lsfg_present::ImagesGo();
        g_backBuffer->framebuffers.clear();
        SceneOnlyForget();
    }

    if (BACKBUFFER_FORMAT != RenderFormat::R8G8B8A8_UNORM || !lsfg_present::PrepareInterface(FrameGenerationSwapChain()) || !scene_only::MakePasses())
    {
        s.refused = true;
        scene_only::Say("does not run", "its passes could not be made");
        return false;
    }
    if (!scene_only::MakeTextures(s.pictures, width, height) || (inputWidth != 0 && !scene_only::MakeTextures(s.inputs, inputWidth, inputHeight)))
    {
        SceneOnlyForget();
        s.retry = now + std::chrono::seconds(10);
        fprintf(stderr, "[scene only] no memory for its pictures of %ux%u: as with the option off, and another try in 10 s\n", width, height);
        return false;
    }
    s.width = width;
    s.height = height;
    s.inputWidth = inputWidth;
    s.inputHeight = inputHeight;
    for (uint32_t i = 0; i < 2; i++)
    {
        SetTextureDescriptor(g_textureDescriptorSet, scene_only::Slot(i), g_frameGeneration.textures[i].get(), width, height, RenderTextureLayout::SHADER_READ);
        SetTextureDescriptor(g_textureDescriptorSet, scene_only::Slot(2 + i), s.pictures[i].get(), width, height, RenderTextureLayout::SHADER_READ);
    }
    fprintf(stderr, "[scene only] on: two pictures of %ux%u with the interface%s\n", width, height, inputWidth != 0 ? ", and two of the scene at the generator's size" : "");
    return true;
}

// Once the frame's targets are chosen (BeginCommandList).
static void SceneOnlyBeginFrame()
{
    auto& s = g_sceneOnly;
    s.watch = g_frameGeneration.frame && s.prepared;
    s.armed = s.apart = s.mixed = s.whole = s.movie = s.fedInput = false;
    s.layer = InterfaceLayer::None;
    s.rectCount = s.draws = 0;
    if (!s.watch)
        return;

    scene_only::CheckReport();
    s.frame++;
    s.depthDraws = scene_only::DepthDraws();
    s.leastDraws = App::s_isLoading ? scene_only::LEAST_DRAWS_LOADING : scene_only::LEAST_DRAWS; // (Once: the game's thread changes it at any time.)
    s.throughIntermediary = g_backBuffer->texture == g_intermediaryBackBufferTexture.get();
    s.target = OutputTexture();

    const char* reason = nullptr;
    if (g_frameGeneration.target == FrameGeneration::Target::COPIED)
        reason = "the generator does not take the game's picture where it is drawn";
    else if (g_cmaa2OnWholePicture)
        reason = "the anti-aliasing goes over the whole picture";
    else if (g_post.lastCopy)
        reason = "SwitchPostLastCopy";
    if (reason != nullptr)
        scene_only::Say("the interface is generated too", reason);
    // (A saved frame has the whole picture in one place.)
    s.expected = reason == nullptr && !FrameDumpDue() && s.frame >= s.notBefore;
    s.armed = s.expected;
}

// Something that cannot be laid over a generated picture: the frame's picture goes to the generator as with the option off.
static void SceneOnlyCannot(const char* reason)
{
    auto& s = g_sceneOnly;
    scene_only::Say("a frame goes as with the option off", reason);
    scene_only::AddWhole();
    s.mixed = true;
    s.notBefore = s.frame + scene_only::FRAMES_AS_BEFORE;
    if (s.layer != InterfaceLayer::None)
    {
        s.layer = InterfaceLayer::None;
        g_dirtyStates.pipelineState = true;
    }
}

// Before the state of a draw is flushed, while the interface is kept apart.
static void SceneOnlyBeforeDraw(const GuestSurface* renderTarget)
{
    auto& s = g_sceneOnly;
    InterfaceLayer layer = InterfaceLayer::None;
    if (renderTarget == g_backBuffer)
    {
        s.draws++;
        const char* reason = nullptr;
        layer = scene_only::LayerOf(g_pipelineState, reason);

        float bounds[4]{};
        const bool tells = scene_only::Tells();
        const bool known = (!s.whole || tells) && scene_only::BoundsOf(bounds);
        if (tells)
            scene_only::Census(layer, known, bounds, reason);
        if (g_currentDrawVertices.data == nullptr)
            scene_only::g_check.on = false; // (Only ProcDrawPrimitiveUP draws twice.)
        if (reason != nullptr && !s.mixed)
            SceneOnlyCannot(reason);
        if (s.mixed)
            layer = InterfaceLayer::None;

        if (!known)
        {
            scene_only::AddWhole();
        }
        else if (!s.whole)
        {
            bounds[0] = std::max(bounds[0], g_scissorTestEnable ? float(g_scissorRect.left) : g_viewport.x);
            bounds[1] = std::max(bounds[1], g_scissorTestEnable ? float(g_scissorRect.top) : g_viewport.y);
            bounds[2] = std::min(bounds[2], g_scissorTestEnable ? float(g_scissorRect.right) : g_viewport.x + g_viewport.width);
            bounds[3] = std::min(bounds[3], g_scissorTestEnable ? float(g_scissorRect.bottom) : g_viewport.y + g_viewport.height);
            if (bounds[0] <= bounds[2] && bounds[1] <= bounds[3])
                scene_only::AddFloats(bounds[0], bounds[1], bounds[2], bounds[3]);
        }
    }
    if (layer != s.layer)
    {
        s.layer = layer;
        g_dirtyStates.pipelineState = true;
    }
}

static const PipelineState& SceneOnlyPipelineState(const PipelineState& state)
{
    static PipelineState s_state;
    s_state = state;
    s_state.interfaceLayer = uint8_t(g_sceneOnly.layer);
    return s_state;
}

// A movie's draw is about to be recorded. One that fills half of its target or more is what the frame shows.
static void SceneOnlyMovieDraw()
{
    auto& s = g_sceneOnly;
    if (g_renderTarget == nullptr)
        return;
    float bounds[4]{};
    const float width = float(g_renderTarget->width), height = float(g_renderTarget->height);
    if (scene_only::BoundsOf(bounds))
    {
        const float covers = std::max(0.0f, std::min(bounds[2], width) - std::max(bounds[0], 0.0f)) * std::max(0.0f, std::min(bounds[3], height) - std::max(bounds[1], 0.0f));
        if (covers < 0.5f * width * height)
            return;
    }
    if (!s.movie && s.apart)
        SceneOnlyCannot("a movie over a finished scene");
    s.notBefore = s.frame + scene_only::FRAMES_AFTER_MOVIE;
    s.movie = true;
}

// The draw that finishes the scene is recorded: the back buffer has it and nothing else. `scene`: what it was drawn from.
static void SceneOnlySceneDrawn(const GuestTexture* scene)
{
    auto& s = g_sceneOnly;
    s.armed = false;
    if (s.movie || scene_only::DepthDrawsOfFrame() < s.leastDraws)
        return; // Shown as it is, with whatever is drawn over it.

    const uint32_t turn = g_frameGeneration.turn;
    const uint32_t width = g_backBuffer->width, height = g_backBuffer->height;

    // Docked: the scene at the generator's size as it is, in place of the display's picture scaled down.
    const GuestBaseTexture* const image = scene->sourceSurface != nullptr ? static_cast<const GuestBaseTexture*>(scene->sourceSurface) : scene;
    if (s.inputWidth != 0 && scene->width == s.inputWidth && scene->height == s.inputHeight && image->format == BACKBUFFER_FORMAT &&
        (scene->sourceSurface == nullptr || scene->sourceSurface->sampleCount == RenderSampleCount::COUNT_1) && image->layout == RenderTextureLayout::SHADER_READ)
    {
        scene_only::Barrier(s.inputs[turn].get(), RenderTextureLayout::COLOR_WRITE);
        scene_only::DrawEverywhere(s.inputs[turn].get(), s.inputWidth, s.inputHeight, image->descriptorIndex);
        scene_only::Barrier(s.inputs[turn].get(), RenderTextureLayout::SHADER_READ);
        s.fedInput = true;
    }
    else if (s.inputWidth != 0)
    {
        scene_only::Say("the generator's input is scaled down from the display's picture", scene->width != s.inputWidth || scene->height != s.inputHeight ?
            "the scene is of another size than the generator's" : "the scene cannot be taken as it is");
    }

    s.late = g_uploadAllocators[g_frame].allocate(SceneOnly::MOST_RECTS * uint32_t(sizeof(float)) * 4, 16);
    AddBarrier(g_backBuffer, RenderTextureLayout::SHADER_READ);
    FlushBarriers();
    if (s.throughIntermediary)
    {
        const RenderRect everywhere(0, 0, int32_t(g_swapChain->getWidth()), int32_t(g_swapChain->getHeight()));
        s.gamma = GammaConstantsFor(Config::XboxColorCorrection, Config::Brightness, width, height);
        scene_only::Barrier(s.target, RenderTextureLayout::COLOR_WRITE);
        scene_only::DrawGamma(s.target, s.gamma, &everywhere, 1);
        scene_only::Barrier(s.target, RenderTextureLayout::SHADER_READ);
        scene_only::CheckScene(g_intermediaryBackBufferTextureDescriptorIndex);
        AddBarrier(g_backBuffer, RenderTextureLayout::COLOR_WRITE);
        FlushBarriers();
        // (Only the shader's alpha is written; it may not read the texture that it draws into, so it reads the other one.)
        scene_only::DrawRects(g_backBuffer->texture, width, height, s.startAlpha.get(), scene_only::Slot(turn), s.late, SceneOnly::MOST_RECTS);
    }
    else
    {
        scene_only::CheckScene(scene_only::Slot(turn));
        g_backBuffer->texture = s.pictures[turn].get();
        g_backBuffer->layout = RenderTextureLayout::UNKNOWN;
        AddBarrier(g_backBuffer, RenderTextureLayout::COLOR_WRITE);
        FlushBarriers();
        scene_only::DrawRects(g_backBuffer->texture, width, height, s.start.get(), scene_only::Slot(turn), s.late, SceneOnly::MOST_RECTS);
    }
    RestoreStateAfterOwnPass();
    g_dirtyStates.vertexStreamFirst = 0;
    g_dirtyStates.vertexStreamLast = 15;
    s.apart = true;
}

// One of ImGui's draws, with the constants that its vertex shader has (imgui_vs.hlsl).
static void SceneOnlyImGuiDraw(const ImDrawList& list, const ImDrawCmd& cmd, const ImGuiPushConstants& constants)
{
    auto& s = g_sceneOnly;
    s.draws++;
    if (s.whole)
        return;

    float low[2] = { std::numeric_limits<float>::max(), std::numeric_limits<float>::max() };
    float high[2] = { std::numeric_limits<float>::lowest(), std::numeric_limits<float>::lowest() };
    for (uint32_t i = 0; i < cmd.ElemCount; i++)
    {
        const ImVec2 at = list.VtxBuffer[int(cmd.VtxOffset + list.IdxBuffer[int(cmd.IdxOffset + i)])].pos;
        low[0] = std::min(low[0], at.x);
        low[1] = std::min(low[1], at.y);
        high[0] = std::max(high[0], at.x);
        high[1] = std::max(high[1], at.y);
    }
    if (constants.shaderModifier == IMGUI_SHADER_MODIFIER_TEXT_SKEW)
    {
        low[0] += std::min(constants.scale.x, 0.0f);
        high[0] += std::max(constants.scale.x, 0.0f);
    }
    else if (constants.shaderModifier != IMGUI_SHADER_MODIFIER_HORIZONTAL_MARQUEE_FADE && constants.shaderModifier != IMGUI_SHADER_MODIFIER_VERTICAL_MARQUEE_FADE)
    {
        const float origin[2] = { constants.origin.x, constants.origin.y }, scale[2] = { constants.scale.x, constants.scale.y };
        for (uint32_t i = 0; i < 2; i++)
        {
            const float a = origin[i] + (low[i] - origin[i]) * scale[i], b = origin[i] + (high[i] - origin[i]) * scale[i];
            low[i] = std::min(a, b);
            high[i] = std::max(a, b);
        }
    }
    const float left = std::max(low[0], cmd.ClipRect.x), top = std::max(low[1], cmd.ClipRect.y);
    const float right = std::min(high[0], cmd.ClipRect.z), bottom = std::min(high[1], cmd.ClipRect.w);
    if (left <= right && top <= bottom)
        scene_only::AddFloats(left, top, right, bottom);
    else if (!(left > right || top > bottom)) // A NaN.
        scene_only::AddWhole();
}

// The test: whether ImGui's draws are to be recorded once more, as they are with the option off; the framebuffer is bound then.
static bool SceneOnlyImGuiAgain()
{
    if (!scene_only::g_check.on)
        return false;
    g_commandLists[g_frame]->setFramebuffer(scene_only::FramebufferOf(scene_only::g_check.textures[0].get()));
    g_framebuffer = nullptr;
    scene_only::g_check.draws++;
    return true;
}

// Every draw of the frame is recorded. Afterwards the back buffer is what it is with the option off: the picture that goes to the generator, or the
// intermediary texture where that still has to be made from it.
static void SceneOnlyEndFrame()
{
    auto& s = g_sceneOnly;
    const uint64_t depthDraws = scene_only::DepthDrawsOfFrame();
    s.armed = false;
    s.layer = InterfaceLayer::None;
    s.scene = !s.movie && depthDraws >= s.leastDraws;
    if (!s.apart)
    {
        s.mixed = true;
        if (s.scene && s.expected)
            scene_only::Say("a frame goes as with the option off", "its scene does not come into the back buffer by the draw that is looked for");
        scene_only::Count(s.movie ? scene_only::Tally::MOVIE : s.scene ? scene_only::Tally::AS_BEFORE : scene_only::Tally::INTERFACE_ALONE, depthDraws);
        return;
    }

    s.apart = false;
    const uint32_t width = g_backBuffer->width, height = g_backBuffer->height, turn = g_frameGeneration.turn;
    float rects[SceneOnly::MOST_RECTS][4]{};
    for (uint32_t i = 0; i < s.rectCount; i++)
    {
        const auto& r = s.rects[i];
        rects[i][0] = float(r.left) * 2.0f / float(width) - 1.0f;
        rects[i][1] = 1.0f - float(r.top) * 2.0f / float(height);
        rects[i][2] = float(r.right) * 2.0f / float(width) - 1.0f;
        rects[i][3] = 1.0f - float(r.bottom) * 2.0f / float(height);
    }
    memcpy(s.late.memory, rects, sizeof(rects));

    if (s.mixed)
    {
        // As with the option off from here: the whole picture into the generator's.
        if (!s.throughIntermediary)
        {
            AddBarrier(g_backBuffer, RenderTextureLayout::SHADER_READ);
            FlushBarriers();
            scene_only::Barrier(s.target, RenderTextureLayout::COLOR_WRITE);
            scene_only::DrawEverywhere(s.target, width, height, scene_only::Slot(2 + turn));
            g_backBuffer->texture = s.target;
            g_backBuffer->layout = RenderTextureLayout::COLOR_WRITE;
        }
        scene_only::g_check.on = false;
        s.fedInput = false;
        scene_only::Count(s.movie ? scene_only::Tally::MOVIE : scene_only::Tally::AS_BEFORE, depthDraws);
        return;
    }

    AddBarrier(g_backBuffer, RenderTextureLayout::SHADER_READ);
    FlushBarriers();
    if (s.throughIntermediary && s.rectCount != 0)
    {
        // Into the display's place, which the brightness pass knows (a picture smaller than the display is in its middle).
        RenderRect places[SceneOnly::MOST_RECTS];
        for (uint32_t i = 0; i < s.rectCount; i++)
        {
            auto& r = s.rects[i];
            r = { r.left + s.gamma.viewportOffsetX, r.top + s.gamma.viewportOffsetY, r.right + s.gamma.viewportOffsetX, r.bottom + s.gamma.viewportOffsetY };
            places[i] = RenderRect(r.left, r.top, r.right, r.bottom);
        }
        s.whole &= width == g_swapChain->getWidth() && height == g_swapChain->getHeight();
        scene_only::Barrier(s.pictures[turn].get(), RenderTextureLayout::COLOR_WRITE);
        scene_only::DrawGamma(s.pictures[turn].get(), s.gamma, places, s.rectCount);
        scene_only::Barrier(s.pictures[turn].get(), RenderTextureLayout::SHADER_READ);
    }
    scene_only::CheckEnd(s.target, s.pictures[turn].get(), s.throughIntermediary ? &s.gamma : nullptr);
    g_backBuffer->texture = s.target;
    g_backBuffer->layout = RenderTextureLayout::SHADER_READ;
    scene_only::Count(s.rectCount != 0 ? scene_only::Tally::APART : scene_only::Tally::NO_INTERFACE, depthDraws);
}

// What LSFG's thread is told about the frame (FrameGenerationSubmit).
static void SceneOnlyImages(lsfg_present::FrameImages& images)
{
    const auto& s = g_sceneOnly;
    images.scene = s.scene;
    images.mixed = s.mixed;
    if (s.inputWidth != 0)
    {
        images.history[0] = scene_only::ImageOf(s.inputs[0]);
        images.history[1] = scene_only::ImageOf(s.inputs[1]);
        images.history_width = s.inputWidth;
        images.history_height = s.inputHeight;
        images.input = s.fedInput ? int(g_frameGeneration.turn) : -1;
    }
    if (s.mixed || s.rectCount == 0)
        return;
    images.ui = scene_only::ImageOf(s.pictures[g_frameGeneration.turn]);
    images.ui_whole = s.whole;
    images.ui_rects = s.rectCount;
    for (uint32_t i = 0; i < s.rectCount; i++)
    {
        const auto& r = s.rects[i];
        images.ui_rect[i] = { uint32_t(r.left), uint32_t(r.top), uint32_t(r.right - r.left), uint32_t(r.bottom - r.top) };
    }
}
