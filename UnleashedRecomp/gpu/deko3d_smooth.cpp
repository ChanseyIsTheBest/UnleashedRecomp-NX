#include "deko3d_smooth.h"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>
#include <vector>

#include <plume_deko3d.h>
#include <plume_deko3d_raw_compute.h>
#include <zstd.h>

#include "../../thirdparty/smaa/AreaTexPacked.h"
#include "../../thirdparty/smaa/SearchTex.h"
#include "shader/deko3d/copy_scene_ps.h"
#include "shader/deko3d/fxaa_ordered_ps.h"
#include "shader/deko3d/fxaa_ps.h"
#include "shader/deko3d/smaa_blend_ps.h"
#include "shader/deko3d/smaa_edges_copy_ps.h"
#include "shader/deko3d/smaa_edges_ps.h"
#include "shader/deko3d/smaa_edges_short_copy_ps.h"
#include "shader/deko3d/smaa_edges_short_ps.h"
#include "shader/deko3d/smaa_weights_both_ps.h"
#include "shader/deko3d/smaa_weights_ps.h"

using namespace plume;

namespace deko3d_port::smooth
{
    // The base's defaults. FXAA: the contrast an edge needs, relative to its brightest luma (the console form's), and at least. SMAA: the
    // threshold of its medium preset, whose eight search steps the weights' shader has.
    static constexpr float FXAA_THRESHOLD = 0.125f, FXAA_THRESHOLD_LEAST = 0.0625f;
    static constexpr float SMAA_THRESHOLD = 0.1f;

    // SMAA's mask, a depth buffer: 1 where there is an edge, 0.5 where only a neighbour's can change the pixel, 0 elsewhere. The two passes
    // after the edges are drawn at a depth between them.
    static constexpr RenderFormat EDGES_FORMAT = RenderFormat::R8G8_UNORM, WEIGHTS_FORMAT = RenderFormat::R8G8B8A8_UNORM,
        MASK_FORMAT = RenderFormat::D16_UNORM;
    static constexpr float WEIGHTS_DEPTH = 0.75f, BLEND_DEPTH = 0.25f;

    static constexpr uint32_t AREA_WIDTH = 160, AREA_HEIGHT = 560;
    static_assert(areaTexPacked_size == AREA_WIDTH * AREA_HEIGHT * 2 && sizeof(searchTexBytes) == SEARCHTEX_WIDTH * SEARCHTEX_HEIGHT);

    // Frames until textures that could not be made (no memory at that moment) are tried again.
    static constexpr uint32_t RETRY_FRAMES = 60;

    enum Slot { OWN, EDGES, WEIGHTS, AREA, SEARCH };
    enum class Mask { NONE, IGNORED, WRITTEN, TESTED };
    enum class With { NOTHING, MASK, EDGES }; // A target of the caller's, and what is bound beside it: the mask, or the edges before it and the mask.
    enum Search { ONE_END, BOTH_ENDS, SEARCHES };

    struct Constants // smooth_common.glsli's.
    {
        float scale[2], size[2];
        uint32_t unused[2];
        float param[2];
    };
    static_assert(sizeof(Constants) == 32);

    struct EdgesConstants // smaa_edges_short.glsli's.
    {
        float scale[2], half[2];
        float luma[3], threshold;
        float four[2], unused[2];
    };
    static_assert(sizeof(EdgesConstants) == 48);

    struct Image
    {
        std::unique_ptr<RenderTexture> texture;
        std::unique_ptr<RenderTextureView> view;
        RenderTextureLayout layout = RenderTextureLayout::UNKNOWN;
        uint32_t width = 0, height = 0;
        RenderFormat format = RenderFormat::UNKNOWN;

        bool Is(uint32_t w, uint32_t h, RenderFormat f) const
        {
            return texture != nullptr && width == w && height == h && format == f;
        }
    };

