#version 460
// banjo-dk ubo=0x0 ssbo=0x0 tex=0
// LSFG's light form (gpu/lsfg/lsfg_light_draw.cpp): one triangle over the whole target; the pixel shader goes by gl_FragCoord.

out gl_PerVertex { vec4 gl_Position; };

void main()
{
    gl_Position = vec4(gl_VertexID == 1 ? 3.0 : -1.0, gl_VertexID == 2 ? 3.0 : -1.0, 0.0, 1.0);
}
