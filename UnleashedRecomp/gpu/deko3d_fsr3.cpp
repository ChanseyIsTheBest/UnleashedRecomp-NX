#include "deko3d_fsr3.h"

#include <cmath>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <iterator>
#include <memory>

#include <plume_deko3d.h>
#include <plume_deko3d_raw_compute.h>

#include "shader/deko3d/fsr3_accumulate_ps.h"
#include "shader/deko3d/fsr3_change2_ps.h"
#include "shader/deko3d/fsr3_change_ps.h"
#include "shader/deko3d/fsr3_clear_cs.h"
#include "shader/deko3d/fsr3_instability_ps.h"
#include "shader/deko3d/fsr3_mip_ps.h"
#include "shader/deko3d/fsr3_moved_cs.h"
#include "shader/deko3d/fsr3_prepare_ps.h"
#include "shader/deko3d/fsr3_sharpen_ps.h"
#include "shader/deko3d/fsr3_state_ps.h"

using namespace plume;

namespace deko3d_port::fsr3
{
    enum Pass : uint32_t { PREPARE, CHANGE, MIP, CHANGE2, STATE, INSTABILITY, ACCUMULATE, SHARPEN, PASSES };

    // The buffer of moved depths, of the state pass (its shader's binding).
    static constexpr uint32_t MOVED_SLOT = 12;

    static constexpr RenderFormat MVZ = RenderFormat::R16G16B16A16_FLOAT, YCC = RenderFormat::R10G10B10A2_UNORM, LUMA = RenderFormat::R16_FLOAT,
        ACC = RenderFormat::R8_UNORM, KEPT = RenderFormat::R8G8B8A8_UNORM, GAP = RenderFormat::R16G16_FLOAT, STATES = RenderFormat::R8G8B8A8_UNORM,
        LOCK = RenderFormat::R8_UNORM, INSTABLE = RenderFormat::R8_UNORM, HISTORY = RenderFormat::R10G10B10A2_UNORM, HELD = RenderFormat::R16_UNORM;

    struct Image
    {
        std::unique_ptr<RenderTexture> texture;
        std::unique_ptr<RenderTextureView> view;
        uint32_t slot = 0;
        RenderTextureLayout layout = RenderTextureLayout::UNKNOWN;
    };

    // The textures, all of one scene's and one output's size. Of a pair, one is the frame before's and one this frame's.
    struct Images
    {
        uint32_t width = 0, height = 0, outputWidth = 0, outputHeight = 0;
        Image luma[2], tone[2], acc[2], kept[2], history[2], held[2], mvz, ycc, state, lock, range[2], instability, gap, change, gap4, gap8;
        std::unique_ptr<RenderFramebuffer> prepareTarget[2], stateTarget[2], instabilityTarget[2], accumulateTarget[2], changeTarget, mipTarget[2],
            change2Target;
        // The nearest depths where their surfaces were the frame before, a word a pixel.
        std::unique_ptr<RenderBuffer> moved;
        MovedFrame movedFrame;
        uint32_t side = 0; // Which of the pairs the last frame wrote.
        bool history_ok = false;
        float rounding = 0.0f;
    };

    static struct
    {
        bool failed = false;
        std::unique_ptr<RenderShader> shaders[PASSES], movedShader, clearShader;
        std::unique_ptr<RenderPipeline> passes[PASSES], movedPass, clearPass;
        RenderFormat format = RenderFormat::UNKNOWN; // The target's, of the sharpening.
        std::unique_ptr<RenderSampler> samplers[3];
        std::unique_ptr<RenderBuffer> constants; // The compute passes', 512 bytes a frame.
        uint8_t* constantsMemory = nullptr;
        uint32_t constantsFrame = 0;
    } g_fsr3;
    static Images g_images;
    static constexpr uint32_t CONSTANT_FRAMES = 8, CONSTANT_BYTES = 512; // (More frames than can be on their way.)

    static bool Fail(const char* what)
    {
        g_fsr3.failed = true;
        g_images = {};
        fprintf(stderr, "[fsr3] does not run: %s could not be made\n", what);
        return false;
    }

