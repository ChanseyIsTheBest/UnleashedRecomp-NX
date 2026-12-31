#version 460
// banjo-dk ubo=0x1 ssbo=0x0 tex=3
// The renut ultimate base's (its port 1210: fh1-nx, KazekiKitten, 2026-12-26, its kFsGenerado; GPL-3.0-or-later): the generated frame of
// LSFG's light form, drawn by the present thread straight into the swap image: the frame before and the new one, each sampled where the
// motion field says that this pixel comes from. Its textures and constants are bound by gpu/lsfg/lsfg_light_draw.cpp, not by a plume layout.
// The motion's xy leads to the frame before, its zw to the new one, in the motion field's own unit (k.zw).

layout(binding = 0) uniform sampler2D before;
layout(binding = 1) uniform sampler2D now;
layout(binding = 2) uniform sampler2D motion;
layout(std140, binding = 0) uniform Constants
{
    vec4 k;  // 1 / the target's size, the motion's unit over the generator's size
    vec4 w;  // port 2006: the weights of the frame before and the new one (halfway: 0.5 each, the same bytes as half their sum)
};

layout(location = 0) out vec4 o;

void main()
{
    vec2 p = gl_FragCoord.xy * k.xy;
    vec4 m = textureLod(motion, p, 0.0) * k.zwzw + p.xyxy;
    o = vec4(textureLod(before, m.xy, 0.0).rgb * w.x + textureLod(now, m.zw, 0.0).rgb * w.y, 1.0);
}
