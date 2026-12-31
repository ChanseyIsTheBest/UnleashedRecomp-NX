#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=2
// SwitchLsfgSceneOnly (gpu/lsfg/lsfg_light_draw.cpp, RecordInterface): the interface over a generated picture, which is in the target. 'ui' is the
// game's own picture with the interface, its alpha how much of what is below the interface is left; 'scene' the same picture without it. Blended as
// target * left + (ui - scene * left), each colour with its own 'left' (dual-source blending): where the generated picture is the scene, that is
// the game's own picture, whatever 'left' is.

layout(binding = 0) uniform sampler2D scene;
layout(binding = 1) uniform sampler2D ui;

layout(location = 0, index = 0) out vec4 added;
layout(location = 0, index = 1) out vec4 kept;

void main()
{
    ivec2 at = ivec2(gl_FragCoord.xy);
    vec3 below = texelFetch(scene, at, 0).rgb;
    vec4 with = texelFetch(ui, at, 0);
    // Rounded to 8 bits a draw, what is left may be a little too much: nothing may have to be taken away. (Black below: no limit.) And both numbers
    // in steps of 8 bits, as the blending unit may take them: their sum over the scene itself is then not off by one.
    vec3 left = floor(min(vec3(with.a), (with.rgb + 1.0e-5) / max(below, vec3(1.0e-5))) * 255.0 + 0.01) * (1.0 / 255.0);
    vec3 light = with.rgb - floor(below * left * 255.0 + 0.5) * (1.0 / 255.0);
    // A colour at its end, 1.0, had more light added than can be seen. Most lights are whitish: it gets as much as the colour that got the most,
    // and the brighter the light, the less of the generated picture. Over the scene itself that is 1.0 again, cut off once more.
    float most = max(light.r, max(light.g, light.b));
    float covers = min(most * 4.0, 1.0);
    bvec3 cut = greaterThanEqual(with.rgb, vec3(254.5 / 255.0));
    added = vec4(mix(light, vec3(mix(most, 1.0, covers) + min(most, 2.0 / 255.0)), cut), 0.0);
    kept = vec4(mix(left, left * (1.0 - covers), cut), 0.0);
}
