#pragma once

// AMD FidelityFX Super Resolution 3.1 (MIT, Copyright (C) 2024 Advanced Micro Devices, Inc.: thirdparty/fidelityfx/LICENSE.txt)
// in the renut ultimate base's own form (GPL-3.0, its ports 1341, 1989, 1990 and 1991: seven pixel shaders and two small
// compute passes in place of AMD's nine compute passes). It takes the scene to the screen's size out of this frame and the
// ones before, and is the anti-aliasing too. Not the 360's picture, and by the base's measurements several milliseconds a
// frame: off by default.
//
// Not taken over from the base: AMD's own passes (its reference to measure against, port 1340), its search for a game's
// camera and moving things in the draws (ports 1342 and 1344: this game has both ready, see deko3d_fsr3_rules.h and
// fsr3_prepare_ps.glsl), textures that survive a change of the scene's size (port 1345: here the history starts anew, the
// game makes its own targets anew then as well).

#include <plume_render_interface.h>

#include "deko3d_fsr3_rules.h"

namespace deko3d_port::fsr3
{
    static constexpr uint32_t TEXTURES = 23; // The slots it needs of Tables::textures.

    struct Tables
    {
        plume::RenderDevice* device;
        const plume::RenderPipelineLayout* layout; // Textures (set 0), samplers (set 1), at least 208 bytes of push constants.
        plume::RenderDescriptorSet* textures;
        plume::RenderDescriptorSet* samplers;
        const plume::RenderShader* triangle; // copy_vs: one triangle over the target.
        uint32_t slots[TEXTURES];
        uint32_t samplerSlots[3]; // For its own samplers: point and linear, clamped, and linear with 0 outside.
    };

    struct Frame
    {
        uint32_t color, depth; // Slots, ready to be sampled: the finished scene (8 or 10 bits a channel) and its depth, one sample a pixel.
        uint32_t velocity; // The game's velocity map, or NONE.
        uint32_t width, height, outputWidth, outputHeight;
        const plume::RenderFramebuffer* target; // The output's size, ready to be drawn into.
        plume::RenderFormat format; // Its colour's.
        float sharpness; // In stops: 0 is AMD's strongest, each stop halves it.
    };
    static constexpr uint32_t NONE = ~0u;

    // Whether it can draw such a frame at all.
    bool Suits(uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight);

    // Whether Run would have to make its textures anew: the GPU has to be done with every earlier frame before it.
    bool NeedsTextures(uint32_t width, uint32_t height, uint32_t outputWidth, uint32_t outputHeight);

    // Draws the scene over the whole of the target. True when it was drawn: the caller binds its targets, pipeline, layout,
    // constants, viewport and scissor anew. False: nothing was recorded.
    bool Run(plume::RenderCommandList* commandList, const Tables& tables, const Frame& frame, const Scene& scene);

    // Its textures go (it was turned off). The GPU is done with them.
    void Drop();
}