    static bool CreatePasses(const Tables& t, RenderFormat format)
    {
        auto& f = g_fsr3;
        const auto shader = [&](const unsigned char* code, size_t size) { return t.device->createShader(code, size, "main", RenderShaderFormat::DEKO3D); };

        if (f.constantsMemory == nullptr)
        {
            static constexpr struct { const unsigned char* code; size_t size; } CODE[PASSES] = {
                { g_fsr3_prepare_ps, sizeof(g_fsr3_prepare_ps) }, { g_fsr3_change_ps, sizeof(g_fsr3_change_ps) },
                { g_fsr3_mip_ps, sizeof(g_fsr3_mip_ps) }, { g_fsr3_change2_ps, sizeof(g_fsr3_change2_ps) },
                { g_fsr3_state_ps, sizeof(g_fsr3_state_ps) }, { g_fsr3_instability_ps, sizeof(g_fsr3_instability_ps) },
                { g_fsr3_accumulate_ps, sizeof(g_fsr3_accumulate_ps) }, { g_fsr3_sharpen_ps, sizeof(g_fsr3_sharpen_ps) },
            };
            for (uint32_t i = 0; i < PASSES; i++)
                f.shaders[i] = shader(CODE[i].code, CODE[i].size);

            f.movedShader = shader(g_fsr3_moved_cs, sizeof(g_fsr3_moved_cs));
            f.clearShader = shader(g_fsr3_clear_cs, sizeof(g_fsr3_clear_cs));
            if (f.movedShader != nullptr && f.clearShader != nullptr)
            {
                f.movedPass = t.device->createComputePipeline(RenderComputePipelineDesc(t.layout, f.movedShader.get(), 8, 8, 1));
                f.clearPass = t.device->createComputePipeline(RenderComputePipelineDesc(t.layout, f.clearShader.get(), 64, 1, 1));
            }
            if (f.movedPass == nullptr || f.clearPass == nullptr || !Deko3DPipelineValid(f.movedPass.get()) || !Deko3DPipelineValid(f.clearPass.get()))
                return Fail("a compute pass");

            RenderSamplerDesc desc;
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::CLAMP;
            f.samplers[1] = t.device->createSampler(desc);
            desc.minFilter = desc.magFilter = RenderFilter::NEAREST;
            desc.mipmapMode = RenderMipmapMode::NEAREST;
            f.samplers[0] = t.device->createSampler(desc);
            desc = {};
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::BORDER;
            desc.borderColor = RenderBorderColor::TRANSPARENT_BLACK;
            f.samplers[2] = t.device->createSampler(desc);
            for (uint32_t i = 0; i < 3; i++)
            {
                if (f.samplers[i] == nullptr)
                    return Fail("a sampler");
                t.samplers->setSampler(t.samplerSlots[i], f.samplers[i].get());
            }

            f.constants = t.device->createBuffer(RenderBufferDesc::UploadBuffer(CONSTANT_FRAMES * CONSTANT_BYTES, RenderBufferFlag::CONSTANT));
            f.constantsMemory = f.constants != nullptr ? reinterpret_cast<uint8_t*>(f.constants->map()) : nullptr;
            if (f.constantsMemory == nullptr)
                return Fail("a buffer");
        }

        if (f.format != format)
        {
            f.passes[SHARPEN].reset();
            f.format = format;
        }

        const std::initializer_list<RenderFormat> formats[PASSES] = {
            { MVZ, YCC, LUMA, LUMA }, { GAP }, { GAP }, { GAP }, { STATES, ACC, LOCK, YCC, YCC }, { INSTABLE, KEPT }, { HISTORY, HELD }, { format } };
        for (uint32_t i = 0; i < PASSES; i++)
        {
            if (f.passes[i] != nullptr)
                continue;
            if (f.shaders[i] == nullptr || t.triangle == nullptr)
                return Fail("a shader");

            RenderGraphicsPipelineDesc desc;
            desc.pipelineLayout = t.layout;
            desc.vertexShader = t.triangle;
            desc.pixelShader = f.shaders[i].get();
            desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
            desc.cullMode = RenderCullMode::NONE;
            for (RenderFormat one : formats[i])
            {
                desc.renderTargetFormat[desc.renderTargetCount] = one;
                desc.renderTargetBlend[desc.renderTargetCount++] = RenderBlendDesc::Copy();
            }
            f.passes[i] = t.device->createGraphicsPipeline(desc);
            if (f.passes[i] == nullptr || !Deko3DPipelineValid(f.passes[i].get()))
                return Fail("a pass");
        }
        return true;
    }