    static struct
    {
        bool failed[2] = {};
        uint32_t wait = 0;
        std::unique_ptr<RenderSampler> pointSampler, linearSampler;
        std::unique_ptr<RenderShader> fxaaPs[2], copyPs, edgesPs[2], edgesCopyPs[2], weightsPs[SEARCHES], blendPs; // [2]: as they were; Forms::fxaaOrdered, shortEdges
        // For the target's format.
        RenderFormat fxaaFormat = RenderFormat::UNKNOWN, smaaFormat = RenderFormat::UNKNOWN;
        std::unique_ptr<RenderPipeline> fxaa[2], edges[2], edgesCopy[2], weights[SEARCHES], copy, blend;

        Image own, edgesImage, weightsImage, mask, area, search;
        std::unique_ptr<RenderFramebuffer> ownFramebuffer, edgesFramebuffer, edgesCopyFramebuffer, weightsFramebuffer, ownMaskFramebuffer;
        // The caller's targets with SMAA's own beside them, or for FXAA without.
        struct { const RenderTexture* texture; With with; std::unique_ptr<RenderFramebuffer> framebuffer; } targets[16];
        std::unique_ptr<RenderBuffer> tables; // The two tables' bytes, until they are in their textures.
        uint32_t tablesFrames = 0; // Frames until the bytes are given up: the GPU has copied them long before.
    } g;

    static bool Fail(Method method, const char* what)
    {
        g.failed[uint32_t(method)] = true;
        fprintf(stderr, "[%s] does not run: %s could not be made\n", method == Method::Fxaa ? "fxaa" : "smaa", what);
        return false;
    }

    static std::unique_ptr<RenderPipeline> CreatePass(const Tables& t, const RenderShader* ps, std::initializer_list<RenderFormat> formats, Mask mask,
        bool colourAlone = false)
    {
        if (t.triangle == nullptr || ps == nullptr)
            return nullptr;

        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = t.layout;
        desc.vertexShader = t.triangle;
        desc.pixelShader = ps;
        desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
        desc.cullMode = RenderCullMode::NONE;
        for (RenderFormat format : formats)
        {
            desc.renderTargetFormat[desc.renderTargetCount] = format;
            desc.renderTargetBlend[desc.renderTargetCount++] = RenderBlendDesc::Copy();
        }
        if (colourAlone)
        {
            desc.renderTargetBlend[0].renderTargetWriteMask = uint8_t(RenderColorWriteEnable::RED) | uint8_t(RenderColorWriteEnable::GREEN) |
                uint8_t(RenderColorWriteEnable::BLUE);
        }
        if (mask != Mask::NONE)
            desc.depthTargetFormat = MASK_FORMAT;
        if (mask == Mask::WRITTEN || mask == Mask::TESTED)
        {
            desc.depthEnabled = true;
            desc.depthWriteEnabled = mask == Mask::WRITTEN;
            desc.depthFunction = mask == Mask::WRITTEN ? RenderComparisonFunction::ALWAYS : RenderComparisonFunction::LESS;
        }

        // One whose shaders did not load is made all the same, and its draws are left out.
        auto pipeline = t.device->createGraphicsPipeline(desc);
        return pipeline != nullptr && Deko3DPipelineValid(pipeline.get()) ? std::move(pipeline) : nullptr;
    }

    static uint32_t SearchOf(const Forms& forms)
    {
        return forms.ends >= 2 ? BOTH_ENDS : ONE_END;
    }

