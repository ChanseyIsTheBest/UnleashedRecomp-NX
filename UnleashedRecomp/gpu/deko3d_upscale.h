#pragma once

// The option "Upscaler" of the deko3d build, what enlarges a scene that is smaller than the screen:
// - MAKO Scaler (github.com/eugeniosegala/MAKO, engine/mako-render/src/shaders/spatial_scaling.comp, GPL-3.0-or-later): the renut
//   ultimate base's half-precision form of it (its port 945; shader/deko3d/mako_ps.glsl);
// - AMD FidelityFX Super Resolution 1.0 (MIT licence, thirdparty/fidelityfx), EASU and then RCAS, in the base's half-precision forms
//   too (shader/deko3d/fsr1_*_ps.glsl): its "FSR Full";
// - one sample a pixel, the nearest texel's or a bilinear one: the latter is the game's own copy, for a picture that is not the game's.
#include <cstdint>

#include <plume_render_interface.h>

namespace deko3d_port::upscale
{
    struct Tables
    {
        plume::RenderDevice* device;
        const plume::RenderPipelineLayout* layout; // Textures (set 0), samplers (set 1), at least 32 bytes of push constants.
        plume::RenderDescriptorSet* textures;
        plume::RenderDescriptorSet* samplers;
        const plume::RenderShader* triangle; // copy_vs: one triangle over the target, its place from 0 to 1.
        uint32_t samplerSlot; // For its own sampler: linear, clamped.
        uint32_t pointSamplerSlot; // The same: nearest, clamped.
        uint32_t textureSlot; // Of textures, for FSR 1's picture between its passes.
    };

    struct Picture
    {
        uint32_t slot; // In Tables::textures; only the source's.
        uint32_t width, height;
    };

    // The filter's texels (all give the same colours): fetched one by one, gathered, gathered with more registers claimed than
    // the shader needs (shader/deko3d/mako*_ps.glsl).
    enum class Form : uint32_t { Fetch, Gather, GatherRegisters, Count };

    // Draws `source` over the whole of the target, sharpened by `sharpness` (0 to 1). The source is ready to be sampled, the
    // target to be drawn into. True when it was drawn: the caller binds its targets, pipeline, layout, constants, viewport
    // and scissor anew. False: nothing was recorded.
    bool Run(plume::RenderCommandList* commandList, const Tables& tables, const Picture& source, const Picture& target,
        const plume::RenderFramebuffer* framebuffer, plume::RenderFormat format, float sharpness, Form form);

    // The others, as Run.
    enum class Simple : uint32_t { Nearest, Bilinear };
    bool PrepareSimple(const Tables& tables, plume::RenderFormat format); // Whether RunSimple will draw.
    bool RunSimple(plume::RenderCommandList* commandList, const Tables& tables, const Picture& source, const Picture& target,
        const plume::RenderFramebuffer* framebuffer, plume::RenderFormat format, Simple how);

    // Whether RunFsr1 would give up a texture that the frames on the GPU may still use: the caller waits for them first.
    bool Fsr1NeedsTexture(const Picture& target, plume::RenderFormat format, float sharpness);
    // Without sharpness it is EASU alone.
    bool RunFsr1(plume::RenderCommandList* commandList, const Tables& tables, const Picture& source, const Picture& target,
        const plume::RenderFramebuffer* framebuffer, plume::RenderFormat format, float sharpness);
}
