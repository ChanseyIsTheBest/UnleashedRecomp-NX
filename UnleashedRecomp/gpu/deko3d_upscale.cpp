#include "deko3d_upscale.h"

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <memory>

#include <plume_deko3d.h>
#include <plume_deko3d_raw_compute.h>

#include "shader/deko3d/copy_scene_ps.h"
#include "shader/deko3d/fsr1_easu_ps.h"
#include "shader/deko3d/fsr1_rcas_ps.h"
#include "shader/deko3d/mako_gather_ps.h"
#include "shader/deko3d/mako_gather_regs_ps.h"
#include "shader/deko3d/mako_ps.h"

using namespace plume;

namespace deko3d_port::upscale
{
    // Four texels closer to each other than this (in every channel) are blended plainly: at most twice this off MAKO's result.
    static constexpr float FLAT = 1.0f / 32.0f;

    struct Constants // mako_ps.glsl's.
    {
        float scale[2], translate[2];
        uint32_t unused[2];
        float sharpness, flat;
    };
    static_assert(sizeof(Constants) == 32);

    static const struct
    {
        const unsigned char* code;
        size_t size;
    } SHADERS[size_t(Form::Count)] = {
        { g_mako_ps, sizeof(g_mako_ps) }, { g_mako_gather_ps, sizeof(g_mako_gather_ps) }, { g_mako_gather_regs_ps, sizeof(g_mako_gather_regs_ps) },
    };

    static struct
    {
        bool failed = false;
        std::unique_ptr<RenderShader> shader;
        std::unique_ptr<RenderPipeline> pipeline;
        RenderFormat format = RenderFormat::UNKNOWN; // The target's, of the pipeline.
    } g_mako[size_t(Form::Count)];
    static std::unique_ptr<RenderSampler> g_sampler;

    static bool CreateLinearSampler(const Tables& t)
    {
        if (g_sampler == nullptr)
        {
            RenderSamplerDesc desc;
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::CLAMP;
            g_sampler = t.device->createSampler(desc);
            if (g_sampler != nullptr)
                t.samplers->setSampler(t.samplerSlot, g_sampler.get());
        }
        return g_sampler != nullptr;
    }

    // Over a whole target of this format, without a depth buffer.
    static std::unique_ptr<RenderPipeline> CreatePass(const Tables& t, const RenderShader* ps, RenderFormat format)
    {
        if (ps == nullptr || t.triangle == nullptr)
            return nullptr;

        RenderGraphicsPipelineDesc desc;
        desc.pipelineLayout = t.layout;
        desc.vertexShader = t.triangle;
        desc.pixelShader = ps;
        desc.primitiveTopology = RenderPrimitiveTopology::TRIANGLE_LIST;
        desc.cullMode = RenderCullMode::NONE;
        desc.renderTargetCount = 1;
        desc.renderTargetFormat[0] = format;
        desc.renderTargetBlend[0] = RenderBlendDesc::Copy();
        auto pipeline = t.device->createGraphicsPipeline(desc);
        return pipeline != nullptr && Deko3DPipelineValid(pipeline.get()) ? std::move(pipeline) : nullptr;
    }

    static bool Create(const Tables& t, RenderFormat format, Form form)
    {
        auto& m = g_mako[size_t(form)];
        if (m.pipeline != nullptr && m.format == format)
            return true;

        if (m.shader == nullptr)
            m.shader = t.device->createShader(SHADERS[size_t(form)].code, SHADERS[size_t(form)].size, "main", RenderShaderFormat::DEKO3D);
        auto pipeline = CreateLinearSampler(t) ? CreatePass(t, m.shader.get(), format) : nullptr;
        if (pipeline == nullptr)
        {
            m.failed = true;
            fprintf(stderr, "[mako] form %u does not run: its pass could not be made\n", uint32_t(form));
            return false;
        }

        m.pipeline = std::move(pipeline);
        m.format = format;
        return true;
    }

    // One triangle over the whole target.
    static void Draw(RenderCommandList* commandList, const Tables& t, const Picture& target, const RenderFramebuffer* framebuffer,
        const RenderPipeline* pipeline, const Constants& constants, uint32_t texture)
    {
        commandList->setGraphicsPipelineLayout(t.layout);
        commandList->setGraphicsDescriptorSet(t.textures, 0);
        commandList->setGraphicsDescriptorSet(t.samplers, 1);
        commandList->setFramebuffer(framebuffer);
        commandList->setViewports(RenderViewport(0.0f, 0.0f, float(target.width), float(target.height)));
        commandList->setScissors(RenderRect(0, 0, int32_t(target.width), int32_t(target.height)));
        commandList->setPipeline(pipeline);
        commandList->setGraphicsPushConstants(0, &constants, 0, sizeof(constants));
        Deko3DBindFragmentTextures(commandList, 0, &texture, 1);
        commandList->drawInstanced(3, 1, 0, 0);
    }

    static bool AreUsable(const Picture& source, const Picture& target, const RenderFramebuffer* framebuffer)
    {
        return framebuffer != nullptr && source.width != 0 && source.height != 0 && target.width != 0 && target.height != 0;
    }

