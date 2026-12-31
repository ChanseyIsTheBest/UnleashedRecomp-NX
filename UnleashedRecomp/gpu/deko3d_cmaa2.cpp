#include "deko3d_cmaa2.h"

#include <cstdio>
#include <cstring>
#include <iterator>
#include <memory>

#include <plume_deko3d.h>
#include <plume_deko3d_raw_compute.h>

#include "deko3d_cmaa2_rules.h"
#include "shader/deko3d/cmaa2_apply_ps.h"
#include "shader/deko3d/cmaa2_colours_cs.h"
#include "shader/deko3d/cmaa2_edges_few_cs.h"
#include "shader/deko3d/cmaa2_edges_gather_cs.h"
#include "shader/deko3d/cmaa2_edges_gather_few_cs.h"
#include "shader/deko3d/cmaa2_edges_shared_cs.h"
#include "shader/deko3d/cmaa2_line_ps.h"
#include "shader/deko3d/cmaa2_lines_vs.h"
#include "shader/deko3d/cmaa2_ready_ps.h"
#include "shader/deko3d/cmaa2_ready_vs.h"
#include "shader/deko3d/cmaa2_shapes_cs.h"
#include "shader/deko3d/cmaa2_zs_cs.h"

using namespace plume;

namespace deko3d_port::cmaa2
{
    static constexpr RenderFormat EDGES_FORMAT = RenderFormat::R32_UINT;
    static constexpr RenderFormat SUM_FORMAT = RenderFormat::R16G16B16A16_FLOAT;
    static constexpr uint32_t FOUND_SLOT = 12; // Of the storage buffers (cmaa2_lines_vs, cmaa2_ready_vs).
    static constexpr uint8_t COLOUR = uint8_t(RenderColorWriteEnable::RED) | uint8_t(RenderColorWriteEnable::GREEN) |
        uint8_t(RenderColorWriteEnable::BLUE);
    static constexpr uint8_t ALL = uint8_t(RenderColorWriteEnable::ALL);

    enum ComputePass { SHAPES, ZS, COLOURS, EDGES, COMPUTE_PASSES = EDGES + 4 }; // The edges by the bits of Forms: 1 few registers, 2 gathered.

    static struct
    {
        bool failed = false;
        std::unique_ptr<RenderShader> computeShaders[COMPUTE_PASSES], linesVs, linePs, applyPs, readyVs, readyPs;
        std::unique_ptr<RenderPipeline> computePasses[COMPUTE_PASSES], linePass, applyLines, applyCorners;
        RenderFormat format = RenderFormat::UNKNOWN; // The picture's, of the two last ones.
        std::unique_ptr<RenderSampler> pointSampler, linearSampler;

        Sizes sizes;
        std::unique_ptr<RenderTexture> edges, sum;
        std::unique_ptr<RenderTextureView> edgesView, sumView;
        std::unique_ptr<RenderFramebuffer> sumFramebuffer;
        std::unique_ptr<RenderBuffer> found, constants;
        uint32_t edgesStored = ~0u; // The image the compute pass writes.
    } g_cmaa2;

    static bool Fail(const char* what)
    {
        g_cmaa2.failed = true;
        fprintf(stderr, "[cmaa2] does not run: %s could not be made\n", what);
        return false;
    }

    static std::unique_ptr<RenderPipeline> CreatePass(const Tables& t, const RenderShader* vs, const RenderShader* ps, RenderFormat format,
        uint8_t mask, bool add, bool points)
    {
        if (vs == nullptr || ps == nullptr)
            return nullptr;

        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = t.layout;
        desc.vertexShader = vs;
        desc.pixelShader = ps;
        desc.primitiveTopology = points ? RenderPrimitiveTopology::POINT_LIST : RenderPrimitiveTopology::TRIANGLE_LIST;
        desc.cullMode = RenderCullMode::NONE;
        desc.renderTargetCount = 1;
        desc.renderTargetFormat[0] = format;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        if (add)
        {
            desc.renderTargetBlend[0].blendEnabled = true;
            desc.renderTargetBlend[0].dstBlend = RenderBlend::ONE;
            desc.renderTargetBlend[0].dstBlendAlpha = RenderBlend::ONE;
        }
        desc.renderTargetBlend[0].renderTargetWriteMask = mask;

        // One whose shaders did not load is made all the same, and its draws are left out.
        auto pipeline = t.device->createGraphicsPipeline(desc);
        return pipeline != nullptr && Deko3DPipelineValid(pipeline.get()) ? std::move(pipeline) : nullptr;
    }

