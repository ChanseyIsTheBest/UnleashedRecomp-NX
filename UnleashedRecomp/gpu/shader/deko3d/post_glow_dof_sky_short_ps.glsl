#version 460
// banjo-dk ubo=0x6 ssbo=0x0 tex=1
#define DOF_SKY
#define WHOLE_HANDLES
//#include "post_common.glsli"
// SwitchPostMergeGlow (GlowWaitsForNextDraw in gpu/video.cpp): the glow (the game's pixel shader 6C50210CBDA8A23A), whose
// texture's words are in slot 10, blended into the colour.
#define DOF_COLOUR(uv) texture(sampler2D(dkh(floatBitsToUint(g[2].z), floatBitsToUint(g[14].z))), uv).xyz
//#include "post_dof_alpha_short.glsli"
