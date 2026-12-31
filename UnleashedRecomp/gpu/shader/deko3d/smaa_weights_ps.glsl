#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// SMAA's second pass, how much each pixel takes from its neighbours (SMAA.hlsl; authors and licence: smaa_edges.glsli and
// thirdparty/smaa/LICENSE.txt), its medium preset: eight steps of search, without diagonals and corners. Runs where the mask is 1.
layout(early_fragment_tests) in;
//#include "smooth_common.glsli"
layout(binding = 1) uniform sampler2D dk_area;   // AreaTex: 160x560
layout(binding = 2) uniform sampler2D dk_search; // SearchTex: 64x16
layout(location = 0) out vec4 out_var_SV_Target0;

const vec2 AREA_TEXEL = 1.0 / vec2(160.0, 560.0);

// How far the last step went too far, out of the edges it met (e with the searched line's edge second). start: where the texture's
// half for this direction begins.
const float BACK = 0.0078125;     // Left, up.
const float FORTH = 0.5234375;    // Right, down.
float lastStep(vec2 e, float start)
{
    return fma(-(255.0 / 127.0), textureLod(dk_search, fma(vec2(0.5, -2.0), e, vec2(start, 2.03125)), 0.0).x, 3.25);
}

vec2 area(vec2 distances, float first, float second)
{
    precise vec2 at = fma(AREA_TEXEL, fma(vec2(16.0), roundEven(vec2(first, second) * 4.0), sqrt(distances)), 0.5 * AREA_TEXEL);
    return textureLod(dk_area, at, 0.0).xy;
}

void main()
{
    vec2 uv = in_var_TEXCOORD0;
    vec2 pixel = uv * g_Push.translate;
    // Between the texels, so that one sample tells four edges apart.
    precise vec4 alongX = fma(g_Push.scale.xyxy, vec4(-0.25, -0.125, 1.25, -0.125), uv.xyxy);
    precise vec4 alongY = fma(g_Push.scale.xyxy, vec4(-0.125, -0.25, -0.125, 1.25), uv.xyxy);
    precise vec4 ends = fma(g_Push.scale.xxyy, vec4(-16.0, 16.0, -16.0, 16.0), vec4(alongX.xz, alongY.yw));

    vec2 edges = textureLod(dk_src, uv, 0.0).xy;
    vec4 weights = vec4(0.0);
    if (edges.y > 0.0) // An edge above: its ends to the left and to the right.
    {
        vec2 e = vec2(0.0, 1.0);
        vec2 at = alongX.xy;
        while (at.x > ends.x && e.y > 0.8281 && e.x == 0.0)
        {
            e = textureLod(dk_src, at, 0.0).xy;
            at = fma(vec2(-2.0, -0.0), g_Push.scale, at);
        }
        precise float left = fma(g_Push.scale.x, lastStep(e, BACK), at.x);

        e = vec2(0.0, 1.0);
        at = alongX.zw;
        while (at.x < ends.y && e.y > 0.8281 && e.x == 0.0)
        {
            e = textureLod(dk_src, at, 0.0).xy;
            at = fma(vec2(2.0, 0.0), g_Push.scale, at);
        }
        precise float right = fma(-g_Push.scale.x, lastStep(e, FORTH), at.x);

        vec2 distances = abs(roundEven(fma(g_Push.translate.xx, vec2(left, right), -pixel.xx)));
        weights.xy = area(distances, textureLod(dk_src, vec2(left, alongY.y), 0.0).x,
            textureLodOffset(dk_src, vec2(right, alongY.y), 0.0, ivec2(1, 0)).x);
    }
    if (edges.x > 0.0) // An edge on the left: its ends above and below.
    {
        vec2 e = vec2(1.0, 0.0);
        vec2 at = alongY.xy;
        while (at.y > ends.z && e.x > 0.8281 && e.y == 0.0)
        {
            e = textureLod(dk_src, at, 0.0).xy;
            at = fma(vec2(-0.0, -2.0), g_Push.scale, at);
        }
        precise float top = fma(g_Push.scale.y, lastStep(e.yx, BACK), at.y);

        e = vec2(1.0, 0.0);
        at = alongY.zw;
        while (at.y < ends.w && e.x > 0.8281 && e.y == 0.0)
        {
            e = textureLod(dk_src, at, 0.0).xy;
            at = fma(vec2(0.0, 2.0), g_Push.scale, at);
        }
        precise float bottom = fma(-g_Push.scale.y, lastStep(e.yx, FORTH), at.y);

        vec2 distances = abs(roundEven(fma(g_Push.translate.yy, vec2(top, bottom), -pixel.yy)));
        weights.zw = area(distances, textureLod(dk_src, vec2(alongX.x, top), 0.0).y,
            textureLodOffset(dk_src, vec2(alongX.x, bottom), 0.0, ivec2(0, 1)).y);
    }
    out_var_SV_Target0 = weights;
}