    static bool CreatePasses(const Tables& t, Method method, RenderFormat format, const Forms& forms)
    {
        const auto shader = [&](std::unique_ptr<RenderShader>& kept, const unsigned char* data, size_t size)
            {
                if (kept == nullptr)
                    kept = t.device->createShader(data, size, "main", RenderShaderFormat::DEKO3D);
                return kept.get();
            };

        if (g.linearSampler == nullptr)
        {
            RenderSamplerDesc desc;
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::CLAMP;
            g.linearSampler = t.device->createSampler(desc);
            desc.minFilter = desc.magFilter = RenderFilter::NEAREST;
            desc.mipmapMode = RenderMipmapMode::NEAREST;
            g.pointSampler = t.device->createSampler(desc);
            if (g.linearSampler == nullptr || g.pointSampler == nullptr)
            {
                g.linearSampler.reset();
                return Fail(method, "a sampler");
            }
            t.samplers->setSampler(t.samplerSlots[0], g.pointSampler.get());
            t.samplers->setSampler(t.samplerSlots[1], g.linearSampler.get());
        }

        if (method == Method::Fxaa)
        {
            if (g.fxaaFormat != format)
            {
                g.fxaa[0].reset();
                g.fxaa[1].reset();
                g.fxaaFormat = format;
            }
            auto& pass = g.fxaa[forms.fxaaOrdered];
            if (pass == nullptr)
            {
                pass = CreatePass(t, forms.fxaaOrdered ? shader(g.fxaaPs[1], g_fxaa_ordered_ps, sizeof(g_fxaa_ordered_ps)) :
                    shader(g.fxaaPs[0], g_fxaa_ps, sizeof(g_fxaa_ps)), { format }, Mask::NONE);
            }
            return pass != nullptr || Fail(method, "its pass");
        }

        if (g.smaaFormat != format)
        {
            g.edgesCopy[0].reset();
            g.edgesCopy[1].reset();
            g.copy = CreatePass(t, shader(g.copyPs, g_copy_scene_ps, sizeof(g_copy_scene_ps)), { format }, Mask::IGNORED);
            g.blend = CreatePass(t, shader(g.blendPs, g_smaa_blend_ps, sizeof(g_smaa_blend_ps)), { format }, Mask::TESTED, true);
            if (g.copy == nullptr || g.blend == nullptr)
                return Fail(method, "a pass");
            g.smaaFormat = format;
        }

        // The forms asked for, each made at its first use.
        const uint32_t edges = forms.shortEdges ? 1 : 0, search = SearchOf(forms);
        if (g.edges[edges] == nullptr)
        {
            g.edges[edges] = CreatePass(t, edges != 0 ? shader(g.edgesPs[1], g_smaa_edges_short_ps, sizeof(g_smaa_edges_short_ps)) :
                shader(g.edgesPs[0], g_smaa_edges_ps, sizeof(g_smaa_edges_ps)), { EDGES_FORMAT }, Mask::WRITTEN);
        }
        if (g.edgesCopy[edges] == nullptr)
        {
            g.edgesCopy[edges] = CreatePass(t, edges != 0 ? shader(g.edgesCopyPs[1], g_smaa_edges_short_copy_ps, sizeof(g_smaa_edges_short_copy_ps)) :
                shader(g.edgesCopyPs[0], g_smaa_edges_copy_ps, sizeof(g_smaa_edges_copy_ps)), { EDGES_FORMAT, format }, Mask::WRITTEN);
        }
        if (g.weights[search] == nullptr)
        {
            static constexpr struct { const unsigned char* data; size_t size; } SHADERS[SEARCHES] = { { g_smaa_weights_ps, sizeof(g_smaa_weights_ps) },
                { g_smaa_weights_both_ps, sizeof(g_smaa_weights_both_ps) } };
            g.weights[search] = CreatePass(t, shader(g.weightsPs[search], SHADERS[search].data, SHADERS[search].size), { WEIGHTS_FORMAT }, Mask::TESTED);
        }
        return (g.edges[edges] != nullptr && g.edgesCopy[edges] != nullptr && g.weights[search] != nullptr) || Fail(method, "a pass");
    }

    // slot: Tables::slots' (none for the mask).
    static bool CreateImage(const Tables& t, Image& image, uint32_t width, uint32_t height, RenderFormat format, int slot, bool target = true)
    {
        if (image.Is(width, height, format))
            return true;

        image = {};
        auto texture = t.device->createTexture(format == MASK_FORMAT ? RenderTextureDesc::DepthTarget(width, height, format) :
            target ? RenderTextureDesc::ColorTarget(width, height, format) : RenderTextureDesc::Texture2D(width, height, 1, format));
        if (texture == nullptr)
            return false;
        if (slot >= 0)
        {
            image.view = texture->createTextureView(RenderTextureViewDesc::Texture2D(format));
            if (image.view == nullptr)
                return false;
            t.textures->setTexture(t.slots[slot], texture.get(), RenderTextureLayout::SHADER_READ, image.view.get());
        }
        image.texture = std::move(texture);
        image.width = width;
        image.height = height;
        image.format = format;
        return true;
    }