    // One of the compute passes, made at its first use.
    static bool CreateCompute(const Tables& t, uint32_t which)
    {
        static constexpr struct { const unsigned char* data; size_t size; uint32_t group[2]; } COMPUTE[COMPUTE_PASSES] =
        {
            { g_cmaa2_shapes_cs, sizeof(g_cmaa2_shapes_cs), { 8, 4 } },
            { g_cmaa2_zs_cs, sizeof(g_cmaa2_zs_cs), { 64, 1 } },
            { g_cmaa2_colours_cs, sizeof(g_cmaa2_colours_cs), { 64, 1 } },
            { g_cmaa2_edges_shared_cs, sizeof(g_cmaa2_edges_shared_cs), { 8, 4 } },
            { g_cmaa2_edges_few_cs, sizeof(g_cmaa2_edges_few_cs), { 8, 4 } },
            { g_cmaa2_edges_gather_cs, sizeof(g_cmaa2_edges_gather_cs), { 8, 4 } },
            { g_cmaa2_edges_gather_few_cs, sizeof(g_cmaa2_edges_gather_few_cs), { 8, 4 } },
        };

        auto& c = g_cmaa2;
        if (c.computePasses[which] == nullptr && c.computeShaders[which] == nullptr)
        {
            const auto& from = COMPUTE[which];
            c.computeShaders[which] = t.device->createShader(from.data, from.size, "main", RenderShaderFormat::DEKO3D);
            if (c.computeShaders[which] != nullptr)
            {
                c.computePasses[which] = t.device->createComputePipeline(RenderComputePipelineDesc(t.layout, c.computeShaders[which].get(),
                    from.group[0], from.group[1], 1));
            }
            if (c.computePasses[which] != nullptr && !Deko3DPipelineValid(c.computePasses[which].get()))
                c.computePasses[which].reset();
        }
        return c.computePasses[which] != nullptr;
    }

    static bool CreatePasses(const Tables& t, RenderFormat format)
    {
        auto& c = g_cmaa2;
        const auto shader = [&](const unsigned char* data, size_t size)
            { return t.device->createShader(data, size, "main", RenderShaderFormat::DEKO3D); };

        if (c.linePass == nullptr)
        {
            for (const uint32_t which : { uint32_t(SHAPES), uint32_t(ZS), uint32_t(COLOURS), uint32_t(EDGES) })
            {
                if (!CreateCompute(t, which))
                    return Fail("a compute pass");
            }

            c.linesVs = shader(g_cmaa2_lines_vs, sizeof(g_cmaa2_lines_vs));
            c.linePs = shader(g_cmaa2_line_ps, sizeof(g_cmaa2_line_ps));
            c.applyPs = shader(g_cmaa2_apply_ps, sizeof(g_cmaa2_apply_ps));
            c.readyVs = shader(g_cmaa2_ready_vs, sizeof(g_cmaa2_ready_vs));
            c.readyPs = shader(g_cmaa2_ready_ps, sizeof(g_cmaa2_ready_ps));
            c.linePass = CreatePass(t, c.linesVs.get(), c.linePs.get(), SUM_FORMAT, ALL, true, false);
            if (c.linePass == nullptr)
                return Fail("the pass of its lines");

            RenderSamplerDesc desc;
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::CLAMP;
            c.linearSampler = t.device->createSampler(desc);
            desc.minFilter = desc.magFilter = RenderFilter::NEAREST;
            desc.mipmapMode = RenderMipmapMode::NEAREST;
            c.pointSampler = t.device->createSampler(desc);
            if (c.linearSampler == nullptr || c.pointSampler == nullptr)
                return Fail("a sampler");
            t.samplers->setSampler(t.samplerSlots[0], c.pointSampler.get());
            t.samplers->setSampler(t.samplerSlots[1], c.linearSampler.get());
        }

        if (c.format != format)
        {
            c.applyLines = CreatePass(t, c.linesVs.get(), c.applyPs.get(), format, COLOUR, false, false);
            c.applyCorners = CreatePass(t, c.readyVs.get(), c.readyPs.get(), format, COLOUR, false, true);
            if (c.applyLines == nullptr || c.applyCorners == nullptr)
                return Fail("a last pass");
            c.format = format;
        }

        return true;
    }

