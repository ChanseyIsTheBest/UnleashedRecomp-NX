#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=1
// SwitchHalfSizeLayers (gpu/half_layers.inl): one depth of the scene's four, unfiltered: a depth between two surfaces would be on neither.
layout(binding = 0) uniform sampler2D dk_src;
void main()
{
    gl_FragDepth = texelFetch(dk_src, ivec2(gl_FragCoord.xy) * 2, 0).x;
}