    static std::unique_ptr<RenderFramebuffer> CreateFramebuffer(const Tables& t, std::initializer_list<const RenderTexture*> colours, const RenderTexture* depth)
    {
        const RenderTexture* list[2] = {};
        uint32_t count = 0;
        for (const RenderTexture* colour : colours)
            list[count++] = colour;
        return t.device->createFramebuffer(RenderFramebufferDesc(list, count, depth));
    }

    static constexpr uint32_t Pitch(uint32_t bytes)
    {
        return (bytes + 255) & ~255u;
    }

    static bool CreateTables(const Tables& t)
    {
        if (g.area.texture != nullptr && g.search.texture != nullptr)
            return true;

        const uint32_t areaPitch = Pitch(AREA_WIDTH * 2), searchPitch = Pitch(SEARCHTEX_WIDTH);
        std::vector<uint8_t> area(areaTexPacked_size);
        if (ZSTD_decompress(area.data(), area.size(), areaTexPacked, sizeof(areaTexPacked)) != area.size())
            return Fail(Method::Smaa, "its area table");

        g.tables = t.device->createBuffer(RenderBufferDesc::UploadBuffer(uint64_t(areaPitch) * AREA_HEIGHT + searchPitch * SEARCHTEX_HEIGHT));
        uint8_t* const bytes = g.tables != nullptr ? static_cast<uint8_t*>(g.tables->map()) : nullptr;
        if (bytes == nullptr || !CreateImage(t, g.area, AREA_WIDTH, AREA_HEIGHT, RenderFormat::R8G8_UNORM, AREA, false) ||
            !CreateImage(t, g.search, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, RenderFormat::R8_UNORM, SEARCH, false))
        {
            g.tables.reset();
            g.area = {};
            g.search = {};
            return false;
        }
        for (uint32_t y = 0; y < AREA_HEIGHT; y++)
            memcpy(bytes + size_t(y) * areaPitch, area.data() + size_t(y) * AREA_WIDTH * 2, AREA_WIDTH * 2);
        for (uint32_t y = 0; y < SEARCHTEX_HEIGHT; y++)
            memcpy(bytes + size_t(AREA_HEIGHT) * areaPitch + size_t(y) * searchPitch, searchTexBytes + size_t(y) * SEARCHTEX_WIDTH, SEARCHTEX_WIDTH);
        g.tables->unmap();
        g.tablesFrames = 0;
        return true;
    }

    static bool HasTextures(Method method, const Picture& source, RenderFormat format, bool own)
    {
        const uint32_t w = source.width, h = source.height;
        if (own && !g.own.Is(w, h, format))
            return false;
        return method == Method::Fxaa ||
            (g.edgesImage.Is(w, h, EDGES_FORMAT) && g.weightsImage.Is(w, h, WEIGHTS_FORMAT) && g.mask.Is(w, h, MASK_FORMAT));
    }

    bool NeedsTextures(Method method, const Picture& source, RenderFormat format, const RenderTexture* target)
    {
        return !g.failed[uint32_t(method)] && g.wait <= 1 && !HasTextures(method, source, format, target == nullptr);
    }

