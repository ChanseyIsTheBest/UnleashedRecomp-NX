#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=1
// SwitchLsfgRealDrawn (gpu/lsfg/lsfg_light_draw.cpp, RecordReal): one of the game's pictures into the display's image of the same size and format,
// pixel by pixel. Its texture is bound there, not by a plume layout; the vertex shader is lsfg_light_vs.

layout(binding = 0) uniform sampler2D picture;

layout(location = 0) out vec4 o;

void main()
{
    o = texelFetch(picture, ivec2(gl_FragCoord.xy), 0);
}