    bool Run(RenderCommandList* commandList, const Tables& t, const Picture& source, const Picture& target,
        const RenderFramebuffer* framebuffer, RenderFormat format, float sharpness, Form form)
    {
        if (form >= Form::Count || (form != Form::Fetch && g_mako[size_t(form)].failed))
            form = Form::Fetch;
        if (g_mako[size_t(form)].failed || !AreUsable(source, target, framebuffer) || !Create(t, format, form))
            return false;

        Constants constants{};
        constants.scale[0] = 1.0f / float(source.width);
        constants.scale[1] = 1.0f / float(source.height);
        constants.translate[0] = float(source.width);
        constants.translate[1] = float(source.height);
        constants.sharpness = std::isfinite(sharpness) ? std::clamp(sharpness, 0.0f, 1.0f) : 0.0f;
        constants.flat = FLAT;

        Draw(commandList, t, target, framebuffer, g_mako[size_t(form)].pipeline.get(), constants, source.slot | (t.samplerSlot << 20));

        static uint32_t s_said[4];
        if (s_said[0] != source.width || s_said[1] != source.height || s_said[2] != target.width || s_said[3] != target.height)
        {
            s_said[0] = source.width, s_said[1] = source.height, s_said[2] = target.width, s_said[3] = target.height;
            fprintf(stderr, "[mako] %ux%u to %ux%u, sharpness %.2f\n", source.width, source.height, target.width, target.height, constants.sharpness);
        }
        return true;
    }

    static struct
    {
        bool failed = false;
        std::unique_ptr<RenderSampler> pointSampler;
        std::unique_ptr<RenderShader> shader;
        std::unique_ptr<RenderPipeline> pipeline;
        RenderFormat format = RenderFormat::UNKNOWN;
    } g_simple;

    bool PrepareSimple(const Tables& t, RenderFormat format)
    {
        auto& s = g_simple;
        if (s.failed || (s.pipeline != nullptr && s.format == format))
            return !s.failed;

        if (s.shader == nullptr)
            s.shader = t.device->createShader(g_copy_scene_ps, sizeof(g_copy_scene_ps), "main", RenderShaderFormat::DEKO3D);
        if (s.pointSampler == nullptr)
        {
            RenderSamplerDesc desc;
            desc.addressU = desc.addressV = desc.addressW = RenderTextureAddressMode::CLAMP;
            desc.minFilter = desc.magFilter = RenderFilter::NEAREST;
            desc.mipmapMode = RenderMipmapMode::NEAREST;
            s.pointSampler = t.device->createSampler(desc);
            if (s.pointSampler != nullptr)
                t.samplers->setSampler(t.pointSamplerSlot, s.pointSampler.get());
        }

        auto pipeline = s.pointSampler != nullptr && CreateLinearSampler(t) ? CreatePass(t, s.shader.get(), format) : nullptr;
        if (pipeline == nullptr)
        {
            s.failed = true;
            fprintf(stderr, "[upscaler] the plain copy does not run: its pass could not be made\n");
            return false;
        }
        s.pipeline = std::move(pipeline);
        s.format = format;
        return true;
    }

    bool RunSimple(RenderCommandList* commandList, const Tables& t, const Picture& source, const Picture& target,
        const RenderFramebuffer* framebuffer, RenderFormat format, Simple how)
    {
        if (!AreUsable(source, target, framebuffer) || !PrepareSimple(t, format))
            return false;

        Constants constants{};
        constants.scale[0] = 1.0f / float(source.width);
        constants.scale[1] = 1.0f / float(source.height);
        constants.translate[0] = float(source.width);
        constants.translate[1] = float(source.height);
        Draw(commandList, t, target, framebuffer, g_simple.pipeline.get(), constants,
            source.slot | ((how == Simple::Nearest ? t.pointSamplerSlot : t.samplerSlot) << 20));
        return true;
    }

    static struct
    {
        bool failed = false;
        std::unique_ptr<RenderShader> easuPs, rcasPs;
        std::unique_ptr<RenderPipeline> easu, rcas;
        RenderFormat format = RenderFormat::UNKNOWN;
        std::unique_ptr<RenderTexture> between; // EASU's picture, of the target's size and format.
        std::unique_ptr<RenderTextureView> betweenView;
        std::unique_ptr<RenderFramebuffer> betweenFramebuffer;
        uint32_t width = 0, height = 0;
        RenderFormat betweenFormat = RenderFormat::UNKNOWN;
        uint32_t wait = 0; // Frames until the texture is tried again.
    } g_fsr1;

    // The slider's 0 to 1 as RCAS takes it, 2 to the power of minus AMD's "stops", with 1 / sharpness - 1 stops: 1 is AMD's strongest, the
    // default 0.8 the base's 0.25 stops, and 0 no sharpening at all.
    static float Fsr1Sharpness(float sharpness)
    {
        return std::isfinite(sharpness) && sharpness >= 0.01f ? std::exp2(1.0f - 1.0f / std::min(sharpness, 1.0f)) : 0.0f;
    }