    static bool CreateTextures(const Tables& t, Method method, const Picture& source, RenderFormat format, bool own)
    {
        const uint32_t w = source.width, h = source.height;
        if (own && !g.own.Is(w, h, format))
        {
            g.ownFramebuffer.reset();
            g.edgesCopyFramebuffer.reset();
            g.ownMaskFramebuffer.reset();
            if (!CreateImage(t, g.own, w, h, format, OWN))
                return false;
            g.ownFramebuffer = CreateFramebuffer(t, { g.own.texture.get() }, nullptr);
            if (g.ownFramebuffer == nullptr)
                return false;
        }
        if (method == Method::Fxaa)
            return true;

        if (!HasTextures(method, source, format, false))
        {
            // What names the old mask and edges goes with them.
            ForgetTargets();
            g.edgesFramebuffer.reset();
            g.edgesCopyFramebuffer.reset();
            g.weightsFramebuffer.reset();
            g.ownMaskFramebuffer.reset();
            if (!CreateImage(t, g.edgesImage, w, h, EDGES_FORMAT, EDGES) || !CreateImage(t, g.weightsImage, w, h, WEIGHTS_FORMAT, WEIGHTS) ||
                !CreateImage(t, g.mask, w, h, MASK_FORMAT, -1))
            {
                return false;
            }
        }
        if (g.edgesFramebuffer == nullptr)
            g.edgesFramebuffer = CreateFramebuffer(t, { g.edgesImage.texture.get() }, g.mask.texture.get());
        if (g.weightsFramebuffer == nullptr)
            g.weightsFramebuffer = CreateFramebuffer(t, { g.weightsImage.texture.get() }, g.mask.texture.get());
        if (own && g.edgesCopyFramebuffer == nullptr)
            g.edgesCopyFramebuffer = CreateFramebuffer(t, { g.edgesImage.texture.get(), g.own.texture.get() }, g.mask.texture.get());
        if (own && g.ownMaskFramebuffer == nullptr)
            g.ownMaskFramebuffer = CreateFramebuffer(t, { g.own.texture.get() }, g.mask.texture.get());
        return g.edgesFramebuffer != nullptr && g.weightsFramebuffer != nullptr &&
            (!own || (g.edgesCopyFramebuffer != nullptr && g.ownMaskFramebuffer != nullptr)) && CreateTables(t);
    }

    // The caller's texture as a target, alone or with SMAA's own. Made for each image of the swap chain once.
    static const RenderFramebuffer* TargetFramebuffer(const Tables& t, const RenderTexture* texture, With with)
    {
        for (auto& target : g.targets)
        {
            if (target.framebuffer != nullptr && target.texture == texture && target.with == with)
                return target.framebuffer.get();
        }
        for (auto& target : g.targets)
        {
            if (target.framebuffer == nullptr)
            {
                const RenderTexture* const mask = with != With::NOTHING ? g.mask.texture.get() : nullptr;
                target.framebuffer = with == With::EDGES ? CreateFramebuffer(t, { g.edgesImage.texture.get(), texture }, mask) :
                    CreateFramebuffer(t, { texture }, mask);
                target.texture = texture;
                target.with = with;
                return target.framebuffer.get();
            }
        }
        return nullptr;
    }

    bool Prepare(const Tables& t, Method method, const Picture& source, RenderFormat format, const RenderTexture* target, const Forms& forms)
    {
        if (g.failed[uint32_t(method)] || source.width == 0 || source.height == 0 || (g.wait != 0 && --g.wait != 0) ||
            !CreatePasses(t, method, format, forms))
        {
            return false;
        }
        if (CreateTextures(t, method, source, format, target == nullptr))
        {
            return target == nullptr || (method == Method::Fxaa ? TargetFramebuffer(t, target, With::NOTHING) != nullptr :
                TargetFramebuffer(t, target, With::MASK) != nullptr && (!forms.copyWithEdges || TargetFramebuffer(t, target, With::EDGES) != nullptr));
        }
        if (g.failed[uint32_t(method)])
            return false;

        // No memory at the moment, most likely.
        ForgetTargets();
        g.ownFramebuffer.reset();
        g.edgesFramebuffer.reset();
        g.edgesCopyFramebuffer.reset();
        g.weightsFramebuffer.reset();
        g.ownMaskFramebuffer.reset();
        g.own = {};
        g.edgesImage = {};
        g.weightsImage = {};
        g.mask = {};
        g.wait = RETRY_FRAMES;
        static uint32_t s_lines;
        if (s_lines++ < 8)
            fprintf(stderr, "[%s] its textures could not be made (%ux%u): left out for %u frames\n", method == Method::Fxaa ? "fxaa" : "smaa", source.width,
                source.height, RETRY_FRAMES);
        return false;
    }

    struct Barriers
    {
        RenderTextureBarrier list[4];
        uint32_t count = 0;