    static bool CreateTextures(const Tables& t, const Sizes& sizes)
    {
        auto& c = g_cmaa2;
        if (c.found != nullptr && c.sizes.width == sizes.width && c.sizes.height == sizes.height)
            return true;

        c.sumFramebuffer.reset();
        c.edgesView.reset();
        c.sumView.reset();
        c.found.reset();

        // One that a compute pass writes too is not compressed: a store writes plain words.
        c.edges = t.device->createTexture(RenderTextureDesc::ColorTarget(sizes.EdgesWidth(), sizes.EdgesHeight(), EDGES_FORMAT,
            RenderMultisampling(), nullptr, RenderTextureFlag::STORAGE | RenderTextureFlag::NO_COMPRESSION));
        c.sum = t.device->createTexture(RenderTextureDesc::ColorTarget(sizes.width, sizes.height, SUM_FORMAT));
        if (c.edges == nullptr || c.sum == nullptr)
            return Fail("a texture");

        c.edgesView = c.edges->createTextureView(RenderTextureViewDesc::Texture2D(EDGES_FORMAT));
        c.sumView = c.sum->createTextureView(RenderTextureViewDesc::Texture2D(SUM_FORMAT));
        t.textures->setTexture(t.slots[0], c.edges.get(), RenderTextureLayout::SHADER_READ, c.edgesView.get());
        t.textures->setTexture(t.slots[2], c.sum.get(), RenderTextureLayout::SHADER_READ, c.sumView.get());
        c.edgesStored = Deko3DWriteStorageDescriptor(t.textures, t.slots[1], c.edges.get(), c.edgesView.get());

        const RenderTexture* sum = c.sum.get();
        c.sumFramebuffer = t.device->createFramebuffer(RenderFramebufferDesc(&sum, 1, nullptr));

        c.constants = t.device->createBuffer(RenderBufferDesc::UploadBuffer(256, RenderBufferFlag::CONSTANT));
        auto found = t.device->createBuffer(RenderBufferDesc::DefaultBuffer(sizes.BufferBytes(), RenderBufferFlag::STORAGE));
        if (c.edgesStored == ~0u || c.sumFramebuffer == nullptr || c.constants == nullptr || found == nullptr)
            return Fail("a buffer or a descriptor");

        const Constants constants = ConstantsOf(sizes);
        memcpy(c.constants->map(), &constants, sizeof(constants));
        c.constants->unmap();

        c.found = std::move(found);
        c.sizes = sizes;
        fprintf(stderr, "[cmaa2] runs, %ux%u, %u KB for what it finds\n", sizes.width, sizes.height, sizes.BufferBytes() / 1024);
        return true;
    }

    bool Run(RenderCommandList* commandList, const Tables& t, const Picture& picture, const Forms& forms)
    {
        auto& c = g_cmaa2;
        Sizes sizes;
        if (c.failed || picture.texture == nullptr || picture.framebuffer == nullptr || !SizesOf(picture.width, picture.height, sizes) ||
            !CreatePasses(t, picture.format) || !CreateTextures(t, sizes))
        {
            return false;
        }

        const uint32_t form = EDGES + (forms.fewRegisters ? 1 : 0) + (forms.gathered ? 2 : 0);
        const RenderPipeline* const edgesPass = c.computePasses[CreateCompute(t, form) ? form : uint32_t(EDGES)].get();
        const auto step = [&](const char* name)
            {
                if (t.step != nullptr)
                    t.step(name);
            };

        const uint32_t point = Deko3DSamplerId(t.samplers, t.samplerSlots[0]) << 20;
        const uint32_t linear = Deko3DSamplerId(t.samplers, t.samplerSlots[1]) << 20;
        const uint32_t colour = Deko3DImageId(t.textures, picture.slot);
        const Constants constants = ConstantsOf(sizes);
        const uint64_t found = c.found->getDeviceAddress();
        const uint32_t foundBytes = sizes.BufferBytes();

        commandList->setGraphicsPipelineLayout(t.layout);
        commandList->setGraphicsDescriptorSet(t.textures, 0);
        commandList->setGraphicsDescriptorSet(t.samplers, 1);

        // The edges, the shapes, the Zs and the corners' colours, each a compute pass that ends in a barrier for what
        // reads its words. The sum is bound and cleared before them: no draw writes the picture while they read it.
        step("CMAA2 clear");
        const RenderTextureBarrier first[] =
        {
            RenderTextureBarrier(picture.texture, RenderTextureLayout::SHADER_READ),
            RenderTextureBarrier(c.edges.get(), RenderTextureLayout::GENERAL),
            RenderTextureBarrier(c.sum.get(), RenderTextureLayout::COLOR_WRITE),
        };
        commandList->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COMPUTE, first, uint32_t(std::size(first)));
        commandList->setFramebuffer(c.sumFramebuffer.get());
        commandList->clearColor(0, RenderColor(0.0f, 0.0f, 0.0f, 0.0f));

