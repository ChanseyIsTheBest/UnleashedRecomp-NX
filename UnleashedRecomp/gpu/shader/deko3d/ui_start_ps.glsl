#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=1
// SwitchLsfgSceneOnly (gpu/scene_only.inl): the scene under the interface, pixel by pixel, and in the alpha that all of it is still there.
layout(binding = 0) uniform sampler2D dk_src;
layout(location = 0) out vec4 out_var_SV_Target0;
void main()
{
    out_var_SV_Target0 = vec4(texelFetch(dk_src, ivec2(gl_FragCoord.xy), 0).rgb, 1.0);
}
