#pragma once

// CMAA2 (Conservative Morphological Anti-Aliasing 2, github.com/GameTechDev/CMAA2, Copyright (c) 2018 Intel Corporation,
// Apache License 2.0) for the deko3d build: the renut ultimate base's passes for the Tegra X1 (render/cmaa2.cpp), its
// compute route only. SwitchPostAntiAliasing chooses it; where it cannot run, the picture stays as it is.
#include <cstdint>

#include <plume_render_interface.h>

namespace deko3d_port::cmaa2
{
    struct Tables
    {
        plume::RenderDevice* device;
        const plume::RenderPipelineLayout* layout; // Textures (set 0), samplers (set 1), at least 80 bytes of push constants.
        plume::RenderDescriptorSet* textures;
        plume::RenderDescriptorSet* samplers;
        uint32_t slots[3]; // Of textures, for its own: the edges, the edges as an image to write, the sum.
        uint32_t samplerSlots[2]; // For its own samplers: point and linear, both clamped.
        void (*step)(const char* name) = nullptr; // For measurements: before each of its passes.
    };

    // How the edges are found, the same bits each way (shader/deko3d/cmaa2_edges_group.glsli).
    struct Forms
    {
        bool fewRegisters = false; // SwitchCmaa2FewRegisters
        bool gathered = false;     // SwitchCmaa2GatheredEdges
    };

    struct Picture
    {
        plume::RenderTexture* texture;
        plume::RenderFramebuffer* framebuffer;
        uint32_t slot; // In Tables::textures.
        uint32_t width, height;
        plume::RenderFormat format;
    };

    // Smooths the picture in place; its alpha stays. True when it recorded its passes: the picture is a colour target
    // again, and the caller binds its targets, pipeline, layout, constants, viewport and scissor anew.
    // A changed size makes its textures again: the GPU must not be using the old ones (the caller has waited).
    bool Run(plume::RenderCommandList* commandList, const Tables& tables, const Picture& picture, const Forms& forms = {});
}
