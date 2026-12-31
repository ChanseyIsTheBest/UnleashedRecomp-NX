#pragma once

// The game's shaders in a file beside the NRO (unleashed_shaders.bin) instead of inside it: a build with
// UNLEASHED_RECOMP_SWITCH_EXTERNAL_SHADERS has none of them. The web installer makes the file from the player's own game;
// tools/deko3d/shader_file.py makes the same from the files that a normal build embeds. No header of the game or of the Switch here:
// tools/deko3d/shader_file_test.cpp builds this on a PC.
//
// Little endian, every part at a multiple of 16:
//   ShaderFileHeader
//   rows: the renderer's table (shader_cache.h), sorted by hash, ShaderFileRow each
//   shaders: deko3d_shaders.bin (pack_shaders.py)      variants: deko3d_variants.bin (variants.py)
#include <cstddef>
#include <cstdint>
#include <string>

namespace shader_file
{
    inline constexpr char NAME[] = "unleashed_shaders.bin";
    inline constexpr uint32_t VERSION = 1;

    struct ShaderFileHeader
    {
        char magic[4]; // "URSF"
        uint32_t version;
        char compiler[16];  // Of the variants: deko3d_port.h, COMPILER_TAG.
        uint64_t chain;     // What the shaders were made with: CMakeLists.txt, UNLEASHED_RECOMP_SHADER_CHAIN.
        uint64_t fileBytes;
        uint32_t rowCount, rowOffset, shadersOffset, shadersBytes, variantsOffset, variantsBytes;
        uint64_t bodyHash;  // XXH3 64 of everything after this header.
        uint64_t headHash;  // XXH3 64 of the 72 bytes before it.
    };
    static_assert(sizeof(ShaderFileHeader) == 80);

    struct ShaderFileRow
    {
        uint64_t hash;
        uint32_t specConstantsMask, float4ConstantRegisters, gatherSlots, flags, textureSlotsRead, reserved;
    };
    static_assert(sizeof(ShaderFileRow) == 32);

    enum class State
    {
        Good,
        Missing,
        Unreadable,   // The card did not give it, or there is no memory for it.
        Damaged,      // Cut short, or not the bytes that were written.
        OtherVersion, // Whole, for another build of the port.
    };

    struct Contents
    {
        const ShaderFileRow* rows = nullptr;
        uint32_t rowCount = 0;
        const uint8_t* shaders = nullptr;
        const uint8_t* variants = nullptr;
    };

    // Reads the file at `path` and keeps it. `why`: a line for the log when it is not Good.
    State Load(const char* path, const char* compiler, uint64_t chain, Contents& contents, std::string& why);
}
