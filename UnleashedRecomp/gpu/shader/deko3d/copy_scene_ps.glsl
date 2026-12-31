#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// The source over the whole target, one sample a pixel: with the point sampler the nearest texel, with the linear one the game's own
// stretched copy.
//#include "smooth_common.glsli"
layout(location = 0) out vec4 out_var_SV_Target0;

void main()
{
    out_var_SV_Target0 = textureLod(dk_src, in_var_TEXCOORD0, 0.0);
}
