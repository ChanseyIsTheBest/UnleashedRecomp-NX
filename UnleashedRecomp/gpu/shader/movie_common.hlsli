#pragma once

#include "../../../tools/XenosRecomp/XenosRecomp/shader_common.h"

#ifdef UNLEASHED_DEKO3D

// [deko3d] From the constant buffers. The sampler words are read where the samplers are (byte 192): the D3D12
// version below reads byte 64, which holds the 3D textures' words, so the linear clamped samplers MovieRendererMidAsmHook
// asks for are not the ones it uses.
#define fZmin g_UboPixel.v[0].x
#define fZmax g_UboPixel.v[1].x

#define Tex0_ResourceDescriptorIndex UR_SHARED_UINT(0)
#define Tex1_ResourceDescriptorIndex UR_SHARED_UINT(4)
#define Tex2_ResourceDescriptorIndex UR_SHARED_UINT(8)
#define Tex3_ResourceDescriptorIndex UR_SHARED_UINT(12)
#define Tex4_ResourceDescriptorIndex UR_SHARED_UINT(16)

#define Tex0_SamplerDescriptorIndex UR_SHARED_UINT(192)
#define Tex1_SamplerDescriptorIndex UR_SHARED_UINT(196)
#define Tex2_SamplerDescriptorIndex UR_SHARED_UINT(200)
#define Tex3_SamplerDescriptorIndex UR_SHARED_UINT(204)
#define Tex4_SamplerDescriptorIndex UR_SHARED_UINT(208)

#else

cbuffer PixelShaderConstants : register(b1, space4)
{
    float fZmin : packoffset(c0);
    float fZmax : packoffset(c1);
};

cbuffer SharedConstants : register(b2, space4)
{
    uint Tex0_ResourceDescriptorIndex : packoffset(c0.x);
    uint Tex1_ResourceDescriptorIndex : packoffset(c0.y);
    uint Tex2_ResourceDescriptorIndex : packoffset(c0.z);
    uint Tex3_ResourceDescriptorIndex : packoffset(c0.w);
    uint Tex4_ResourceDescriptorIndex : packoffset(c1.x);
    
    uint Tex0_SamplerDescriptorIndex : packoffset(c4.x);
    uint Tex1_SamplerDescriptorIndex : packoffset(c4.y);
    uint Tex2_SamplerDescriptorIndex : packoffset(c4.z);
    uint Tex3_SamplerDescriptorIndex : packoffset(c4.w);
    uint Tex4_SamplerDescriptorIndex : packoffset(c5.x);
    
    DEFINE_SHARED_CONSTANTS();
};

#endif

#define bCsc (g_Booleans & (1 << (16 + 0)))
#define bAmv (g_Booleans & (1 << (16 + 1)))
#define bZmv (g_Booleans & (1 << (16 + 2)))
 
struct VertexShaderInput
{
    [[vk::location(0)]] float4 ObjPos : POSITION;
    [[vk::location(4)]] float2 UV : TEXCOORD;
};

struct Interpolators
{
    float4 ProjPos : SV_Position;
    float2 UV : TEXCOORD0;
};

struct PixelShaderOutput
{
    float4 Color : SV_Target0;
    float Depth : SV_Depth;
};