    bool Suits(uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight)
    {
        return !g_fsr3.failed && width >= 64 && height >= 64 && outputWidth >= width && outputHeight >= height && outputWidth <= width * 3 &&
            outputHeight <= height * 3 && outputWidth <= 4096 && outputHeight <= 4096;
    }

    bool NeedsTextures(uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight)
    {
        const Images& m = g_images;
        return m.moved == nullptr || m.width != width || m.height != height || m.outputWidth != outputWidth || m.outputHeight != outputHeight;
    }

    void Drop()
    {
        g_images = {};
    }

    static bool CreateImages(const Tables& t, uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight)
    {
        if (!NeedsTextures(width, height, outputWidth, outputHeight))
            return true;

        g_images = {};
        Images& m = g_images;
        const auto half = [](uint32_t n) { return (n + 1) / 2; };
        const uint32_t w2 = half(width), h2 = half(height), w4 = half(w2), h4 = half(h2), w8 = half(w4), h8 = half(h4);
        const struct { Image* image; uint32_t width, height; RenderFormat format; } ALL[] = {
            { &m.luma[0], width, height, LUMA }, { &m.luma[1], width, height, LUMA }, { &m.tone[0], width, height, LUMA },
            { &m.tone[1], width, height, LUMA }, { &m.acc[0], width, height, ACC }, { &m.acc[1], width, height, ACC },
            { &m.kept[0], width, height, KEPT }, { &m.kept[1], width, height, KEPT },
            { &m.history[0], outputWidth, outputHeight, HISTORY }, { &m.history[1], outputWidth, outputHeight, HISTORY },
            { &m.held[0], outputWidth, outputHeight, HELD }, { &m.held[1], outputWidth, outputHeight, HELD },
            { &m.mvz, width, height, MVZ }, { &m.ycc, width, height, YCC }, { &m.state, width, height, STATES }, { &m.lock, width, height, LOCK },
            { &m.range[0], width, height, YCC }, { &m.range[1], width, height, YCC }, { &m.instability, width, height, INSTABLE },
            { &m.gap, w2, h2, GAP }, { &m.change, w2, h2, GAP }, { &m.gap4, w4, h4, GAP }, { &m.gap8, w8, h8, GAP } };
        static_assert(std::size(ALL) == TEXTURES);

        for (uint32_t i = 0; i < TEXTURES; i++)
        {
            Image& image = *ALL[i].image;
            image.texture = t.device->createTexture(RenderTextureDesc::ColorTarget(ALL[i].width, ALL[i].height, ALL[i].format));
            if (image.texture == nullptr)
                return Fail("a texture");
            image.view = image.texture->createTextureView(RenderTextureViewDesc::Texture2D(ALL[i].format));
            image.slot = t.slots[i];
            t.textures->setTexture(image.slot, image.texture.get(), RenderTextureLayout::SHADER_READ, image.view.get());
        }

        // (Room for every target there can be: the base's port 1864 found a list of four that five were put into.)
        const auto framebuffer = [&](std::initializer_list<const Image*> images) -> std::unique_ptr<RenderFramebuffer>
            {
                const RenderTexture* colors[8] = {};
                if (images.size() > std::size(colors))
                    return nullptr;
                uint32_t count = 0;
                for (const Image* image : images)
                    colors[count++] = image->texture.get();
                return t.device->createFramebuffer(RenderFramebufferDesc(colors, count, nullptr));
            };
        bool made = true;
        for (uint32_t i = 0; i < 2; i++)
        {
            m.prepareTarget[i] = framebuffer({ &m.mvz, &m.ycc, &m.luma[i], &m.tone[i] });
            m.stateTarget[i] = framebuffer({ &m.state, &m.acc[i], &m.lock, &m.range[0], &m.range[1] });
            m.instabilityTarget[i] = framebuffer({ &m.instability, &m.kept[i] });
            m.accumulateTarget[i] = framebuffer({ &m.history[i], &m.held[i] });
            m.mipTarget[i] = framebuffer({ i == 0 ? &m.gap4 : &m.gap8 });
            made = made && m.prepareTarget[i] && m.stateTarget[i] && m.instabilityTarget[i] && m.accumulateTarget[i] && m.mipTarget[i];
        }
        m.changeTarget = framebuffer({ &m.gap });
        m.change2Target = framebuffer({ &m.change });
        if (!made || m.changeTarget == nullptr || m.change2Target == nullptr)
            return Fail("a target");

        m.moved = t.device->createBuffer(RenderBufferDesc::DefaultBuffer(uint64_t(width) * height * 4, RenderBufferFlag::STORAGE));
        if (m.moved == nullptr || m.moved->getDeviceAddress() == 0)
            return Fail("a buffer");

        m.width = width, m.height = height, m.outputWidth = outputWidth, m.outputHeight = outputHeight;
        fprintf(stderr, "[fsr3] %ux%u to %ux%u\n", width, height, outputWidth, outputHeight);
        return true;
    }