    static bool HasBetween(const Picture& target, RenderFormat format)
    {
        return g_fsr1.betweenFramebuffer != nullptr && g_fsr1.width == target.width && g_fsr1.height == target.height && g_fsr1.betweenFormat == format;
    }

    bool Fsr1NeedsTexture(const Picture& target, RenderFormat format, float sharpness)
    {
        return !g_fsr1.failed && g_fsr1.wait <= 1 && Fsr1Sharpness(sharpness) > 0.0f && !HasBetween(target, format);
    }

    static bool CreateFsr1(const Tables& t, RenderFormat format)
    {
        auto& f = g_fsr1;
        if (f.failed || (f.easu != nullptr && f.format == format))
            return !f.failed;

        if (f.easuPs == nullptr)
            f.easuPs = t.device->createShader(g_fsr1_easu_ps, sizeof(g_fsr1_easu_ps), "main", RenderShaderFormat::DEKO3D);
        if (f.rcasPs == nullptr)
            f.rcasPs = t.device->createShader(g_fsr1_rcas_ps, sizeof(g_fsr1_rcas_ps), "main", RenderShaderFormat::DEKO3D);
        if (CreateLinearSampler(t))
        {
            f.easu = CreatePass(t, f.easuPs.get(), format);
            f.rcas = CreatePass(t, f.rcasPs.get(), format);
        }
        if (f.easu == nullptr || f.rcas == nullptr)
        {
            f.failed = true;
            fprintf(stderr, "[fsr1] does not run: a pass could not be made\n");
            return false;
        }
        f.format = format;
        return true;
    }

    static bool CreateBetween(const Tables& t, const Picture& target, RenderFormat format)
    {
        auto& f = g_fsr1;
        if (HasBetween(target, format))
            return true;
        if (f.wait != 0 && --f.wait != 0)
            return false;

        f.betweenFramebuffer.reset();
        f.betweenView.reset();
        f.between = t.device->createTexture(RenderTextureDesc::ColorTarget(target.width, target.height, format));
        if (f.between != nullptr)
            f.betweenView = f.between->createTextureView(RenderTextureViewDesc::Texture2D(format));
        if (f.betweenView != nullptr)
        {
            t.textures->setTexture(t.textureSlot, f.between.get(), RenderTextureLayout::SHADER_READ, f.betweenView.get());
            const RenderTexture* colour = f.between.get();
            f.betweenFramebuffer = t.device->createFramebuffer(RenderFramebufferDesc(&colour, 1, nullptr));
        }
        if (f.betweenFramebuffer == nullptr)
        {
            // No memory at the moment, most likely: EASU alone meanwhile.
            f.betweenView.reset();
            f.between.reset();
            f.wait = 60;
            return false;
        }
        f.width = target.width;
        f.height = target.height;
        f.betweenFormat = format;
        return true;
    }

    bool RunFsr1(RenderCommandList* commandList, const Tables& t, const Picture& source, const Picture& target,
        const RenderFramebuffer* framebuffer, RenderFormat format, float sharpness)
    {
        auto& f = g_fsr1;
        if (!AreUsable(source, target, framebuffer) || !CreateFsr1(t, format))
            return false;

        const float sharp = Fsr1Sharpness(sharpness);
        const bool sharpens = sharp > 0.0f && CreateBetween(t, target, format);

        Constants easu{};
        easu.scale[0] = 1.0f / float(source.width);
        easu.scale[1] = 1.0f / float(source.height);
        easu.translate[0] = float(source.width) / float(target.width);
        easu.translate[1] = float(source.height) / float(target.height);
        easu.sharpness = FLAT; // (The first of its two parameters.)
        if (sharpens)
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(f.between.get(), RenderTextureLayout::COLOR_WRITE));
        Draw(commandList, t, target, sharpens ? f.betweenFramebuffer.get() : framebuffer, f.easu.get(), easu, source.slot | (t.samplerSlot << 20));

        if (sharpens)
        {
            Constants rcas{};
            rcas.sharpness = sharp;
            rcas.flat = FLAT;
            commandList->barriers(RenderBarrierStage::GRAPHICS, RenderTextureBarrier(f.between.get(), RenderTextureLayout::SHADER_READ));
            Draw(commandList, t, target, framebuffer, f.rcas.get(), rcas, t.textureSlot | (t.samplerSlot << 20));
        }

        static uint32_t s_said[5];
        if (s_said[0] != source.width || s_said[1] != source.height || s_said[2] != target.width || s_said[3] != target.height || s_said[4] != sharpens)
        {
            s_said[0] = source.width, s_said[1] = source.height, s_said[2] = target.width, s_said[3] = target.height, s_said[4] = sharpens;
            fprintf(stderr, "[fsr1] %ux%u to %ux%u, sharpness %.2f%s\n", source.width, source.height, target.width, target.height, sharpness,
                sharpens ? "" : " (EASU alone)");
        }
        return true;
    }
}
