#pragma once

struct ShaderCacheEntry
{
    const uint64_t hash;
#ifndef __SWITCH__
    // Where the shader is in XenosRecomp's caches. Direct3D 12 uses the first; the Switch finds its shaders by hash
    // (gpu/deko3d_port.h).
    const uint32_t dxilOffset;
    const uint32_t dxilSize;
    const uint32_t spirvOffset;
    const uint32_t spirvSize;
#endif
    const uint32_t specConstantsMask;
    // Float4 constant registers the shader can read, counted from c0 (the whole block when it indexes
    // an array by a0 or aL). The renderer uploads only these.
    const uint32_t float4ConstantRegisters;
    const uint32_t gatherSlots;
    // SHADER_FLAG_* (shader_common.h).
    const uint32_t flags;
    // [Switch] Round 15: the texture slots the shader can fetch from (bit s = slot s; its declared samplers, a
    // superset of the slots it reads). Every bit set when the translator did not fill it in.
    const uint32_t textureSlotsRead = 0xFFFFFFFF;
    struct GuestShader* guestShader;
};

#ifdef UNLEASHED_RECOMP_EXTERNAL_SHADERS
// [Switch] From the file beside the NRO (gpu/shader_file.h); deko3d_port::OpenShaderFile fills them in before anything asks.
extern ShaderCacheEntry* g_shaderCacheEntries;
extern size_t g_shaderCacheEntryCount;
#else
extern ShaderCacheEntry g_shaderCacheEntries[];
extern const size_t g_shaderCacheEntryCount;
#endif

#ifndef __SWITCH__
extern const uint8_t g_compressedDxilCache[];
extern const size_t g_dxilCacheCompressedSize;
extern const size_t g_dxilCacheDecompressedSize;
#endif