    // One step's transitions, in one barrier.
    struct Transitions
    {
        RenderTextureBarrier list[16];
        uint32_t count = 0;

        void To(RenderCommandList* commandList, Image& image, RenderTextureLayout layout)
        {
            if (image.layout == layout)
                return;
            if (count == std::size(list))
                Record(commandList);
            list[count++] = RenderTextureBarrier(image.texture.get(), layout);
            image.layout = layout;
        }

        void Record(RenderCommandList* commandList, RenderBarrierStages stages = RenderBarrierStage::GRAPHICS)
        {
            if (count != 0)
                commandList->barriers(stages, nullptr, 0, list, count);
            count = 0;
        }
    };

    bool Run(RenderCommandList* commandList, const Tables& t, const Frame& frame, const Scene& scene)
    {
        auto& f = g_fsr3;
        const uint32_t width = frame.width, height = frame.height, outputWidth = frame.outputWidth, outputHeight = frame.outputHeight;
        if (!scene.ok || frame.target == nullptr || !Suits(width, height, outputWidth, outputHeight) || !CreatePasses(t, frame.format) ||
            !CreateImages(t, width, height, outputWidth, outputHeight))
        {
            return false;
        }

        Images& m = g_images;
        const uint32_t before = m.side, now = 1 - before;
        const bool fresh = scene.fresh || !m.history_ok;
        const bool clear = m.movedFrame.Next();

        m.rounding += 0.61803398875f;
        m.rounding -= std::floor(m.rounding);
        const Constants k = ConstantsOf(scene, width, height, outputWidth, outputHeight, frame.sharpness, frame.velocity != NONE, fresh, m.rounding,
            m.movedFrame.number);
        const uint32_t w2 = (width + 1) / 2, h2 = (height + 1) / 2, w4 = (w2 + 1) / 2, h4 = (h2 + 1) / 2, w8 = (w4 + 1) / 2, h8 = (h4 + 1) / 2;

        const uint32_t point = t.samplerSlots[0] << 20, linear = t.samplerSlots[1] << 20, border = t.samplerSlots[2] << 20;
        commandList->setGraphicsPipelineLayout(t.layout);
        commandList->setGraphicsDescriptorSet(t.textures, 0);
        commandList->setGraphicsDescriptorSet(t.samplers, 1);
        commandList->setGraphicsPushConstants(0, &k, 0, sizeof(k));

        Transitions transitions;
        const auto read = [&](std::initializer_list<Image*> images)
            {
                for (Image* image : images)
                    transitions.To(commandList, *image, RenderTextureLayout::SHADER_READ);
            };
        const auto write = [&](std::initializer_list<Image*> images)
            {
                for (Image* image : images)
                    transitions.To(commandList, *image, RenderTextureLayout::COLOR_WRITE);
            };
        const auto draw = [&](Pass pass, const RenderFramebuffer* target, uint32_t targetWidth, uint32_t targetHeight, std::initializer_list<uint32_t> textures)
            {
                commandList->setFramebuffer(target);
                commandList->setViewports(RenderViewport(0.0f, 0.0f, float(targetWidth), float(targetHeight)));
                commandList->setScissors(RenderRect(0, 0, int32_t(targetWidth), int32_t(targetHeight)));
                commandList->setPipeline(f.passes[pass].get());
                Deko3DBindFragmentTextures(commandList, 0, textures.begin(), uint32_t(textures.size()));
                commandList->drawInstanced(3, 1, 0, 0);
            };

        // (In the first frame or after a cut the passes read the frame before's too, and take nothing from it: k0.x.)
        read({ &m.luma[before], &m.tone[before], &m.acc[before], &m.kept[before], &m.history[before], &m.held[before] });
        write({ &m.mvz, &m.ycc, &m.luma[now], &m.tone[now] });
        transitions.Record(commandList);
        draw(PREPARE, m.prepareTarget[now].get(), width, height,
            { frame.depth | point, frame.color | point, (frame.velocity != NONE ? frame.velocity : frame.color) | point });

        read({ &m.mvz, &m.ycc, &m.luma[now], &m.tone[now] });
        transitions.Record(commandList, RenderBarrierStage::COMPUTE);

        // Pass 1's depths carried to where their surfaces were the frame before. Each dispatch ends in a barrier for what reads its words.
        const uint32_t part = (f.constantsFrame++ % CONSTANT_FRAMES) * CONSTANT_BYTES;
        const uint32_t movedWords = width * height;
        const uint32_t movedSize[8] = { width, height, m.movedFrame.number, 0 }, cleared[8] = { ~0u, 0, 0, 0, movedWords };
        memcpy(f.constantsMemory + part, movedSize, sizeof(movedSize));
        memcpy(f.constantsMemory + part + 256, cleared, sizeof(cleared));
        Deko3DRawBinds binds;
        binds.uboCount = binds.ssboCount = 1;
        binds.uboSize[0] = sizeof(movedSize);
        binds.ssboAddress[0] = m.moved->getDeviceAddress();
        binds.ssboSize[0] = movedWords * 4;
        if (clear)
        {
            binds.uboAddress[0] = f.constants->getDeviceAddress() + part + 256;
            Deko3DDispatchRaw(commandList, f.clearPass.get(), binds, (movedWords + 63) / 64, 1, 1);
        }
        binds.uboAddress[0] = f.constants->getDeviceAddress() + part;
        binds.textures[0] = Deko3DImageId(t.textures, m.mvz.slot) | Deko3DSamplerId(t.samplers, t.samplerSlots[0]) << 20;
        binds.textureCount = 1;
        Deko3DDispatchRaw(commandList, f.movedPass.get(), binds, (width + 7) / 8, (height + 7) / 8, 1);

        write({ &m.gap });
        transitions.Record(commandList);
        draw(CHANGE, m.changeTarget.get(), w2, h2, { m.tone[now].slot | linear, m.tone[before].slot | linear, m.mvz.slot | point });

        read({ &m.gap });
        write({ &m.gap4 });
        transitions.Record(commandList);
        draw(MIP, m.mipTarget[0].get(), w4, h4, { m.gap.slot | linear });

        read({ &m.gap4 });
        write({ &m.gap8 });
        transitions.Record(commandList);
        draw(MIP, m.mipTarget[1].get(), w8, h8, { m.gap4.slot | linear });

        read({ &m.gap8 });
        write({ &m.change });
        transitions.Record(commandList);
        draw(CHANGE2, m.change2Target.get(), w2, h2, { m.gap.slot | linear, m.gap4.slot | linear, m.gap8.slot | linear, m.mvz.slot | point });

        read({ &m.change });
        write({ &m.state, &m.acc[now], &m.lock, &m.range[0], &m.range[1] });
        transitions.Record(commandList);
        Deko3DBindStorage(commandList, MOVED_SLOT, m.moved->getDeviceAddress(), movedWords * 4);
        draw(STATE, m.stateTarget[now].get(), width, height,
            { m.mvz.slot | point, m.luma[now].slot | linear, m.change.slot | linear, m.acc[before].slot | linear, m.ycc.slot | linear });

        read({ &m.state, &m.acc[now], &m.lock, &m.range[0], &m.range[1] });
        write({ &m.instability, &m.kept[now] });
        transitions.Record(commandList);
        draw(INSTABILITY, m.instabilityTarget[now].get(), width, height,
            { m.mvz.slot | point, m.state.slot | linear, m.luma[now].slot | linear, m.kept[before].slot | linear });

        read({ &m.instability, &m.kept[now] });
        write({ &m.history[now], &m.held[now] });
        transitions.Record(commandList);
        draw(ACCUMULATE, m.accumulateTarget[now].get(), outputWidth, outputHeight,
            { m.ycc.slot | linear, m.history[before].slot | linear, m.mvz.slot | point, m.state.slot | linear, m.instability.slot | linear,
              m.lock.slot | point, m.held[before].slot | linear, m.change.slot | linear, m.range[0].slot | point, m.range[1].slot | point });

        read({ &m.history[now] });
        transitions.Record(commandList);
        draw(SHARPEN, frame.target, outputWidth, outputHeight, { m.history[now].slot | border });

        m.side = now;
        m.history_ok = true;
        return true;
    }
}
