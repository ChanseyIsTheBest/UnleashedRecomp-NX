#pragma once

// The Switch's renderer: what video.cpp needs beyond plume's interface.
#include <cstdint>
#include <filesystem>
#include <memory>
#include <string>

#include <plume_render_interface.h>

namespace deko3d_port
{
    // Sampler words are stored as a texture handle's upper bits: image index | sampler index << 20.
    inline constexpr uint32_t SAMPLER_SHIFT = 20;

    // What the packer read out of a pixel shader (tools/deko3d/pack_shaders.py).
    struct ShaderFacts
    {
        bool writesDepthOrMemory = true;
        uint32_t kills = 255;
        uint32_t inputComponentsRead[3] = { ~0u, ~0u, ~0u }; // Of any variant, 4 bits a location.
        uint32_t constantBits[4] = { ~0u, ~0u, ~0u, ~0u }; // The bits of specialization constants 0-3 the shader tests.
        uint32_t vertexInputs = 0; // A vertex shader's input locations, a bit each. 0: not known.
    };

    // A pixel shader's g_SpecConstants is constant 4 in the package (a vertex shader's is 0): each stage gets its own
    // value, with only the bits it tests, so its compiled variants do not multiply with the other stage's bits.
    inline constexpr uint32_t PIXEL_SPEC_CONSTANT = 4;

    // 1: a pixel shader that discards runs after the depth test (tools/deko3d/pack_shaders.py, pass earlyz).
    inline constexpr uint32_t EARLY_Z_CONSTANT = 909;

#ifdef UNLEASHED_RECOMP_EXTERNAL_SHADERS
    // A build without the game's shaders: reads them from <folder>/unleashed_shaders.bin (gpu/shader_file.h), before the renderer starts.
    // False: they are not there or cannot be used; then `message` says to the player what to do.
    bool OpenShaderFile(const std::filesystem::path& folder, std::string& message);
#endif

    // The back end's options and the compiled-shader cache (<folder>/cache/deko3d_shaders.bin), then the interface.
    std::unique_ptr<plume::RenderInterface> CreateInterface(const std::filesystem::path& folder);

    // A game shader by its container's hash; null when the package does not have it.
    std::unique_ptr<plume::RenderShader> CreateGameShader(plume::RenderDevice* device, uint64_t hash, ShaderFacts& facts);

    // SwitchDeko3DGpuPhases: the renderer's switches of one phase ("nozcull+tiles", "old"), the rest as CreateInterface set them. Between two
    // command lists of the thread that records. False: a name it does not know.
    bool SetGpuPhase(const std::string& switches);

    // SwitchDeko3DPushConstants (the base's banjo_deko3d_push_constants: banjo-nx, 19 October 2026, its render-thread proposals 2 and 5;
    // its groups: port 641, pgr4-nx). The vertex, pixel and shared constants of the game's draws live in one fixed buffer, and a draw's new
    // values go into it with the draw's commands (a pipelined update: the draws before it keep the old ones). Only the 64-byte groups that
    // changed, that the draw's shaders can read, and that the GPU does not have yet are sent. Without it each draw with a new value gets a
    // new copy of the whole block in the frame's upload memory, and a new binding. The shaders read the same values.
    // Used by the thread that records, for one command list at a time.
    class PushedConstants
    {
    public:
        static constexpr uint32_t GROUP_BYTES = 64;
        static constexpr uint32_t VERTEX_BYTES = 0x1000, PIXEL_BYTES = 0xE00, SHARED_BYTES = 416; // (video.cpp asserts them.)

        // For the list just begun, in which nothing is bound and of which the GPU is taken to have no value yet. Off with the key, and when
        // there is no buffer.
        void BeginList(plume::RenderDevice* device);

        bool On() const { return on; }

        // The words from `index` on (`count` of them, not 0) of block 0 (vertex) or 1 (pixel) are no longer what they were.
        void Changed(uint32_t block, uint32_t index, uint32_t count)
        {
            const uint32_t first = index * 4 / GROUP_BYTES, last = (index + count - 1) * 4 / GROUP_BYTES;
            changed[block & 1] |= (~0ull >> (63 - ((last - first) & 63))) << (first & 63);
        }

        // The same for `count` words of whole groups from `index` on, of which only those in `groups` (bit 0: the first) have another value
        // than before (SwitchDeko3DConstantGroups; off: all of them are sent, as when the game sets them).
        void ChangedGroups(uint32_t block, uint32_t index, uint32_t count, uint64_t groups)
        {
            if (byGroup)
                changed[block & 1] |= groups << (index * 4 / GROUP_BYTES & 63);
            else
                Changed(block, index, count);
        }

        // The groups of a block that the GPU does not have yet (SwitchCheckDrawState).
        uint64_t Waiting(uint32_t block) const { return changed[block & 1]; }

        // Before a draw. The bytes its vertex and pixel shaders can read from each block's start (0: it does not read the block), whether the
        // shared block may have changed, and whether the buffers have to be bound (again). Returns the bytes sent.
        uint32_t Push(plume::RenderCommandList* commandList, const uint32_t* vertex, uint32_t vertexBytes, const uint32_t* pixel, uint32_t pixelBytes,
            const void* shared, bool sharedChanged, bool bind);

    private:
        static constexpr uint32_t VERTEX_AT = 0, PIXEL_AT = 0x1000, SHARED_AT = 0x2000, BUFFER_BYTES = 0x3000;

        uint32_t PushGroups(plume::RenderCommandList* commandList, uint32_t at, uint32_t size, const uint8_t* bytes, uint64_t groups);

        plume::RenderBuffer* buffer = nullptr; // Kept until the program ends.
        uint64_t address = 0;
        bool failed = false;
        bool on = false;
        bool byGroup = false;
        bool sharedKnown = false;       // The GPU has `sharedHeld`.
        uint64_t changed[2]{};          // Bit g: group g is not known to be what the GPU has.
        alignas(16) uint8_t sharedHeld[SHARED_BYTES]{};
    };

    // Writes the shaders compiled since the last call to the SD card.
    void SaveShaderCache();
}
