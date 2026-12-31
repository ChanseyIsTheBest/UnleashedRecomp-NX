#version 460
// banjo-dk ubo=0x20 ssbo=0x0 tex=1
// uam: order hand-out share
// smaa_weights_ps.glsl (what it is, authors and licence there), the same numbers: an edge's two ends are looked for at once, so that a pixel
// waits half as often for the texture unit.
layout(early_fragment_tests) in;
layout(std140, binding = 5) uniform SmaaWeights
{
    vec4 places; // 1 / the source's size; the size
};
layout(binding = 0) uniform sampler2D dk_src;    // linear, as the two others
layout(binding = 1) uniform sampler2D dk_area;   // AreaTex: 160x560
layout(binding = 2) uniform sampler2D dk_search; // SearchTex: 64x16
layout(location = 0) noperspective in vec2 in_uv;
layout(location = 0) out vec4 out_weights;

const vec2 AREA_TEXEL = 1.0 / vec2(160.0, 560.0);
const float BACK = 0.0078125;     // Where SearchTex's half begins: left, up.
const float FORTH = 0.5234375;    // Right, down.

// How far the last step went too far, out of the edges it met (e with the searched line's edge second).
float lastStep(vec2 e, float start)
{
    return fma(-(255.0 / 127.0), textureLod(dk_search, fma(vec2(0.5, -2.0), e, vec2(start, 2.03125)), 0.0).x, 3.25);
}

vec2 area(vec2 distances, float first, float second)
{
    precise vec2 at = fma(AREA_TEXEL, fma(vec2(16.0), roundEven(vec2(first, second) * 4.0), sqrt(distances)), 0.5 * AREA_TEXEL);
    return textureLod(dk_area, at, 0.0).xy;
}

// The search along one line, both ways. EDGES(at): the edges at a place along it, the searched line's second. A place that a search stops at is
// read again until the other has stopped too, and says the same.
#define SEARCH(from, texel, size, pixel, EDGES, FIRST, SECOND, weights) \
    { \
        precise float back = fma(texel, -0.25, from), forth = fma(texel, 1.25, from); \
        precise float backEnd = fma(texel, -16.0, back), forthEnd = fma(texel, 16.0, forth); \
        precise float backNext, forthNext; \
        vec2 eBack, eForth; \
        bool more, moreForth; \
        do \
        { \
            eBack = EDGES(back); \
            eForth = EDGES(forth); \
            backNext = fma(-2.0, texel, back); \
            forthNext = fma(2.0, texel, forth); \
            more = backNext > backEnd && eBack.y > 0.8281 && eBack.x == 0.0; \
            moreForth = forthNext < forthEnd && eForth.y > 0.8281 && eForth.x == 0.0; \
            back = more ? backNext : back; \
            forth = moreForth ? forthNext : forth; \
        } \
        while (more || moreForth); \
        precise float first = fma(texel, lastStep(eBack, BACK), backNext); \
        precise float last = fma(-texel, lastStep(eForth, FORTH), forthNext); \
        vec2 distances = abs(roundEven(fma(vec2(size), vec2(first, last), vec2(-pixel)))); \
        weights = area(distances, FIRST(first), SECOND(last)); \
    }

void main()
{
    vec2 uv = in_uv;
    vec2 pixel = uv * places.zw;
    // Between the texels, so that one sample tells four edges apart.
    precise vec2 line = fma(places.xy, vec2(-0.125), uv), crossing = fma(places.xy, vec2(-0.25), uv);

    vec2 edges = textureLod(dk_src, uv, 0.0).xy;
    vec4 weights = vec4(0.0);
#define ALONG_X(at) textureLod(dk_src, vec2(at, line.y), 0.0).xy
#define LEFT(at) textureLod(dk_src, vec2(at, crossing.y), 0.0).x
#define RIGHT(at) textureLodOffset(dk_src, vec2(at, crossing.y), 0.0, ivec2(1, 0)).x
    if (edges.y > 0.0) // An edge above: its ends to the left and to the right.
        SEARCH(uv.x, places.x, places.z, pixel.x, ALONG_X, LEFT, RIGHT, weights.xy)
#define ALONG_Y(at) textureLod(dk_src, vec2(line.x, at), 0.0).yx
#define ABOVE(at) textureLod(dk_src, vec2(crossing.x, at), 0.0).y
#define BELOW(at) textureLodOffset(dk_src, vec2(crossing.x, at), 0.0, ivec2(0, 1)).y
    if (edges.x > 0.0) // An edge on the left: its ends above and below.
        SEARCH(uv.y, places.y, places.w, pixel.y, ALONG_Y, ABOVE, BELOW, weights.zw)
    out_weights = weights;
}
