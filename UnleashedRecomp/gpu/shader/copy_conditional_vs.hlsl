// [Switch] Round 15, SwitchSubmitTimeCopies: copy_vs for a resolve copy whose texture may turn out unread. The
// render thread writes the word at ConditionAddress just before the frame is submitted: 1 when something can read
// what the copy writes, 0 when the texture is rewritten entirely (or destroyed) first in the same frame. With 0 the
// three vertices land on one point: the triangle has no area and draws no pixel.

// The words of the frame are one uniform buffer (the vertex constants' slot); ConditionIndex is the copy's. Direct3D 12
// never creates the shader (video.cpp): it draws every copy.
struct ConditionalCopyPushConstants
{
    uint ResourceDescriptorIndex;
    uint ConditionIndex;
};
struct ConditionWords { uint4 v[256]; };
#ifdef UNLEASHED_DEKO3D
[[vk::binding(0, 5)]] ConstantBuffer<ConditionWords> g_ConditionWords;
#endif

[[vk::push_constant]] ConstantBuffer<ConditionalCopyPushConstants> g_PushConstants : register(b3, space4);

void main(in uint vertexId : SV_VertexID, out float4 position : SV_Position, out float2 texCoord : TEXCOORD)
{
    texCoord = float2((vertexId << 1) & 2, vertexId & 2);
    position = float4(texCoord * float2(2.0, -2.0) + float2(-1.0, 1.0), 0.0, 1.0);
#ifdef UNLEASHED_DEKO3D
    if (g_ConditionWords.v[g_PushConstants.ConditionIndex / 4][g_PushConstants.ConditionIndex % 4] == 0)
        position = float4(0.0, 0.0, 0.0, 1.0);
#endif
}
