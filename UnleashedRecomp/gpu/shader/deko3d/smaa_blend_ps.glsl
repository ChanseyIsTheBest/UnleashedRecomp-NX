#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// SMAA's last pass (SMAA.hlsl; authors and licence: smaa_edges.glsli and thirdparty/smaa/LICENSE.txt): each pixel blended with the
// neighbour that the weights name. Drawn over a copy of the source, its colour alone, where the mask is not 0.
layout(early_fragment_tests) in;
//#include "smooth_common.glsli"
layout(binding = 1) uniform sampler2D dk_weights;
layout(location = 0) out vec4 out_var_SV_Target0;

void main()
{
    vec2 uv = in_var_TEXCOORD0;
    precise vec4 beside = fma(g_Push.scale.xyxy, vec4(1.0, 0.0, 0.0, 1.0), uv.xyxy);
    float right = textureLod(dk_weights, beside.xy, 0.0).w;
    float below = textureLod(dk_weights, beside.zw, 0.0).y;
    vec2 own = textureLod(dk_weights, uv, 0.0).xz; // above, left
    vec4 colour;
    if (dot(vec4(right, below, own.y, own.x), vec4(1.0)) < 1e-5)
    {
        colour = textureLod(dk_src, uv, 0.0);
    }
    else
    {
        bool level = max(right, own.y) > max(below, own.x);
        vec2 weights = level ? vec2(right, own.y) : vec2(below, own.x);
        vec4 offsets = level ? vec4(right, 0.0, own.y, 0.0) : vec4(0.0, below, 0.0, own.x);
        weights /= vec2(dot(weights, vec2(1.0)));
        // Between two texels, so that the filter blends them.
        precise vec4 at = fma(offsets, vec4(g_Push.scale, -g_Push.scale), uv.xyxy);
        colour = textureLod(dk_src, at.xy, 0.0) * weights.x + textureLod(dk_src, at.zw, 0.0) * weights.y;
    }
    out_var_SV_Target0 = colour;
}