        void Add(Image& image, RenderTextureLayout layout)
        {
            if (image.layout != layout)
                list[count++] = RenderTextureBarrier(image.texture.get(), layout);
            image.layout = layout;
        }

        void Record(RenderCommandList* commandList, RenderBarrierStages stages = RenderBarrierStage::GRAPHICS)
        {
            if (count != 0)
                commandList->barriers(stages, list, count);
            count = 0;
        }
    };

    static void CopyTables(RenderCommandList* commandList)
    {
        if (g.tables == nullptr)
            return;
        if (g.tablesFrames++ != 0)
        {
            if (g.tablesFrames > 8)
                g.tables.reset();
            return;
        }

        const uint32_t areaPitch = Pitch(AREA_WIDTH * 2), searchPitch = Pitch(SEARCHTEX_WIDTH);
        Barriers barriers;
        barriers.Add(g.area, RenderTextureLayout::COPY_DEST);
        barriers.Add(g.search, RenderTextureLayout::COPY_DEST);
        barriers.Record(commandList, RenderBarrierStage::COPY);
        commandList->copyTextureRegion(RenderTextureCopyLocation::Subresource(g.area.texture.get()),
            RenderTextureCopyLocation::PlacedFootprint(g.tables.get(), g.area.format, AREA_WIDTH, AREA_HEIGHT, 1, areaPitch / 2, 0));
        commandList->copyTextureRegion(RenderTextureCopyLocation::Subresource(g.search.texture.get()),
            RenderTextureCopyLocation::PlacedFootprint(g.tables.get(), g.search.format, SEARCHTEX_WIDTH, SEARCHTEX_HEIGHT, 1, searchPitch,
                uint64_t(areaPitch) * AREA_HEIGHT));
        barriers.Add(g.area, RenderTextureLayout::SHADER_READ);
        barriers.Add(g.search, RenderTextureLayout::SHADER_READ);
        barriers.Record(commandList, RenderBarrierStage::GRAPHICS | RenderBarrierStage::COPY);
    }

