#pragma once

#include "../imgui/imgui_common.h"

struct PushConstants
{
    float2 BoundsMin;
    float2 BoundsMax;
    uint GradientTopLeft;
    uint GradientTopRight;
    uint GradientBottomRight;
    uint GradientBottomLeft;
    uint ShaderModifier;
    uint Texture2DDescriptorIndex;
    float2 DisplaySize;
    float2 InverseDisplaySize;
    float2 Origin;
    float2 Scale;
    float2 ProceduralOrigin;
    float Outline;
#ifdef UNLEASHED_DEKO3D
    // The texture's index without the font's flag: a bindless handle has to come straight from a constant (Ryujinx cannot
    // follow another one back and reads zeros), and the console masks nothing for each sample.
    uint TextureIndex;
#endif
};

Texture2D<float4> g_Texture2DDescriptorHeap[] : register(t0, space0);
SamplerState g_SamplerDescriptorHeap[] : register(s0, space1);
[[vk::push_constant]] ConstantBuffer<PushConstants> g_PushConstants : register(b0, space2);

struct Interpolators
{
    float4 Position : SV_Position;
    float2 UV : TEXCOORD;
    float4 Color : COLOR;
};
