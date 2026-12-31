#ifdef UNLEASHED_DEKO3D

// [deko3d] The pass's constants are the push constants themselves (video.cpp): there are no buffer addresses in shaders.
struct GammaPushConstants
{
    float3 Gamma;
    uint TextureDescriptorIndex;
    int2 ViewportOffset;
    int2 ViewportSize;
};

[[vk::push_constant]] ConstantBuffer<GammaPushConstants> g_PushConstants : register(b3, space4);
Texture2D<float4> g_Texture2DDescriptorHeap[] : register(t0, space0);

#define g_Gamma g_PushConstants.Gamma
#define g_TextureDescriptorIndex g_PushConstants.TextureDescriptorIndex
#define g_ViewportOffset g_PushConstants.ViewportOffset
#define g_ViewportSize g_PushConstants.ViewportSize

#else

#include "../../../tools/XenosRecomp/XenosRecomp/shader_common.h"

cbuffer SharedConstants : register(b2, space4)
{
    float3 g_Gamma;
    uint g_TextureDescriptorIndex;
    int2 g_ViewportOffset;
    int2 g_ViewportSize;
};

#endif

float4 main(in float4 position : SV_Position) : SV_Target
{
    Texture2D<float4> texture = g_Texture2DDescriptorHeap[g_TextureDescriptorIndex];
    
    int2 movedPosition = int2(position.xy) - g_ViewportOffset;
    bool boxed = any(movedPosition < 0) || any(movedPosition >= g_ViewportSize);
    if (boxed) movedPosition = 0;
    
    float4 color = boxed ? 0.0 : texture.Load(int3(movedPosition, 0));
    // [Switch] Round 13: with the default brightness and no Xbox colour correction every exponent is exactly 1, and
    // pow (exp2 of log2, two special-function operations per channel) only returns its input to within a few units in
    // the last place. The input is an 8-bit channel (k / 255) and the target is 8-bit, so that error never moves the
    // stored value: skipping it leaves every pixel the same. The branch is uniform (push constants).
    if (any(g_Gamma != 1.0))
        color.rgb = pow(color.rgb, g_Gamma);
    return color;
}