    void Run(RenderCommandList* commandList, const Tables& t, Method method, const Picture& source, const RenderTexture* target, const Forms& forms)
    {
        const bool own = target == nullptr;
        const uint32_t point = t.samplerSlots[0] << 20, linear = t.samplerSlots[1] << 20;
        const uint32_t w = source.width, h = source.height;
        const RenderFramebuffer* const last = own ? (method == Method::Fxaa ? g.ownFramebuffer.get() : g.ownMaskFramebuffer.get()) :
            TargetFramebuffer(t, target, method == Method::Fxaa ? With::NOTHING : With::MASK);

        if (method == Method::Smaa)
            CopyTables(commandList);

        commandList->setGraphicsPipelineLayout(t.layout);
        commandList->setGraphicsDescriptorSet(t.textures, 0);
        commandList->setGraphicsDescriptorSet(t.samplers, 1);

        const auto constantsOf = [&](float param0, float param1)
            { return Constants{ { 1.0f / float(w), 1.0f / float(h) }, { float(w), float(h) }, {}, { param0, param1 } }; };
        const auto draw = [&](const RenderFramebuffer* framebuffer, const RenderPipeline* pipeline, std::initializer_list<uint32_t> textures, float depth,
            const auto& constants)
            {
                commandList->setFramebuffer(framebuffer);
                commandList->setViewports(depth < 0.0f ? RenderViewport(0.0f, 0.0f, float(w), float(h)) :
                    RenderViewport(0.0f, 0.0f, float(w), float(h), depth, depth));
                commandList->setScissors(RenderRect(0, 0, int32_t(w), int32_t(h)));
                commandList->setPipeline(pipeline);
                commandList->setGraphicsPushConstants(0, &constants, 0, sizeof(constants));
                Deko3DBindFragmentTextures(commandList, 0, textures.begin(), uint32_t(textures.size()));
                commandList->drawInstanced(3, 1, 0, 0);
            };
        const auto step = [&](const char* name)
            {
                if (t.step != nullptr)
                    t.step(name);
            };

        Barriers barriers;
        if (method == Method::Fxaa)
        {
            if (own)
                barriers.Add(g.own, RenderTextureLayout::COLOR_WRITE);
            barriers.Record(commandList);
            draw(last, g.fxaa[forms.fxaaOrdered].get(), { source.slot | linear }, -1.0f, constantsOf(FXAA_THRESHOLD, FXAA_THRESHOLD_LEAST));
        }
        else
        {
            // The edges and the mask, and with them the picture as it is, for the last pass to change; or that by a draw of its own (below).
            const uint32_t edges = forms.shortEdges ? 1 : 0;
            const bool copies = own || forms.copyWithEdges;
            const RenderFramebuffer* const first = own ? g.edgesCopyFramebuffer.get() : copies ? TargetFramebuffer(t, target, With::EDGES) :
                g.edgesFramebuffer.get();
            const RenderPipeline* const edgesPass = copies ? g.edgesCopy[edges].get() : g.edges[edges].get();
            step(copies ? "SMAA edges, copy" : "SMAA edges");
            if (own)
                barriers.Add(g.own, RenderTextureLayout::COLOR_WRITE);
            barriers.Add(g.edgesImage, RenderTextureLayout::COLOR_WRITE);
            barriers.Add(g.weightsImage, RenderTextureLayout::COLOR_WRITE);
            barriers.Add(g.mask, RenderTextureLayout::DEPTH_WRITE);
            barriers.Record(commandList);
            if (forms.shortEdges)
            {
                draw(first, edgesPass, { source.slot | point }, -1.0f, EdgesConstants{ { 1.0f / float(w), 1.0f / float(h) }, { float(w) * 0.5f, float(h) * 0.5f },
                    { 0.2126f, 0.7152f, 0.0722f }, SMAA_THRESHOLD, { 4.0f / float(w), 4.0f / float(h) }, {} });
            }
            else
                draw(first, edgesPass, { source.slot | point }, -1.0f, constantsOf(SMAA_THRESHOLD, 0.0f));

            // The weights, where there are edges; none elsewhere.
            step("SMAA weights");
            barriers.Add(g.edgesImage, RenderTextureLayout::SHADER_READ);
            barriers.Record(commandList);
            commandList->setFramebuffer(g.weightsFramebuffer.get());
            commandList->clearColor(0, RenderColor(0.0f, 0.0f, 0.0f, 0.0f));
            draw(g.weightsFramebuffer.get(), g.weights[SearchOf(forms)].get(), { t.slots[EDGES] | linear, t.slots[AREA] | linear, t.slots[SEARCH] | linear },
                WEIGHTS_DEPTH, constantsOf(0.0f, 0.0f));

            // Over the picture in the target what changes.
            if (!copies)
            {
                step("SMAA copy");
                draw(last, g.copy.get(), { source.slot | point }, -1.0f, constantsOf(0.0f, 0.0f));
            }
            step("SMAA blend");
            barriers.Add(g.weightsImage, RenderTextureLayout::SHADER_READ);
            barriers.Record(commandList);
            draw(last, g.blend.get(), { source.slot | linear, t.slots[WEIGHTS] | linear }, BLEND_DEPTH, constantsOf(0.0f, 0.0f));
        }

        if (own)
        {
            barriers.Add(g.own, RenderTextureLayout::SHADER_READ);
            barriers.Record(commandList);
        }

        static uint32_t s_said[4];
        if (s_said[0] != w || s_said[1] != h || s_said[2] != uint32_t(method) + 1 || s_said[3] != uint32_t(own))
        {
            s_said[0] = w, s_said[1] = h, s_said[2] = uint32_t(method) + 1, s_said[3] = uint32_t(own);
            fprintf(stderr, "[%s] runs, %ux%u, %s\n", method == Method::Fxaa ? "fxaa" : "smaa", w, h, own ? "before the scene is resized" : "in the copy's place");
        }
    }

    RenderTexture* Own()
    {
        return g.own.texture.get();
    }

    void ForgetTargets()
    {
        for (auto& target : g.targets)
        {
            target.framebuffer.reset();
            target.texture = nullptr;
        }
    }
}
