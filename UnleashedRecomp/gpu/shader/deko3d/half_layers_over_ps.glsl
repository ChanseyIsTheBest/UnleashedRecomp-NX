#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// SwitchHalfSizeLayers (gpu/half_layers.inl): the small target over the scene, blended as scene * alpha + colour.
layout(std140, binding = 5) uniform type_ConstantBuffer_HalfLayers
{
    vec2 scale; // 1 / the scene's size
} g_Push;
layout(binding = 0) uniform sampler2D dk_src;
layout(location = 0) out vec4 out_var_SV_Target0;
void main()
{
    out_var_SV_Target0 = textureLod(dk_src, gl_FragCoord.xy * g_Push.scale, 0.0);
}
