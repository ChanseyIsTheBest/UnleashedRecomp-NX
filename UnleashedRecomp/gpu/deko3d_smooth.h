#pragma once

// The option "Post-Process Anti-Aliasing" of the deko3d build: FXAA and SMAA 1x on the finished scene, in the renut ultimate base's
// forms for the Tegra X1 (its render/fxaa.cpp and render/smaa.cpp; shader/deko3d/fxaa_ps.glsl, smaa_*.glsl). CMAA2 is the third
// (deko3d_cmaa2.h). They come after the scene's own MSAA and before it is enlarged and the interface is drawn, and never write the
// game's own picture.
#include <cstdint>

#include <plume_render_interface.h>

namespace deko3d_port::smooth
{
    enum class Method : uint32_t { Fxaa, Smaa };

    struct Tables
    {
        plume::RenderDevice* device;
        const plume::RenderPipelineLayout* layout; // Textures (set 0), samplers (set 1), at least 32 bytes of push constants.
        plume::RenderDescriptorSet* textures;
        plume::RenderDescriptorSet* samplers;
        const plume::RenderShader* triangle; // copy_vs: one triangle over the target, its place from 0 to 1.
        uint32_t slots[5]; // Of textures, for its own: the smoothed picture, SMAA's edges, weights, area and search table.
        uint32_t samplerSlots[2]; // For its own samplers: point and linear, both clamped.
        void (*step)(const char* name) = nullptr; // For measurements: before each of SMAA's passes.
    };

    // How the two are drawn, the same picture bit for bit each way.
    struct Forms
    {
        bool fxaaOrdered = false;   // SwitchFxaaOrdered: FXAA's shader with its instructions in another order.
        bool copyWithEdges = false; // SwitchSmaaCopyWithEdges: SMAA's copy in the target is the edges' pass's second output, not a draw of its own.
        bool shortEdges = false;    // SwitchSmaaShortEdges: smaa_edges_short.glsli.
        uint32_t ends = 1;          // SwitchSmaaEnds: 1 or 2 ends of edges looked for at a time.
    };

    struct Picture // 8 bits a channel, one sample a pixel.
    {
        uint32_t slot; // In Tables::textures.
        uint32_t width, height;
    };

    // Where the smoothed picture goes, target: the caller's texture of the same size, or nullptr for this module's own, because the
    // caller enlarges it.

    // Whether Prepare would give up textures that the frames on the GPU may still use: the caller waits for them first.
    bool NeedsTextures(Method method, const Picture& source, plume::RenderFormat format, const plume::RenderTexture* target);

    // Makes what is missing. False: it cannot run (now), and nothing was recorded.
    bool Prepare(const Tables& tables, Method method, const Picture& source, plume::RenderFormat format, const plume::RenderTexture* target,
        const Forms& forms = {});

    // After a Prepare that was true, with the same. The source is ready to be sampled and stays as it is; the target is ready to be
    // drawn into, the module's own is ready to be sampled afterwards (Own). Every pixel is written, the alpha is the source's. The caller
    // binds its targets, pipeline, layout, constants, viewport and scissor anew.
    void Run(plume::RenderCommandList* commandList, const Tables& tables, Method method, const Picture& source, const plume::RenderTexture* target,
        const Forms& forms = {});

    // The module's own texture, as Run left it.
    plume::RenderTexture* Own();

    // The caller's targets are about to go (the swap chain's images): what refers to them is given up. The GPU must not be using them.
    void ForgetTargets();
}