        Deko3DRawBinds binds;
        binds.uboCount = binds.ssboCount = binds.textureCount = binds.imageCount = 1;
        binds.uboAddress[0] = c.constants->getDeviceAddress();
        binds.uboSize[0] = sizeof(Constants);
        binds.ssboAddress[0] = found;
        binds.ssboSize[0] = foundBytes;
        binds.textures[0] = colour | point;
        binds.images[0] = c.edgesStored;
        step("CMAA2 edges");
        Deko3DDispatchRaw(commandList, edgesPass, binds, (sizes.EdgesWidth() + 7) / 8, (sizes.EdgesHeight() + 3) / 4, 1);
        binds.textures[0] = Deko3DImageId(t.textures, t.slots[0]) | point;
        binds.imageCount = 0;
        step("CMAA2 shapes");
        Deko3DDispatchRaw(commandList, c.computePasses[SHAPES].get(), binds, (sizes.CellsAcross() + 7) / 8, (sizes.CellsDown() + 3) / 4, 1);
        step("CMAA2 Zs");
        Deko3DDispatchRaw(commandList, c.computePasses[ZS].get(), binds, Z_THREADS / 64, 1, 1);
        binds.textures[0] = colour | linear;
        step("CMAA2 colours");
        Deko3DDispatchRaw(commandList, c.computePasses[COLOURS].get(), binds, COLOUR_THREADS / 64, 1, 1);

        // The draws take their counts from the buffer, which the GPU's front end reads: it waits for all before (the copy stage).
        const RenderBufferBarrier counts(c.found.get(), RenderBufferAccess::READ);
        commandList->barriers(RenderBarrierStage::GRAPHICS | RenderBarrierStage::COPY, &counts, 1, nullptr, 0);
        commandList->setGraphicsPushConstants(0, &constants, 0, sizeof(constants));
        Deko3DBindStorage(commandList, FOUND_SLOT, found, foundBytes);
        commandList->setViewports(RenderViewport(0.0f, 0.0f, float(sizes.width), float(sizes.height)));
        commandList->setScissors(RenderRect(0, 0, int32_t(sizes.width), int32_t(sizes.height)));

        const auto draw = [&](const RenderPipeline* pipeline, uint32_t texture, uint32_t which)
            {
                commandList->setPipeline(pipeline);
                Deko3DBindFragmentTextures(commandList, 0, &texture, 1);
                Deko3DNextDrawIndirect(commandList, found + which * 16);
                commandList->drawInstanced(3, 1, 0, 0);
            };

        // What the Zs blend, added up; then into the picture, and the corners over them, which have it in their own sum.
        step("CMAA2 lines");
        draw(c.linePass.get(), picture.slot | (t.samplerSlots[1] << 20), 1);

        step("CMAA2 apply lines");
        const RenderTextureBarrier last[] =
        {
            RenderTextureBarrier(c.sum.get(), RenderTextureLayout::SHADER_READ),
            RenderTextureBarrier(picture.texture, RenderTextureLayout::COLOR_WRITE),
        };
        commandList->barriers(RenderBarrierStage::GRAPHICS, last, uint32_t(std::size(last)));
        commandList->setFramebuffer(picture.framebuffer);
        draw(c.applyLines.get(), t.slots[2] | (t.samplerSlots[0] << 20), 1);
        step("CMAA2 apply corners");
        draw(c.applyCorners.get(), t.slots[2] | (t.samplerSlots[0] << 20), 0);
        return true;
    }
}
